#pragma once

/**
 * @file devfs.hpp
 * @brief Les périphériques exposés en fichiers, sous `/dev`.
 *
 * ## Un second pilote de système de fichiers, rien de plus
 * Aucun mécanisme nouveau : `Inode` est déjà virtuel, `NodeKind::Device`
 * existait, la table de montage traverse `/dev` d'elle-même. Un nœud de
 * périphérique est un inode dont `Read` et `Write` appellent le pilote.
 *
 * ## Qui crée les nœuds
 * **Les pilotes**, par `Publish`, quand ils se saisissent d'un périphérique —
 * jamais un appel du VFS : `mknod` n'existe pas, et `Create` est refusé. Un
 * nœud qui ne désignerait aucun pilote n'aurait rien à répondre.
 *
 * Les liens symboliques, eux, se créent librement, par le VFS comme par le
 * noyau (`Alias`) : `/dev/disk0` n'est qu'un nom de plus pour `/dev/ram0`.
 *
 * ## Un accès non aligné est refusé, pas corrigé
 * Un inode manipule des octets, un périphérique de bloc des blocs entiers.
 * Aligner à la volée demanderait un cache de pages, qui n'existe pas ; le
 * faire à moitié ici le rendrait invisible et irremplaçable. Le jour où le
 * cache existera, `PageProvider` sera son interface, et ce fichier n'aura pas
 * à changer.
 *
 * ## Un périphérique qui part pendant qu'on le lit
 * Un fichier ouvert tient l'inode, pas le pilote. `Withdraw` coupe donc le
 * lien entre les deux, puis **attend** que les opérations déjà entrées
 * ressortent : au retour, le pilote peut détruire son objet sans qu'une
 * lecture en cours ne le touche encore. Les opérations suivantes rendent
 * `NoDevice`.
 */

#include <cstddef>
#include <cstdint>

#include "dev/block_device.hpp"
#include "dev/char_device.hpp"
#include "fs/file_system.hpp"
#include "fs/path.hpp"
#include "lib/text.hpp"
#include "memory/sync/atomic.hpp"

namespace aura::kernel::fs {

    /// Nœuds maximaux dans `/dev`, liens compris.
    inline constexpr std::size_t DEVFS_MAX_NODES = 64;

    class DevFs;

    class DevFsNode final : public Inode {
    public:
        DevFsNode(DevFs& owner, NodeKind kind);

        [[nodiscard]] NodeAttributes Attributes() const override;

        // --- Périphérique ---

        [[nodiscard]] FsResult<std::uint64_t> Read(std::uint64_t offset,
                                                   void*         destination,
                                                   std::uint64_t length) override;
        [[nodiscard]] FsResult<std::uint64_t> Write(std::uint64_t offset,
                                                    const void*   source,
                                                    std::uint64_t length) override;
        [[nodiscard]] FsStatus Truncate(std::uint64_t length) override;

        // --- Répertoire : la racine seule ---

        [[nodiscard]] FsResult<Inode*> Lookup(lib::StringView name) override;
        [[nodiscard]] FsResult<Inode*> Create(lib::StringView name, NodeKind kind) override;
        [[nodiscard]] FsResult<Inode*> CreateSymlink(lib::StringView name,
                                                     lib::StringView target) override;
        [[nodiscard]] FsStatus Unlink(lib::StringView name) override;
        [[nodiscard]] lib::Option<DirectoryEntry> ReadDir(std::size_t index) override;
        /// Vide le cache d'écriture d'un support bloc.
        [[nodiscard]] FsStatus Sync() override;

        // --- Lien symbolique ---

        [[nodiscard]] FsResult<lib::StringView> ReadLink() const override;

        [[nodiscard]] lib::StringView Name() const { return {m_name, m_name_length}; }

        [[nodiscard]] bool IsBlock() const { return m_interface == Interface::Block; }
        [[nodiscard]] bool IsChar() const { return m_interface == Interface::Char; }

    private:
        friend class DevFs;

        enum class Interface : std::uint8_t { None, Char, Block };

        /**
         * @brief Entre dans une opération sur le pilote.
         * @returns `false` si le périphérique a été retiré ; rien n'est alors
         *          compté, et l'appelant ne doit pas appeler `Leave`.
         */
        [[nodiscard]] bool Enter() const;
        void               Leave() const;

        FsResult<std::uint64_t> ReadBlock(std::uint64_t offset, void* destination, std::uint64_t length);
        FsResult<std::uint64_t> WriteBlock(std::uint64_t offset, const void* source, std::uint64_t length);

        DevFs* m_owner;

        char        m_name[MAX_NAME + 1]{};
        std::size_t m_name_length = 0;

