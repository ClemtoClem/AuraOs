#pragma once

/**
 * @file bochs_vga.hpp
 * @brief Pilote de la carte VGA standard de QEMU / Bochs (PCI 1234:1111) :
 *        une sortie `VGA-1`.
 *
 * La carte expose, dans son BAR 2 (4 Kio de MMIO) :
 * - `0x000-0x3FF` : l'EDID de l'ecran emule (QEMU, `edid=on` par defaut) ;
 * - `0x500-0x515` : les registres DISPI (Bochs VBE) en acces 16 bits.
 *
 * Le pilote lit l'EDID pour proposer les modes que l'ecran annonce. Le
 * changement de definition passe par le framebuffer (registres VBE via
 * `HAL::Display`) : le framebuffer lineaire (BAR 0) est celui que le chargeur
 * a deja projete, seule sa geometrie change.
 */

#include <cstdint>

#include "dev/driver.hpp"
#include "dev/pci/pci.hpp"
#include "gfx/output.hpp"
#include "memory/mmio/mmio_mapping.hpp"

namespace aura::kernel::dev {

    class BochsVga final : public DriverInstance, public gfx::OutputController {
    public:
        static constexpr const char* NAME = "bochs-vga";
        static constexpr PciMatch PCI_IDS[] = {{0x1234, 0x1111, PCI_ANY, PCI_ANY}};
        static constexpr DeviceClass CLASS = DeviceClass::Display;

        [[nodiscard]] static DeviceResult<lib::Box<BochsVga>> Create(Device& device);
        ~BochsVga() override;

        [[nodiscard]] std::size_t OutputCount() const override { return 1; }
        [[nodiscard]] gfx::ConnectorType Type(std::size_t) const override {
            return gfx::ConnectorType::VGA;
        }
        void Describe(std::size_t index, gfx::OutputInfo& info) override;
        [[nodiscard]] bool Configure(const gfx::OutputRequest* requests, std::size_t count) override;

        BochsVga() = default;

    private:
        [[nodiscard]] bool SetMode(std::uint32_t width, std::uint32_t height);

        memory::MmioRegion m_mmio{};
        gfx::EdidInfo m_edid{};
        gfx::Rotation m_rotation = gfx::Rotation::Normal;
        bool m_registered = false;
    };

    using BochsVgaDriver = InstanceDriver<BochsVga>;

} // namespace aura::kernel::dev
