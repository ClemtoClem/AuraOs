#pragma once

/**
 * @file tmpfs.hpp
 * @brief Système de fichiers en mémoire vive.
 *
 * ## C'est ici que le système de fichiers devient un consommateur de mémoire
 * Un tmpfs n'a pas de support de stockage : ses fichiers *sont* de la mémoire.
 * Le contenu d'un fichier est une liste de trames prises au gestionnaire
 * physique, une par page, **jamais contiguës** — un fichier n'a aucun besoin de
 * contiguïté, et l'exiger ferait échouer toute écriture dès que la mémoire se
 * fragmente. C'est le même choix que `PopulateAnonymous`, pour la même raison.
 *
 * ## Le quota n'est pas négociable
 * Les pages d'un tmpfs ne sont pas évinçables : il n'y a nulle part où les
 * évider, et les écrire dans un fichier de ce même tmpfs serait circulaire.
 * Sans limite, une seule copie épuiserait la RAM, et la machine mourrait sur une
 * allocation sans rapport. La limite est fixée au montage et comptée en trames.
 *
 * ## Pourquoi ce pilote n'emploie pas lib::Vector
 * Les conteneurs de `lib/` sont infaillibles : ils arrêtent le noyau quand le tas
 * est épuisé. Un système de fichiers doit rapporter « plus de place », pas
 * mourir. Toutes les structures d'ici sont donc de taille fixe, ou allouées par
 * `malloc` dont l'échec est vérifié.
 */

#include <cstddef>
#include <cstdint>

#include "fs/file_system.hpp"
#include "fs/path.hpp"
#include "memory/pma/zone.hpp"
#include "memory/vmm/page_provider.hpp"

namespace kernel::fs {

    /// Entrées maximales dans un répertoire tmpfs.
    inline constexpr std::size_t TMPFS_MAX_ENTRIES = 32;

    /// Pages maximales dans un fichier tmpfs — quatre mégaoctets.
    inline constexpr std::size_t TMPFS_MAX_PAGES = 1024;

    class Tmpfs;

    /**
     * @brief Un nœud tmpfs : répertoire ou fichier.
     *
     * Les deux formes partagent une classe car elles partagent leur cycle de
     * vie et leur propriétaire ; les opérations qui n'ont pas de sens pour l'une
     * sont refusées par la classe de base.
     */
    class TmpfsNode final : public Inode, public memory::PageProvider {
    public:
        TmpfsNode(Tmpfs& owner, NodeKind kind);
        ~TmpfsNode() override;

        [[nodiscard]] NodeAttributes Attributes() const override;

        // --- Fichier ---

        [[nodiscard]] FsResult<std::uint64_t> Read(std::uint64_t offset,
                                                   void*
         destination,
                                                   std::uint64_t length) override;
        [[nodiscard]] FsResult<std::uint64_t> Write(std::uint64_t offset,
                                                    const void*   source,
                                                    std::uint64_t length) override;
        [[nodiscard]] FsStatus Truncate(std::uint64_t length) override;

        // --- Répertoire ---

        [[nodiscard]] FsResult<Inode*> Lookup(lib::StringView name) override;
        [[nodiscard]] FsResult<Inode*> Create(lib::StringView name, NodeKind kind) override;
        [[nodiscard]] FsResult<Inode*> CreateSymlink(lib::StringView name,
                                                     lib::StringView target) override;
        [[nodiscard]] FsStatus
         Unlink(lib::StringView name) override;
        [[nodiscard]] lib::Option<DirectoryEntry> ReadDir(std::size_t index) override;

        // --- Lien symbolique ---

        [[nodiscard]] FsResult<lib::StringView> ReadLink() const override;

        // --- Projection en mémoire ---

        /**
         * @brief Trame portant l'octet `offset`, pour `BackingKind::File`.
         * 
         * Pour un tmpfs il n'y a **rien à lire** : la trame est déjà là, c'est
         * le fichier lui-même. Projeter un fichier tmpfs ne copie donc rien.
         */
        [[nodiscard]] lib::Option<memory::PhysicalPage> PageAt(std::uint64_t offset) override;

        [[nodiscard]] std::uint64_t Size() const { return m_size; }
        [[nodiscard]] std::size_t   PageCount() const {
            return IsFile() ? m_file.count : 0;
        }

