#pragma once

/**
 * @file vfs.hpp
 * @brief Système de fichiers virtuel : table de montage et façade.
 *
 * ## Ce que le VFS sait, et que personne d'autre ne sait
 * Où passent les frontières. Résoudre `/tmp/a/b` consiste à trouver le montage
 * le plus spécifique qui préfixe le chemin, puis à confier le reste au pilote
 * correspondant. Le pilote reçoit `a/b`, relatif à sa racine, et ne saura
 * jamais qu'il est monté sur `/tmp`.
 *
 * ## Les descripteurs n'existent pas encore
 * Une table de descripteurs appartient à une tâche, et le noyau n'en a pas.
 * `Open` rend donc directement un objet `File`, que l'appelant garde. C me
 * limitation assumée, pas un oubli : la table viendra avec ce qu'elle indexe.
 */

#include <cstddef>

#include "fs/file_system.hpp"
#include "fs/node.hpp"
#include "fs/path.hpp"
#include "memory/sync/spinlock.hpp"

namespace aura::kernel::fs {

    /// Nombre maximal de systèmes de fichiers montés simultanément.
    inline constexpr std::size_t MAX_MOUNTS = 8;

    /// Mode d'ouverture d'un fichier.
    enum class OpenMode : std::uint8_t {
        Read,
        Write,
        ReadWrite,
    };

    [[nodiscard]] constexpr bool AllowsRead(OpenMode mode) {
        return mode != OpenMode::Write;
    }

    [[nodiscard]] constexpr bool AllowsWrite(OpenMode mode) {
        return mode != OpenMode::Read;
    }

    /// Ce qu'ajoute l'ouverture par-dessus l'inode : un curseur et un mode.
    class File {
    public:
        constexpr File() = default;
        File(InodeRef node, OpenMode mode) : m_node(std::move(node)), m_mode(mode) {}

        [[nodiscard]] bool IsOpen() const { return m_node.IsValid(); }
        [[nodiscard]] OpenMode Mode() const { return m_mode; }
        [[nodiscard]] std::uint64_t Offset() const { return m_offset; }
        [[nodiscard]] Inode* Node() const { return m_node.Get(); }

        void Seek(std::uint64_t offset) { m_offset = offset; }
        void Close() { m_node.Reset(); }

        /// Lit à la position courante, qu'elle avance d'autant.
        [[nodiscard]] FsResult<std::uint64_t> Read(void* destination, std::uint64_t length);

        /// Écrit à la position courante, qu'elle avance d'autant.
        [[nodiscard]] FsResult<std::uint64_t> Write(const void* source, std::uint64_t length);
        /// Pousse les écritures vers le support (`fsync`).
        [[nodiscard]] FsStatus Sync();

    private:
        InodeRef m_node{};
        OpenMode m_mode   = OpenMode::Read;
        std::uint64_t m_offset = 0;
    };

    /// Un système de fichiers monté, et l'endroit où il l'est.
    /// Nommé `MountPoint` et non `Mount` : ce dernier est déjà le verbe, côté Vfs.
    struct MountPoint {
        NormalisedPath path{};
        /// Chemin d'origine, possédé par l'appelant de `Mount`.
        lib::StringView text{};
        FileSystem* file_system = nullptr;

        [[nodiscard]] bool IsActive() const { return file_system != nullptr; }
    };

    class Vfs {
    public:
        constexpr Vfs() = default;

        // --- Montage ---

        /**
         * @brief Monte un système de fichiers à un chemin.
         * 
         * @param path        Chemin absolu du point de montage. « / » pour la racine.
         * @param file_system Pilote, qui doit survivre au montage.
         * 
         * @note Le chemin n'est pas copié : la chaîne doit rester valide aussi
         *       longtemps que le montage. Les points de montage sont des
         *       littéraux du noyau, jamais des chaînes fabriquées.
         */
        FsStatus Mount(lib::StringView path, FileSystem& file_system);

        FsStatus Unmount(lib::StringView path);

        [[nodiscard]] std::size_t MountCount() const;

        // --- Résolution ---

