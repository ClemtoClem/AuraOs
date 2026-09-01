#pragma once

/**
 * @brief Systeme de fichiers virtuel : table de montage et facade.
 *
 * ## Ce que le VFS sait, et que personne d'autre ne sait
 *
 * Ou passent les frontieres. Resoudre `/tmp/a/b` consiste a trouver le montage
 * le plus specifique qui prefixe le chemin, puis a confier le reste au pilote
 * correspondant. Le pilote recoit `a/b`, relatif a sa racine, et ne saura
 * jamais qu'il est monte sur `/tmp`.
 *
 * ## Les descripteurs n'existent pas encore
 *
 * Une table de descripteurs appartient a une tache, et le noyau n'en a pas.
 * `Open` rend donc directement un objet `File`, que l'appelant garde. C'est une
 * limitation assumée, pas un oubli : la table viendra avec ce qu'elle indexe.
 */

#include <cstddef>

#include "fs/file_system.hpp"
#include "fs/node.hpp"
#include "fs/path.hpp"
#include "memory/sync/spinlock.hpp"

namespace kernel::fs {

    /// Nombre maximal de systemes de fichiers montes simultanement.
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

        [[nodiscard]] bool     IsOpen() const { return m_node.IsValid(); }
        [[nodiscard]] OpenMode Mode() const { return m_mode; }
        [[nodiscard]] std::uint64_t Offset() const { return m_offset; }
        [[nodiscard]] Inode*   Node() const { return m_node.Get(); }

        void Seek(std::uint64_t offset) { m_offset = offset; }
        void Close() { m_node.Reset(); }

        /// Lit a la position courante, qu'elle avance d'autant.
        [[nodiscard]] FsResult<std::uint64_t> Read(void* destination, std::uint64_t length);

        /// Ecrit a la position courante, qu'elle avance d'autant.
        [[nodiscard]] FsResult<std::uint64_t> Write(const void* source, std::uint64_t length);

    private:
        InodeRef      m_node{};
        OpenMode      m_mode   = OpenMode::Read;
        std::uint64_t m_offset = 0;
    };

    /// Un système de fichiers monte, et l'endroit ou il l'est.
    /// Nomme MountPoint et non Mount : ce dernier est deja le verbe, cote Vfs.
    struct MountPoint {
        NormalisedPath path{};
        /// Chemin d'origine, possede par l'appelant de Mount.
        lib::StringView text{};
        FileSystem*     file_system = nullptr;

        [[nodiscard]] bool IsActive() const { return file_system != nullptr; }
    };

    class Vfs {
    public:
        constexpr Vfs() = default;

        // --- Montage ---

        /**
         * @brief Monte un système de fichiers a un chemin.
         *
         * @param path         Chemin absolu du point de montage. « / » pour la racine.
         * @param file_system  Pilote, qui doit survivre au montage.
         *
         * @note Le chemin n'est pas copie : la chaine doit rester valide aussi
         *       longtemps que le montage. Les points de montage sont des
         *       litteraux du noyau, jamais des chaines fabriquees.
         */
        FsStatus Mount(lib::StringView path, FileSystem& file_system);

        FsStatus Unmount(lib::StringView path);

        [[nodiscard]] std::size_t MountCount() const;

        // --- Resolution ---

        /**
         * @brief Trouve le nœud designe par un chemin.
         *
         * @returns NotMounted si aucun montage ne couvre le chemin, NotFound si
         *          un composant manque, NotADirectory si un composant
         *          intermediaire n'en est pas un.
         */
        /**
         * @param follow_final `false` pour obtenir le lien lui-meme plutot que
         *        sa cible. C'est la distinction entre `stat` et `lstat`, et elle
         *        n'est pas cosmetique : effacer `/dev/disk0` doit retirer le
         *        lien, jamais le disque qu'il designe.
         */
        [[nodiscard]] FsResult<InodeRef> Resolve(lib::StringView path,
                                                 bool follow_final = true);

        /// Cree un lien symbolique. La cible n'a pas besoin d'exister.
        [[nodiscard]] FsStatus MakeSymlink(lib::StringView path, lib::StringView target);

        /// Cible d'un lien symbolique, sans la suivre.
        [[nodiscard]] FsResult<lib::StringView> ReadSymlink(lib::StringView path);

        // --- Operations ---

        [[nodiscard]] FsResult<File> Open(lib::StringView path, OpenMode mode);

        /// Ouvre, en creant le fichier s'il n'existe pas.
        [[nodiscard]] FsResult<File> Create(lib::StringView path, OpenMode mode);

        [[nodiscard]] FsStatus MakeDirectory(lib::StringView path);
        [[nodiscard]] FsStatus Remove(lib::StringView path);
        [[nodiscard]] FsResult<NodeAttributes> Stat(lib::StringView path,
                                                    bool follow = true);

        /// Entree numero `index` du repertoire, ou NONE au-dela de la derniere.
        [[nodiscard]] FsResult<lib::Option<DirectoryEntry>> ReadDirectory(
            lib::StringView path, std::size_t index);

        [[nodiscard]] bool IsReady() const { return MountCount() != 0; }

    private:
        /**
         * @brief Montage le plus specifique couvrant ce chemin.
         *
         * Le plus specifique, et non le premier : avec « / » et « /tmp » montes,
         * `/tmp/a` appartient au second. Prendre le premier trouve rendrait
         * l'ordre de montage significatif, ce qu'il ne doit pas etre.
         */
        [[nodiscard]] const MountPoint* FindMount(const NormalisedPath& path) const;

        /**
         * @brief Descend depuis la racine d'un montage jusqu'au noeud vise, en
         *        traversant les liens symboliques rencontres.
         *
         * @param skip         Composants finaux a ignorer — un, pour s'arreter
         *                     au repertoire parent.
         * @param follow_final `false` pour rendre le lien final lui-meme.
         *
         * Un lien remplace un prefixe du chemin : la resolution redemarre alors
         * depuis le nouveau chemin, et le nombre de reprises est plafonne.
         */
        [[nodiscard]] FsResult<InodeRef> Walk(const NormalisedPath& path, std::size_t skip,
                                              bool follow_final = true) const;

        /// Resout le repertoire parent et rend le nom du dernier composant.
        [[nodiscard]] FsResult<InodeRef> ResolveParent(lib::StringView path,
                                                       lib::StringView& name);

        MountPoint          m_mounts[MAX_MOUNTS]{};
        mutable memory::IrqSpinlock m_lock;
    };

    /// Instance unique du noyau.
    [[nodiscard]] Vfs& VirtualFileSystem();

} /* namespace kernel::fs */
