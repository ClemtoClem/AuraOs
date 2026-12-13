#pragma once

/**
 * @file mmio_transport.hpp
 * @brief Le transport virtio-mmio (virtio 1.2, §4.2).
 *
 * Une fenêtre de registres déclarée par le Device Tree (`virtio,mmio`). La
 * machine `virt` d'AArch64 en déclare trente-deux, celle de RISC-V huit ; la
 * plupart sont **vides**, et le seul moyen de le savoir est de lire leur
 * registre `DeviceID` — ce que `Match` n'a pas le droit de faire. C'est donc
 * `Create` qui le découvre, et qui rend `NotPresent` pour un emplacement vide :
 * le périphérique reste libre, sans que rien ne soit tenu.
 *
 * Seule la version 2 des registres est acceptée ; la version 1 est l'interface
 * legacy, dont les files se déclarent autrement.
 */

#include "dev/driver.hpp"
#include "dev/virtio/virtio.hpp"
#include "memory/mmio/mmio_mapping.hpp"

namespace aura::kernel::dev::virtio {

    class MmioTransport final : public DriverInstance, public Transport {
    public:
        static constexpr const char*       NAME         = "virtio-mmio";
        static constexpr const char* const COMPATIBLE[] = {"virtio,mmio"};

        [[nodiscard]] static DeviceResult<lib::Box<MmioTransport>> Create(Device& device);

        /// Retire le périphérique déclaré, puis démappe la fenêtre.
        ~MmioTransport() override;

        [[nodiscard]] std::uint32_t DeviceId() const override { return m_device_id; }
        [[nodiscard]] std::uint8_t  ReadStatus() override;
        void                        WriteStatus(std::uint8_t status) override;
        [[nodiscard]] std::uint64_t DeviceFeatures() override;
        void                        WriteDriverFeatures(std::uint64_t features) override;
        [[nodiscard]] std::uint16_t QueueMaxSize(std::uint16_t index) override;
        [[nodiscard]] DeviceStatus  EnableQueue(std::uint16_t index, std::uint16_t size,
                                                memory::DeviceAddress descriptors,
                                                memory::DeviceAddress driver_area,
                                                memory::DeviceAddress device_area) override;
        void                        Notify(std::uint16_t index) override;
        [[nodiscard]] std::uint32_t ReadConfig32(std::uint32_t offset) override;
        [[nodiscard]] std::uint8_t  ReadConfig8(std::uint32_t offset) override;
        void WriteConfig32(std::uint32_t offset, std::uint32_t value) override;
        void WriteConfig8(std::uint32_t offset, std::uint8_t value) override;

        /// Public pour `Box::TryMake` ; passer par `Create`.
        explicit MmioTransport(Device& device) : m_device(&device) {}

    protected:
        [[nodiscard]] std::uint32_t ConfigGeneration() override;

    private:
        [[nodiscard]] std::uint32_t Read32(std::uint32_t offset) const;
        void                        Write32(std::uint32_t offset, std::uint32_t value) const;

        Device*            m_device;
        memory::MmioRegion m_registers{};
        std::uint32_t      m_device_id = 0;
    };

    using MmioTransportDriver = InstanceDriver<MmioTransport>;

} // namespace aura::kernel::dev::virtio
