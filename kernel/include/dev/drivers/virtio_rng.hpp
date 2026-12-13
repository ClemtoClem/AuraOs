#pragma once

/**
 * @file virtio_rng.hpp
 * @brief La source d'entropie virtio (virtio 1.2, §5.4) — `/dev/hwrng`.
 *
 * Un noyau a besoin d'aléa qu'il ne peut pas fabriquer : graines des
 * générateurs, adresses de chargement aléatoires, jetons. Sur machine
 * émulée, la seule source honnête est l'hôte, et virtio-rng est le moyen
 * portable d'y puiser — la même sur les trois architectures.
 *
 * Le protocole tient en une ligne : le pilote tend un tampon, le périphérique
 * le remplit d'octets aléatoires et dit combien.
 */

#include "dev/char_device.hpp"
#include "dev/driver.hpp"
#include "dev/virtio/virtio.hpp"
#include "fs/devfs.hpp"

namespace aura::kernel::dev {

    /// Octets demandés par requête ; une lecture plus longue en enchaîne plusieurs.
    inline constexpr std::uint32_t VIRTIO_RNG_CHUNK = 256;

    class VirtioRng final : public DriverInstance, public CharDevice {
    public:
        static constexpr const char*       NAME         = "virtio-rng";
        static constexpr const char* const COMPATIBLE[] = {"virtio,device4"};
        static constexpr DeviceClass       CLASS        = DeviceClass::Stream;

        [[nodiscard]] static DeviceResult<lib::Box<VirtioRng>> Create(Device& device);

        /// Remplit la vue d'octets aléatoires. Ne rend zéro que sur une vue vide.
        [[nodiscard]] DeviceResult<std::size_t> Read(lib::Span<std::uint8_t> destination) override;

        /// Refusé : l'entropie ne s'écrit pas dans le matériel.
        [[nodiscard]] DeviceResult<std::size_t> Write(lib::Span<const std::uint8_t> source) override;

        /// Public pour `Box::TryMake` ; passer par `Create`.
        explicit VirtioRng(virtio::Transport& transport) : m_transport(&transport) {}

    private:
        virtio::Transport* m_transport;

        virtio::DmaAccess           m_dma{};
        memory::DmaBuffer           m_buffer{};
        lib::Box<virtio::Virtqueue> m_queue{};
        virtio::Activation          m_activation{};
        fs::Publication             m_node{};

        memory::Spinlock m_lock;
    };

    using VirtioRngDriver = InstanceDriver<VirtioRng>;

} // namespace aura::kernel::dev
