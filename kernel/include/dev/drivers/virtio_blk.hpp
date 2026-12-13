#pragma once

/**
 * @file virtio_blk.hpp
 * @brief Le disque virtio (virtio 1.2, §5.2) — le premier stockage réel.
 *
 * ## Ce qu'il apporte
 * Un `BlockDevice` adossé à un vrai support : l'image disque que QEMU expose,
 * qui survit à l'extinction. C'est ce qui manquait au système de fichiers
 * persistant et à l'échange sur fichier : ils n'ont plus qu'à s'écrire
 * au-dessus de `ReadBlocks` / `WriteBlocks`.
 *
 * ## Une requête
 * Trois tampons chaînés : un en-tête que le périphérique lit (type, secteur),
 * les données, et un octet d'état qu'il écrit. Les données passent par un
 * tampon DMA du pilote plutôt que par la vue de l'appelant : celle-ci peut
 * être n'importe où — sur la pile, dans le tas, à cheval sur deux trames non
 * contiguës — et ce serait au pilote de la découper en segments physiques.
 * Copier coûte une passe mémoire ; c'est le prix d'un contrat `BlockDevice`
 * qui n'impose rien à l'appelant.
 *
 * ## Liaison reportée
 * Le modèle de périphériques est mis en service avant l'allocateur DMA, dont
 * ce pilote a besoin. Sa liaison rend donc `ProbeDeferred` à l'amorçage, et
 * `kmain` relance les liaisons en attente une fois le DMA prêt.
 */

#include <cstdint>

#include "dev/block_device.hpp"
#include "dev/driver.hpp"
#include "dev/virtio/virtio.hpp"
#include "fs/devfs.hpp"

namespace aura::kernel::dev {

    /// Un secteur virtio fait toujours 512 octets, quelle que soit la taille
    /// de bloc que le périphérique annonce par ailleurs.
    inline constexpr std::uint32_t VIRTIO_SECTOR_SIZE = 512;

    /// Tampon de transfert : une requête plus longue est découpée.
    inline constexpr std::uint32_t VIRTIO_BLK_BOUNCE = 64 * 1024;

    class VirtioBlk final : public DriverInstance, public BlockDevice {
    public:
        static constexpr const char*       NAME         = "virtio-blk";
        static constexpr const char* const COMPATIBLE[] = {"virtio,device2"};
        static constexpr DeviceClass       CLASS        = DeviceClass::Block;

        [[nodiscard]] static DeviceResult<lib::Box<VirtioBlk>> Create(Device& device);

        [[nodiscard]] std::uint32_t BlockSize() const override { return VIRTIO_SECTOR_SIZE; }
        [[nodiscard]] std::uint64_t BlockCount() const override { return m_capacity; }
        [[nodiscard]] bool          IsReadOnly() const override { return m_read_only; }
        [[nodiscard]] DeviceStatus  Flush() override;

        [[nodiscard]] lib::StringView NodeName() const { return m_node.Name(); }
        [[nodiscard]] lib::StringView Alias() const { return m_alias.Name(); }

        /// Public pour `Box::TryMake` ; passer par `Create`.
        explicit VirtioBlk(virtio::Transport& transport) : m_transport(&transport) {}

    protected:
        [[nodiscard]] DeviceStatus DoRead(std::uint64_t first, std::uint64_t count, lib::Span<std::uint8_t> destination) override;
        [[nodiscard]] DeviceStatus DoWrite(std::uint64_t first, std::uint64_t count, lib::Span<const std::uint8_t> source) override;

    private:
        /// Une requête : en-tête, données éventuelles, état.
        [[nodiscard]] DeviceStatus Request(std::uint32_t type, std::uint64_t sector, std::uint32_t bytes);

        [[nodiscard]] DeviceStatus Publish();

        virtio::Transport* m_transport;
        std::uint64_t      m_capacity   = 0;
        bool               m_read_only  = false;
        bool               m_can_flush  = false;

        // Ordre de déclaration = ordre inverse du démontage. Voir l'en-tête de
        // `dev/driver.hpp` : les nœuds partent d'abord, puis le périphérique
        // est réinitialisé, puis les tampons sont rendus, puis le DMA coupé.
        virtio::DmaAccess          m_dma{};
        memory::DmaBuffer          m_request{};
        memory::DmaBuffer          m_bounce{};
        lib::Box<virtio::Virtqueue> m_queue{};
        virtio::Activation         m_activation{};
        fs::Publication            m_node{};
        fs::Publication            m_alias{};

        /// Le tampon de transfert est unique : une requête à la fois.
        memory::Spinlock m_lock;
    };

    using VirtioBlkDriver = InstanceDriver<VirtioBlk>;

} // namespace aura::kernel::dev
