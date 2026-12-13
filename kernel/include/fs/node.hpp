#pragma once

/**
 * @file node.hpp
 * @brief Nœuds du système de fichiers.
 *
 * ## L'inode est l'objet, le chemin n'est qu'un nom
 * Deux chemins peuvent désigner le même inode — c'est ce qui rendra les liens
 * possibles. Le compteur de références décide de sa destruction, exactement
 * comme celui d'une trame décide de son recyclage.
 *
 * ## C'est ici que `virtual` se justifie
 * Partout ailleurs dans ce noyau, le choix d'implémentation est connu à la
 * compilation et un Concept le résout sans indirection. Ici il ne l'est pas :
 * l'ensemble des systèmes de fichiers montés se constitue à l'exécution, et
 * rien ne dit à la compilation ce qui sera monté sur `/tmp`. Une table virtuelle
 * est la réponse exacte à ce problème.
 *
 * Le noyau compile avec `-fno-rtti` : `virtual` fonctionne, `dynamic_cast` non.
 * Un pilote ne peut donc pas être interrogé sur son type — ce qui tombe bien,
 * puisque personne ne doit avoir à le faire.
 */

#include <cstddef>
#include <cstdint>

#include "fs/error.hpp"
#include "lib/option.hpp"
#include "lib/string.hpp"
#include "memory/core/page.hpp"

namespace aura::kernel::fs {

    class FileSystem;

    /// Nature d'un nœud. Un pilote qui n'en gère pas une le dit par `NotSupported`.
    enum class NodeKind : std::uint8_t {
        File,
      // Fichier régulier (données persistantes/RAM)
        Directory,
 // Répertoire
        Device,
    // Nœud de périphérique caractère/bloc (jalon 8)
        SymLink,
   // Lien symbolique (indispensable pour le nommage userland)
        Pipe,
      // Canal de communication (FIFO)
        Socket
     // Point d'accès IPC réseau ou local
    };

    const char* Describe(NodeKind kind);

    /// Ce qu'un `stat` rapporte.
    struct NodeAttributes {
        NodeKind
      kind  = NodeKind::File;
        std::uint64_t size  = 0;
        /// Nombre de noms pointant sur ce nœud. Zéro après le dernier `unlink`.
        std::uint32_t links = 0;
    };

    /// Une entrée de répertoire, telle que `ReadDir` la rend.
    struct DirectoryEntry {
        lib::StringView name;
        NodeKind
        kind;
    };

    /**
     * @brief Un nœud du système de fichiers.
     *
     * Propriété : l'inode appartient à son système de fichiers, qui seul le
     * crée et le détruit. Les autres le tiennent par `InodeRef`, qui compte les
     * détenteurs — un inode dont le dernier nom a disparu ne s'efface qu'une
     * fois le dernier détenteur parti.
     *
     * Garanties SMP : aucune. Le verrouillage appartient au VFS.
     */
    class Inode {
    public:
        explicit Inode(FileSystem& owner, NodeKind kind) : m_owner(&owner), m_kind(kind) {}

        Inode(const Inode&)            = delete;
        Inode& operator=(const Inode&) = delete;

        virtual ~Inode() = default;

        [[nodiscard]] NodeKind
    Kind() const { return m_kind; }
        [[nodiscard]] FileSystem& Owner() const { return *m_owner; }

        [[nodiscard]] bool IsDirectory() const { return m_kind == NodeKind::Directory; }
        [[nodiscard]] bool IsFile() const { return m_kind == NodeKind::File; }

        // --- Comptage de références ---

        void Acquire() { ++m_references; }

        /// @returns Le nombre de détenteurs restants.
        std::uint32_t Release() {
            KERNEL_REQUIRE(m_references != 0, "Inode : libération sans détenteur");
            return --m_references;
        }

        [[nodiscard]] std::uint32_t References() const { return m_references; }

        /// Noms pointant sur ce nœud. Zéro signifie « effacé, mais encore ouvert ».
        [[nodiscard]] std::uint32_t Links() const { return m_links; }
        void AddLink() { ++m_links; }
        void RemoveLink() {
            KERNEL_REQUIRE(m_links != 0, "Inode : suppression d'un lien inexistant");
            --m_links;
        }

        // --- Opérations communes ---

        [[nodiscard]] virtual NodeAttributes Attributes() const = 0;

        // --- Opérations de fichier ---
        //
        // Les implémentations par défaut refusent : un répertoire n'a pas à
        // réimplémenter une lecture pour dire qu'il n'en fait pas.

        [[nodiscard]] virtual FsResult<std::uint64_t> Read(std::uint64_t /*offset
*/,
                                                           void* /*destination
*/,
                                                           std::uint64_t /*length
*/) {
            return lib::Err(FsError::IsADirectory);
        }

