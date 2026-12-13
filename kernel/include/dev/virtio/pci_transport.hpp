#pragma once

/**
 * @file pci_transport.hpp
 * @brief Le transport virtio-pci moderne (virtio 1.2, §4.1).
 *
 * Une fonction PCI du constructeur 1AF4. Ses registres ne sont pas à une
 * adresse fixe : la fonction les **annonce** par une liste de capacités
 * « vendor » dans son espace de configuration, chacune désignant une zone
 * d'un BAR — configuration commune, notification, état d'interruption,
 * configuration propre au périphérique. Chaque zone est projetée à part.
 *
 * Les fonctions *transitionnelles* (identifiants 0x1000 à 0x103F), que QEMU
 * expose par défaut, portent ces mêmes capacités à côté de leur interface
 * legacy : seule la voie moderne est employée.
 *
 * ## DMA et IOMMU
 * Le bit maître de bus n'est posé qu'à `EnableDma`, c'est-à-dire quand un
 * pilote de périphérique s'apprête à s'en servir — jamais à l'énumération.
 * Si une IOMMU est présente, la fonction est rattachée au domaine du noyau,
 * où l'allocateur DMA pose ses traductions ; `DisableDma` défait les deux.
 */

#include "dev/driver.hpp"
#include "dev/pci/pci.hpp"
#include "dev/virtio/virtio.hpp"
#include "memory/mmio/mmio_mapping.hpp"

namespace aura::kernel::dev::virtio {

    class PciTransport final : public DriverInstance, public Transport {
    public:
        static constexpr const char* NAME = "virtio-pci";

        /// Tout le constructeur Red Hat/Qumranet ; la plage est vérifiée par `Create`.
        static constexpr PciMatch PCI_IDS[] = {{0x1AF4, PCI_ANY, PCI_ANY, PCI_ANY}};

        [[nodiscard]] static DeviceResult<lib::Box<PciTransport>> Create(Device& device);

        ~PciTransport() override;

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
        [[nodiscard]] DeviceStatus  EnableDma() override;
        void                        DisableDma() override;

        /// Public pour `Box::TryMake` ; passer par `Create`.
        PciTransport(Device& device, const pci::PciDevice& function)
            : m_device(&device), m_function(&function) {}

    protected:
        [[nodiscard]] std::uint32_t ConfigGeneration() override;

    private:
        /// Parcourt les capacités et projette les quatre zones.
        [[nodiscard]] DeviceStatus MapCapabilities(const pci::ConfigSpace& config);

        Device*               m_device;
        const pci::PciDevice* m_function;
        std::uint32_t         m_device_id           = 0;
        std::uint32_t         m_notify_multiplier   = 0;
        bool                  m_attached_to_iommu   = false;

        memory::MmioRegion m_common{};
        memory::MmioRegion m_notify{};
        memory::MmioRegion m_device_config{};
    };

    using PciTransportDriver = InstanceDriver<PciTransport>;

} // namespace aura::kernel::dev::virtio
