/**
 * @file pci_platform.cpp
 * @brief Registre des ponts hôtes PCI, alimenté pendant l'amorçage.
 *
 * Stockage statique et partagé par les trois architectures : seule la source
 * diffère — table MCFG sur x86_64, Device Tree ailleurs — et il n'y a aucune
 * raison d'en écrire trois exemplaires.
 */
#include "hal/pci.hpp"

namespace HAL::Pci {

namespace {

    HostBridge  g_bridges[MAX_HOST_BRIDGES]{};
    std::size_t g_count = 0;

} /* namespace */

std::size_t HostBridgeCount(void) {
    return g_count;
}

HostBridge HostBridgeAt(std::size_t index) {
    return (index < g_count) ? g_bridges[index] : HostBridge{};
}

namespace detail {

bool AddHostBridge(std::uint64_t ecam_base, std::uint64_t ecam_size,
                   std::uint16_t segment, std::uint8_t bus_start,
                   std::uint8_t bus_end) {
    if (g_count >= MAX_HOST_BRIDGES) {
        return false;
    }
    if (ecam_base == 0 || ecam_size == 0 || bus_end < bus_start) {
        return false;
    }

    // Un même segment déclaré deux fois — le firmware peut lister le pont dans
    // plusieurs tables — donnerait deux fenêtres pour le même bus, et le
    // parcours énumérerait chaque périphérique en double.
    for (std::size_t index = 0; index < g_count; ++index) {
        if (g_bridges[index].segment == segment) {
            return false;
        }
    }

    // La fenêtre doit pouvoir contenir les bus annoncés : chaque bus occupe
    // 1 Mio d'espace de configuration. Un firmware qui annoncerait 256 bus dans
    // une fenêtre de 16 Mio ferait lire, pour les bus hauts, de la mémoire qui
    // ne lui appartient pas.
    const std::uint64_t declared = (static_cast<std::uint64_t>(bus_end) -
                                    static_cast<std::uint64_t>(bus_start) + 1) << 20;
    if (declared > ecam_size) {
        const auto capacity = static_cast<std::uint32_t>(ecam_size >> 20);
        if (capacity == 0) {
            return false;
        }
        bus_end = static_cast<std::uint8_t>(bus_start + capacity - 1);
    }

    g_bridges[g_count] = HostBridge{ecam_base, ecam_size, segment, bus_start, bus_end};
    ++g_count;
    return true;
}

} /* namespace detail */

} /* namespace HAL::Pci */