    private:
        /// Le pilote détruit un répertoire en vidant ses entrées : il lui faut
        /// donc y accéder. C'est la seule exception, et elle est nommée.
        friend class Tmpfs;

        /// Nom d'une entrée, copié dans le nœud parent : un tmpfs ne peut pas
        /// retenir une vue sur une chaîne dont il ne contrôle pas la durée.
        struct Entry {
            char
        name[MAX_NAME + 1]{};
            std::size_t length = 0;
            TmpfsNode*  node   = nullptr;

            [[nodiscard]] bool IsUsed() const { return node != nullptr; }
            [[nodiscard]] lib::StringView Name() const {
                return lib::StringView{name, length};
            }
        };

        /// Garantit que le fichier compte au moins `pages` trames.
        [[nodiscard]] FsStatus GrowTo(std::size_t pages);

        /// Rend toutes les trames et remet la taille à zéro.
        void ReleasePages();

        [[nodiscard]] Entry* FindEntry(lib::StringView name);

        Tmpfs* m_owner;

        /**
         * @brief Les trois formes d'un nœud, qui s'excluent.
         * 
         * Une union, et non trois champs côté à côté : un répertoire n'a pas de
         * pages, un lien n'a pas d'entrées. Sans elle, chaque nœud porterait le
         * tableau de trames d'un fichier — huit kilooctets — et l'arborescence
         * d'un `/dev` un peu fourni coûterait des centaines de kilooctets pour
         * décrire des nœuds qui ne contiennent rien.
         * 
         * Les trois membres sont trivialement destructibles : l'union n'exige
         * donc ni construction ni destruction explicite.
         */
        /// NodeKind::File — une trame par page, jamais contiguës.
        struct FileStorage {
            memory::PhysicalPage pages[TMPFS_MAX_PAGES];
            std::size_t
          count;
        };

        /// NodeKind::SymLink — la cible, copiée et terminée par un zéro.
        struct LinkStorage {
            char
        text[MAX_PATH];
            std::size_t length;
        };

        union {
            FileStorage m_file;
            Entry
       m_entries[TMPFS_MAX_ENTRIES];
 ///< NodeKind::Directory
            LinkStorage m_link;
        };

        /// Taille du contenu : octets pour un fichier, longueur de la cible pour
        /// un lien, zéro pour un répertoire.
        std::uint64_t m_size = 0;
    };

    /**
     * @brief Le pilote.
     *
     * Propriété : le tmpfs possède ses nœuds et ses trames. Le démontage ne les
     * libère pas de lui-même — c'est la destruction du pilote qui le fait.
     */
    class Tmpfs final : public FileSystem {
    public:
        /**
         * @brief Crée un tmpfs vide.
         * @param frames Gestionnaire physique, source des trames de contenu.
         * @param quota  Nombre maximal de trames de contenu. Zéro est refusé :
         *               un tmpfs sans limite est un moyen d'épuiser la RAM.
         */
        Tmpfs(memory::PhysicalMemoryManager& frames, std::uint64_t quota);
        ~Tmpfs() override;

        [[nodiscard]] const char* Name() const override { return "tmpfs"; }
        [[nodiscard]] Inode&
      Root() override { return *m_root; }
        void
                      Destroy(Inode& node) override;

        [[nodiscard]] std::uint64_t UsedPages() const override { return m_used; }
        [[nodiscard]] std::uint64_t PageQuota() const override { return m_quota; }

        [[nodiscard]] bool IsReady() const { return m_root != nullptr; }

        // --- Réservé aux nœuds ---

        /// Prend une trame au gestionnaire, en respectant le quota.
        [[nodiscard]] FsResult<memory::PhysicalPage> AcquirePage();
        void
                                         ReleasePage(memory::PhysicalPage page);

        [[nodiscard]] TmpfsNode* CreateNode(NodeKind kind);
        void
                     DestroyNode(TmpfsNode& node);

    private:
        memory::PhysicalMemoryManager* m_frames = nullptr;
        TmpfsNode*
                     m_root   = nullptr;
        std::uint64_t
                  m_quota  = 0;
        std::uint64_t
                  m_used   = 0;
        std::uint64_t
                  m_nodes  = 0;
    };

}
 // namespace kernel::fs