        [[nodiscard]] virtual FsResult<std::uint64_t> Write(std::uint64_t /*offset
*/,
                                                            const void* /*source
*/,
                                                            std::uint64_t /*length
*/) {
            return lib::Err(FsError::IsADirectory);
        }

        [[nodiscard]] virtual FsStatus Truncate(std::uint64_t /*length
*/) {
            return lib::Err(FsError::IsADirectory);
        }

        // --- Opérations de répertoire ---

        [[nodiscard]] virtual FsResult<Inode*> Lookup(lib::StringView /*name
*/) {
            return lib::Err(FsError::NotADirectory);
        }

        [[nodiscard]] virtual FsResult<Inode*> Create(lib::StringView /*name
*/,
                                                      NodeKind /*kind
*/) {
            return lib::Err(FsError::NotADirectory);
        }

        [[nodiscard]] virtual FsStatus Unlink(lib::StringView /*name
*/) {
            return lib::Err(FsError::NotADirectory);
        }

        /// Entrée numéro `index`, ou `NONE` au-delà de la dernière.
        [[nodiscard]] virtual lib::Option<DirectoryEntry> ReadDir(std::size_t /*index
*/) {
            return lib::NONE;
        }

        /**
         * @brief Crée un lien symbolique dans ce répertoire.
         * 
         * Distincte de `Create` parce qu'un lien porte une donnée que les autres
         * nœuds n'ont pas : sa cible. La faire passer par un `Write` ultérieur
         * laisserait exister, entre les deux, un lien qui ne mène nulle part.
         */
        [[nodiscard]] virtual FsResult<Inode*> CreateSymlink(lib::StringView /*name
*/,
                                                             lib::StringView /*target
*/) {
            return lib::Err(FsError::NotADirectory);
        }

        /**
         * @brief Déplace l'entrée `name` de ce répertoire vers `target`/`new_name`.
         *
         * Une entrée existante sous le nouveau nom est remplacée — c'est ce
         * qui rend `rename` atomique : à aucun moment le nom ne désigne un
         * fichier à moitié écrit. Les deux répertoires appartiennent au même
         * système de fichiers ; le VFS refuse les autres cas.
         */
        [[nodiscard]] virtual FsStatus Rename(lib::StringView /*name*/, Inode& /*target*/,
                                              lib::StringView /*new_name*/) {
            return lib::Err(FsError::NotSupported);
        }

        /// Pousse les écritures en attente vers le support (`fsync`).
        [[nodiscard]] virtual FsStatus Sync() { return {}; }

        // --- Opérations de lien symbolique ---

        /**
         * @brief Chemin visé par le lien.
         * 
         * @returns `NotSupported` sur tout nœud qui n'est pas un lien. La vue
         *          reste valide tant que le nœud vit.
         */
        [[nodiscard]] virtual FsResult<lib::StringView> ReadLink() const {
            return lib::Err(FsError::NotSupported);
        }

        [[nodiscard]] bool IsSymlink() const { return m_kind == NodeKind::SymLink; }

    private:
        FileSystem*   m_owner;
        NodeKind
      m_kind;
        std::uint32_t m_references = 0;
        std::uint32_t m_links      = 0;
    };

    /**
     * @brief Détenteur d'un inode, qui relâche automatiquement.
     *
     * Même rôle que `LockGuard` pour un verrou : le compteur ne peut pas rester
     * décalé parce qu'un chemin de retour a été oublié.
     */
    class InodeRef {
    public:
        constexpr InodeRef() = default;

        explicit InodeRef(Inode* node) : m_node(node) {
            if (m_node != nullptr) {
                m_node->Acquire();
            }
        }

        InodeRef(const InodeRef& other) : InodeRef(other.m_node) {}

        InodeRef(InodeRef&& other) noexcept : m_node(other.m_node) {
            other.m_node = nullptr;
        }

        InodeRef& operator=(const InodeRef& other) {
            if (this != &other) {
                Reset();
                m_node = other.m_node;
                if (m_node != nullptr) {
                    m_node->Acquire();
                }
            }
            return *this;
        }

        InodeRef& operator=(InodeRef&& other) noexcept {
            if (this != &other) {
                Reset();
                m_node       = other.m_node;
                other.m_node = nullptr;
            }
            return *this;
        }

        ~InodeRef() { Reset(); }

        void Reset();

        [[nodiscard]] bool   IsValid() const { return m_node != nullptr; }
        [[nodiscard]] Inode* Get() const { return m_node; }
        Inode*
               operator->() const { return m_node; }
        Inode&
               operator*() const { return *m_node; }
        explicit
             operator bool() const { return m_node != nullptr; }

    private:
        Inode* m_node = nullptr;
    };

}
 // namespace aura::kernel::fs