        /**
         * @brief Trouve le nœud désigné par un chemin.
         * 
         * @param path         Le chemin à résoudre.
         * @param follow_final `false` pour obtenir le lien lui-même plutôt que
         *                     sa cible. C'est la distinction entre `stat` et `lstat`, et elle
         *                     n'est pas cosmétique : effacer `/dev/disk0` doit retirer le
         *                     lien, jamais le disque qu'il désigne.
         * 
         * @returns `NotMounted` si aucun montage ne couvre le chemin, `NotFound` si
         *          un composant manque, `NotADirectory` si un composant
         *          intermédiaire n'en est pas un.
         */
        [[nodiscard]] FsResult<InodeRef> Resolve(lib::StringView path,
                                                 bool follow_final = true);

        /// Crée un lien symbolique. La cible n'a pas besoin d'exister.
        [[nodiscard]] FsStatus MakeSymlink(lib::StringView path, lib::StringView target);

        /// Cible d'un lien symbolique, sans la suivre.
        [[nodiscard]] FsResult<lib::StringView> ReadSymlink(lib::StringView path);

        // --- Opérations ---

        [[nodiscard]] FsResult<File> Open(lib::StringView path, OpenMode mode);

        /// Ouvre, en créant le fichier s'il n'existe pas.
        [[nodiscard]] FsResult<File> Create(lib::StringView path, OpenMode mode);

        [[nodiscard]] FsStatus MakeDirectory(lib::StringView path);
        [[nodiscard]] FsStatus Remove(lib::StringView path);
        /**
         * @brief Renomme `from` en `to`, en remplaçant une cible existante.
         *
         * Les deux chemins doivent relever du même montage : un renommage qui
         * franchirait une frontière serait une copie, et perdrait l'atomicité.
         */
        [[nodiscard]] FsStatus Rename(lib::StringView from, lib::StringView to);
        [[nodiscard]] FsResult<NodeAttributes> Stat(lib::StringView path,
                                                    bool follow = true);

        /// Entrée numéro `index` du répertoire, ou `NONE` au-delà de la dernière.
        [[nodiscard]] FsResult<lib::Option<DirectoryEntry>> ReadDirectory(
            lib::StringView path, std::size_t index);

        [[nodiscard]] bool IsReady() const { return MountCount() != 0; }

        /**
         * @brief Verrou que le VFS tient pendant toute résolution.
         *
         * Il couvre la recherche d'un nom **et** la prise de référence sur le
         * nœud trouvé. Un système de fichiers dont l'espace de noms change hors
         * des appels du VFS — le devfs, où les pilotes publient et retirent
         * leurs nœuds — doit le prendre pour ce faire : sans lui, un nœud
         * pourrait être détruit entre le moment où `Lookup` le rend et celui où
         * le VFS en prend une référence.
         *
         * Jamais depuis une opération d'inode : le VFS le tient déjà.
         */
        [[nodiscard]] memory::IrqSpinlock& NamespaceLock() const { return m_lock; }

    private:
        /**
         * @brief Montage le plus spécifique couvrant ce chemin.
         * 
         * Le plus spécifique, et non le premier : avec « / » et « /tmp » montés,
         * `/tmp/a` appartient au second. Prendre le premier trouvé rendrait
         * l'ordre de montage significatif, ce qu'il ne doit pas être.
         */
        [[nodiscard]] const MountPoint* FindMount(const NormalisedPath& path) const;

        /**
         * @brief Descend depuis la racine d'un montage jusqu'au nœud visé, en
         *        traversant les liens symboliques rencontrés.
         * 
         * @param skip         Composants finaux à ignorer — un, pour s'arrêter
         *                     au répertoire parent.
         * @param follow_final `false` pour rendre le lien final lui-même.
         * 
         * Un lien remplace un préfixe du chemin : la résolution redémarre alors
         * depuis le nouveau chemin, et le nombre de reprises est plafonné.
         */
        [[nodiscard]] FsResult<InodeRef> Walk(const NormalisedPath& path,
                                              std::size_t skip, bool follow_final = true) const;

        /// Résout le répertoire parent et rend le nom du dernier composant.
        [[nodiscard]] FsResult<InodeRef> ResolveParent(lib::StringView  path,
                                                       lib::StringView& name);

        MountPoint m_mounts[MAX_MOUNTS]{};
        mutable memory::IrqSpinlock m_lock;
    };

    /// Instance unique du noyau.
    [[nodiscard]] Vfs& VirtualFileSystem();

}
 // namespace aura::kernel::fs