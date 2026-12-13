#include "hal/display.hpp"

#include "hal/io.hpp"

namespace HAL::Display {

namespace {

    // Interface Bochs VBE, celle de la carte VGA standard de QEMU.
    constexpr std::uint16_t VBE_INDEX = 0x01CE;
    constexpr std::uint16_t VBE_DATA  = 0x01CF;

    constexpr std::uint16_t ID          = 0;
    constexpr std::uint16_t XRES        = 1;
    constexpr std::uint16_t YRES        = 2;
    constexpr std::uint16_t BPP         = 3;
    constexpr std::uint16_t ENABLE      = 4;
    constexpr std::uint16_t VIRT_WIDTH  = 6;
    constexpr std::uint16_t VIRT_HEIGHT = 7;

    constexpr std::uint16_t DISABLED = 0;
    constexpr std::uint16_t ENABLED  = 0x41; // LFB + affichage actif.

    void WriteIndex(std::uint16_t index) {
        HAL::IO::PortOut16(VBE_INDEX, index);
    }

    void WriteData(std::uint16_t value) {
        HAL::IO::PortOut16(VBE_DATA, value);
    }

    std::uint16_t ReadData() {
        return HAL::IO::PortIn16(VBE_DATA);
    }

} /* namespace */

bool IsSupported() {
    WriteIndex(ID);
    const std::uint16_t id = ReadData();
    return id >= 0xB0C0 && id <= 0xB0C5;
}

const char* Name() {
    return IsSupported() ? "bochs-vbe" : "aucun";
}

bool SetMode(std::uint32_t width, std::uint32_t height, std::uint32_t bpp) {
    if (!IsSupported() || width < 320 || height < 200 ||
        width > 4096 || height > 4096 || (bpp != 16 && bpp != 24 && bpp != 32)) {
        return false;
    }

    WriteIndex(ENABLE);
    WriteData(DISABLED);

    WriteIndex(XRES);
    WriteData(static_cast<std::uint16_t>(width));
    WriteIndex(YRES);
    WriteData(static_cast<std::uint16_t>(height));
    WriteIndex(BPP);
    WriteData(static_cast<std::uint16_t>(bpp));
    WriteIndex(VIRT_WIDTH);
    WriteData(static_cast<std::uint16_t>(width));
    WriteIndex(VIRT_HEIGHT);
    WriteData(static_cast<std::uint16_t>(height));

    WriteIndex(ENABLE);
    WriteData(ENABLED);

    // Vérifie que le contrôleur a réellement pris le mode : une carte qui
    // ignore les registres ne doit pas laisser croire à un succès.
    WriteIndex(XRES);
    const auto actual_width = ReadData();
    WriteIndex(YRES);
    const auto actual_height = ReadData();
    return actual_width == static_cast<std::uint16_t>(width) &&
           actual_height == static_cast<std::uint16_t>(height);
}

} /* namespace HAL::Display */
