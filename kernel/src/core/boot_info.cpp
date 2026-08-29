#include "hal/boot_info.hpp"

#include "hal/hal.hpp"
#include "kernel/memory.hpp"
#include "kernel/string.hpp"

namespace HAL {

namespace {

    /// Placee en .bss : remplie par le code d'architecture pendant EarlyInit.
    BootInfo g_boot_info{};

} /* namespace */

const BootInfo& GetBootInfo() {
    return g_boot_info;
}

const char* MemoryTypeName(MemoryType type) {
    switch (type) {
    case MemoryType::Usable:          return "utilisable";
    case MemoryType::Reserved:        return "reservee";
    case MemoryType::AcpiReclaimable: return "ACPI recup.";
    case MemoryType::AcpiNvs:         return "ACPI NVS";
    case MemoryType::Defective:       return "defectueuse";
    case MemoryType::KernelImage:     return "noyau";
    }
    return "inconnue";
}

namespace detail {

BootInfo& MutableBootInfo() {
    return g_boot_info;
}

void ResetBootInfo() {
    memset(&g_boot_info, 0, sizeof(g_boot_info));

    g_boot_info.command_line     = "";
    g_boot_info.bootloader_name  = "inconnu";
    g_boot_info.kernel_start     = reinterpret_cast<PhysAddr>(_kernel_start);
    g_boot_info.kernel_end       = reinterpret_cast<PhysAddr>(_kernel_end);
}

bool AddMemoryRegion(PhysAddr base, std::uint64_t length, MemoryType type) {
    if (length == 0 || g_boot_info.region_count >= MAX_MEMORY_REGIONS) {
        return false;
    }

    g_boot_info.regions[g_boot_info.region_count++] = MemoryRegion{base, length, type};

    if (type == MemoryType::Usable) {
        g_boot_info.usable_memory += length;
    }
    if (base + length > g_boot_info.highest_address) {
        g_boot_info.highest_address = base + length;
    }

    return true;
}

} /* namespace detail */

} /* namespace HAL */