        Interface         m_interface = Interface::None;
        dev::CharDevice*  m_char      = nullptr;
        dev::BlockDevice* m_block     = nullptr;

        /// Opérations entrées et pas encore ressorties. `mutable` : lire les
        /// attributs d'un périphérique est aussi une opération sur lui.
        mutable memory::Atomic<std::uint32_t> m_active{0};
        /// Posé par `Withdraw`, jamais retiré : un nœud retiré ne revit pas.
        mutable memory::Atomic<bool> m_detached{false};

        /// NodeKind::SymLink — la cible, copiée et terminée par un zéro.
        char        m_target[MAX_PATH]{};
        std::size_t m_target_length = 0;
    };

    /**
     * @brief Un nœud publié dans `/dev`, retiré à la destruction.
     *
     * C'est la forme RAII de `Publish` / `Withdraw` : un pilote range sa
     * publication parmi les membres de son instance, **après** l'objet qu'elle
     * désigne. Les membres se détruisant dans l'ordre inverse de leur
     * déclaration, le nœud est retiré — et les opérations en cours attendues —
     * avant que l'objet ne disparaisse. Aucun `Unbind` n'a à y penser.
     *
     * Déplaçable, jamais copiable : un nœud n'a qu'un responsable.
     */
    class Publication {
    public:
        constexpr Publication() = default;

        Publication(const Publication&)            = delete;
        Publication& operator=(const Publication&) = delete;

        Publication(Publication&& other) noexcept;
        Publication& operator=(Publication&& other) noexcept;

        ~Publication() { Reset(); }

        /// Retire le nœud maintenant. Sans effet sur une publication vide.
        void Reset();

        [[nodiscard]] bool            IsActive() const { return m_owner != nullptr; }
        [[nodiscard]] lib::StringView Name() const { return m_name.View(); }

    private:
        friend class DevFs;

        Publication(DevFs& owner, lib::StringView name);

        DevFs*                   m_owner = nullptr;
        lib::BasicString<MAX_NAME> m_name{};
    };

    class DevFs final : public FileSystem {
    public:
        DevFs();
        ~DevFs() override;

        [[nodiscard]] const char* Name() const override { return "devfs"; }
        [[nodiscard]] Inode&      Root() override { return *m_root; }
        void                      Destroy(Inode& node) override;

        [[nodiscard]] bool IsReady() const { return m_root != nullptr; }

        // --- Publication, par les pilotes ---

        /// Publie un flux d'octets sous `/dev/<name>`, jusqu'à la destruction du résultat.
        [[nodiscard]] FsResult<Publication> Publish(lib::StringView name, dev::CharDevice& device);

        /// Publie un support adressé par blocs sous `/dev/<name>`.
        [[nodiscard]] FsResult<Publication> Publish(lib::StringView name, dev::BlockDevice& device);

        /// Crée le lien `/dev/<name>` vers `target`, relatif à `/dev` s'il ne commence pas par `/`.
        [[nodiscard]] FsResult<Publication> Alias(lib::StringView name, lib::StringView target);

        /**
         * @brief Retire un nœud, quel qu'il soit.
         *
         * Pour un nœud de périphérique, attend que les opérations en cours se
         * terminent : au retour, le pilote peut détruire son objet.
         *
         * @warning Jamais sous un verrou à interruptions masquées : l'attente
         *          dépend d'un fil peut-être préempté sur ce même cœur.
         */
        [[nodiscard]] FsStatus Withdraw(lib::StringView name);

        [[nodiscard]] std::size_t NodeCount() const;

    private:
        friend class DevFsNode;

        [[nodiscard]] FsResult<DevFsNode*> Insert(lib::StringView name, NodeKind kind);
        [[nodiscard]] DevFsNode**          FindSlot(lib::StringView name);
        void                               DestroyNode(DevFsNode& node);

        DevFsNode* m_root = nullptr;
        DevFsNode* m_entries[DEVFS_MAX_NODES]{};
    };

    /**
     * @brief Crée le devfs et le monte sur `/dev`.
     *
     * Crée aussi le répertoire `/dev` dans le système de fichiers racine :
     * inutile à la résolution, que la table de montage fait seule, mais sans
     * lui `ls /` ne montrerait pas `/dev`.
     */
    [[nodiscard]] FsStatus InitialiseDeviceFileSystem();

    /// Le devfs. Valide après `InitialiseDeviceFileSystem`.
    [[nodiscard]] DevFs& DeviceFileSystem();

    /// Échec d'une publication, rendu dans le domaine du pilote qui l'a demandée.
    [[nodiscard]] dev::DeviceError ToDeviceError(FsError error);

} // namespace aura::kernel::fs
