#pragma once

/**
 * @brief Nœuds du système de fichiers.
 *
 * ## L'inode est l'objet, le chemin n'est qu'un nom
 *
 * Deux chemins peuvent designer le meme inode — c'est ce qui rendra les liens
 * possibles. Le compteur de references decide de sa destruction, exactement
 * comme celui d'une trame decide de son recyclage.
 *
 * ## C'est ici que `virtual` se justifie
 *
 * Partout ailleurs dans ce noyau, le choix d'implementation est connu a la
 * compilation et un Concept le resout sans indirection. Ici il ne l'est pas :
 * l'ensemble des systèmes de fichiers montes se constitue a l'execution, et
 * rien ne dit a la compilation ce qui sera monte sur /tmp. Une table virtuelle
 * est la réponse exacte a ce problème.
 *
 * Le noyau compile avec -fno-rtti : `virtual` fonctionne, `dynamic_cast` non.
 * Un pilote ne peut donc pas etre interroge sur son type — ce qui tombe bien,
 * puisque personne ne doit avoir a le faire.
 */

#include <cstddef>
#include <cstdint>

#include "fs/error.hpp"
#include "lib/option.hpp"
#include "lib/string.hpp"
#include "memory/core/page.hpp"

namespace kernel::fs {

    class FileSystem;

    /// Nature d'un nœud. Un pilote qui n'en gère pas une le dit par NotSupported.
    enum class NodeKind : std::uint8_t {
        File,         // Fichier régulier (données persistantes/RAM)
        Directory,    // Répertoire
        Device,       // Votre jalon 8 (Nœud de périphérique caractère/bloc)
        SymLink,      // Lien symbolique (indispensable pour le nommage userland)
        Pipe,         // Canal de communication (FIFO)
        Socket        // Point d'accès IPC réseau ou local
    };

    const char* Describe(NodeKind kind);

    /// Ce qu'un `stat` rapporte.
    struct NodeAttributes {
        NodeKind      kind = NodeKind::File;
        std::uint64_t size = 0;
        /// Nombre de noms pointant sur ce nœud. Zero apres le dernier unlink.
        std::uint32_t links = 0;
    };

    /// Une entree de repertoire, telle que ReadDir la rend.
    struct DirectoryEntry {
        lib::StringView name;
        NodeKind        kind;
    };

    /**
     * @brief Un nœud du système de fichiers.
     *
     * Propriete : l'inode appartient a son système de fichiers, qui seul le
     * cree et le detruit. Les autres le tiennent par InodeRef, qui compte les
     * detenteurs — un inode dont le dernier nom a disparu ne s'efface qu'une
     * fois le dernier detenteur parti.
     *
     * Garanties SMP : aucune. Le verrouillage appartient au VFS.
     */
    class Inode {
    public:
        explicit Inode(FileSystem& owner, NodeKind kind) : m_owner(&owner), m_kind(kind) {}

        Inode(const Inode&)            = delete;
        Inode& operator=(const Inode&) = delete;

        virtual ~Inode() = default;

        [[nodiscard]] NodeKind    Kind() const { return m_kind; }
        [[nodiscard]] FileSystem& Owner() const { return *m_owner; }

        [[nodiscard]] bool IsDirectory() const { return m_kind == NodeKind::Directory; }
        [[nodiscard]] bool IsFile() const { return m_kind == NodeKind::File; }

        // --- Comptage de references ---

        void Acquire() { ++m_references; }

        /// @returns le nombre de detenteurs restants.
        std::uint32_t Release() {
            KERNEL_REQUIRE(m_references != 0, "Inode : liberation sans detenteur");
            return --m_references;
        }

        [[nodiscard]] std::uint32_t References() const { return m_references; }

        /// Noms pointant sur ce nœud. Zero signifie « efface, mais encore ouvert ».
        [[nodiscard]] std::uint32_t Links() const { return m_links; }
        void AddLink() { ++m_links; }
        void RemoveLink() {
            KERNEL_REQUIRE(m_links != 0, "Inode : suppression d'un lien inexistant");
            --m_links;
        }

        // --- Operations communes ---

        [[nodiscard]] virtual NodeAttributes Attributes() const = 0;

        // --- Operations de fichier ---
        //
        // Les implementations par defaut refusent : un repertoire n'a pas a
        // reimplementer une lecture pour dire qu'il n'en fait pas.

        [[nodiscard]] virtual FsResult<std::uint64_t> Read(std::uint64_t /*offset*/,
                                                           void* /*destination*/,
                                                           std::uint64_t /*length*/) {
            return lib::Err(FsError::IsADirectory);
        }

        [[nodiscard]] virtual FsResult<std::uint64_t> Write(std::uint64_t /*offset*/,
                                                            const void* /*source*/,
                                                            std::uint64_t /*length*/) {
            return lib::Err(FsError::IsADirectory);
        }

        [[nodiscard]] virtual FsStatus Truncate(std::uint64_t /*length*/) {
            return lib::Err(FsError::IsADirectory);
        }

        // --- Operations de repertoire ---

        [[nodiscard]] virtual FsResult<Inode*> Lookup(lib::StringView /*name*/) {
            return lib::Err(FsError::NotADirectory);
        }

        [[nodiscard]] virtual FsResult<Inode*> Create(lib::StringView /*name*/,
                                                      NodeKind /*kind*/) {
            return lib::Err(FsError::NotADirectory);
        }

        [[nodiscard]] virtual FsStatus Unlink(lib::StringView /*name*/) {
            return lib::Err(FsError::NotADirectory);
        }

        /// Entree numero `index`, ou NONE au-dela de la derniere.
        [[nodiscard]] virtual lib::Option<DirectoryEntry> ReadDir(std::size_t /*index*/) {
            return lib::NONE;
        }

        /**
         * @brief Cree un lien symbolique dans ce repertoire.
         *
         * Distincte de Create parce qu'un lien porte une donnee que les autres
         * noeuds n'ont pas : sa cible. La faire passer par un Write ulterieur
         * laisserait exister, entre les deux, un lien qui ne mene nulle part.
         */
        [[nodiscard]] virtual FsResult<Inode*> CreateSymlink(lib::StringView /*name*/,
                                                             lib::StringView /*target*/) {
            return lib::Err(FsError::NotADirectory);
        }

        // --- Operations de lien symbolique ---

        /**
         * @brief Chemin vise par le lien.
         *
         * @returns NotSupported sur tout noeud qui n'est pas un lien. La vue
         *          reste valide tant que le nœud vit.
         */
        [[nodiscard]] virtual FsResult<lib::StringView> ReadLink() const {
            return lib::Err(FsError::NotSupported);
        }

        [[nodiscard]] bool IsSymlink() const { return m_kind == NodeKind::SymLink; }

    private:
        FileSystem*   m_owner;
        NodeKind      m_kind;
        std::uint32_t m_references = 0;
        std::uint32_t m_links      = 0;
    };

    /**
     * @brief Detenteur d'un inode, qui relache automatiquement.
     *
     * Meme role que LockGuard pour un verrou : le compteur ne peut pas rester
     * decale parce qu'un chemin de retour a ete oublie.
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
        Inode*               operator->() const { return m_node; }
        Inode&               operator*() const { return *m_node; }
        explicit             operator bool() const { return m_node != nullptr; }

    private:
        Inode* m_node = nullptr;
    };

} /* namespace kernel::fs */
