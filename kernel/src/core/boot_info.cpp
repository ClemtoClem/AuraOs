#include "hal/boot_info.hpp"

#include "hal/hal.hpp"
#include "kernel/memory.hpp"
#include "kernel/string.hpp"

namespace HAL {

namespace {

    /// Placé en .bss : rempli par le code d'architecture pendant EarlyInit.
    BootInfo g_boot_info{};

} /* namespace */

const BootInfo& GetBootInfo() {
    return g_boot_info;
}

const char* MemoryTypeName(MemoryType type) {
    switch (type) {
    case MemoryType::Usable:          return "utilisable";
    case MemoryType::Reserved:        return "réservée";
    case MemoryType::AcpiReclaimable: return "ACPI récup.";
    case MemoryType::AcpiNvs:         return "ACPI NVS";
    case MemoryType::Defective:       return "défectueuse";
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

    g_boot_info.command_line    = "";
    g_boot_info.bootloader_name = "inconnu";
    g_boot_info.kernel_start    = reinterpret_cast<PhysAddr>(_kernel_start);
    g_boot_info.kernel_end      = reinterpret_cast<PhysAddr>(_kernel_end);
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

bool AddProcessor(std::uint64_t hardware_id, bool usable) {
    if (g_boot_info.processor_count >= MAX_PROCESSORS) {
        return false;
    }

    // Le même processeur peut être décrit deux fois : l'ACPI déclare parfois un
    // cœur à la fois en Local APIC et en Local x2APIC. Le premier vu gagne.
    for (std::size_t index = 0; index < g_boot_info.processor_count; ++index) {
        if (g_boot_info.processors[index].hardware_id == hardware_id) {
            return false;
        }
    }

    g_boot_info.processors[g_boot_info.processor_count++] =
        ProcessorInfo{hardware_id, usable};
    return true;
}

bool AddMemoryAffinity(PhysAddr base, std::uint64_t length, std::uint32_t node,
                       bool usable) {
    if (length == 0 || g_boot_info.memory_affinity_count >= MAX_MEMORY_AFFINITIES) {
        return false;
    }
    if (node >= MAX_NUMA_NODES) {
        // Un nœud au-delà de ce que cette compilation sait décrire. L'ignorer
        // vaut mieux que de rattacher sa mémoire au mauvais : elle rejoindra le
        // nœud zéro par défaut, ce qui est faux mais sans danger.
        return false;
    }

    g_boot_info.memory_affinities[g_boot_info.memory_affinity_count++] =
        MemoryAffinity{base, length, node, usable};
    return true;
}

bool SetProcessorNode(std::uint64_t hardware_id, std::uint32_t node) {
    if (node >= MAX_NUMA_NODES) {
        return false;
    }

    for (std::size_t index = 0; index < g_boot_info.processor_count; ++index) {
        if (g_boot_info.processors[index].hardware_id == hardware_id) {
            g_boot_info.processor_node[index] = node;
            return true;
        }
    }
    return false;
}

bool SetNumaDistances(const std::uint8_t* values, std::size_t count) {
    if (values == nullptr || count == 0 || count > MAX_NUMA_NODES) {
        return false;
    }

    for (std::size_t from = 0; from < count; ++from) {
        for (std::size_t to = 0; to < count; ++to) {
            g_boot_info.numa_distances[from][to] = values[from * count + to];
        }
    }
    g_boot_info.numa_distance_nodes = count;
    return true;
}

} /* namespace detail */

} /* namespace HAL */