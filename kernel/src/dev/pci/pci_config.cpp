/**
 * @file pci_config.cpp
 * @brief Les deux chemins d'accès à l'espace de configuration.
 */
#include "dev/pci/pci_config.hpp"

#include "hal/io.hpp"
#include "hal/pci.hpp"
#include "memory/sync/lock_guard.hpp"
#include "memory/sync/spinlock.hpp"

namespace kernel::pci {

namespace {

    // --- Ports du mécanisme historique ---
    constexpr std::uint16_t CONFIG_ADDRESS_PORT = 0x0CF8;
    constexpr std::uint16_t CONFIG_DATA_PORT    = 0x0CFC;

    /// Bit 31 du registre d'adresse : sans lui, le cycle n'est pas émis.
    constexpr std::uint32_t CONFIG_ENABLE = 0x8000'0000u;

    /**
     * @brief Verrou du couple adresse/donnée.
     *
     * Les deux ports forment un état global : écrire l'adresse puis lire la
     * donnée n'est pas atomique, et un second cœur — ou une interruption sur le
     * même cœur — qui s'intercalerait ferait lire le registre de quelqu'un
     * d'autre. Un IrqSpinlock, et non un Spinlock : un gestionnaire
     * d'interruption qui toucherait au PCI s'interbloquerait avec lui-même.
     *
     * L'ECAM n'en a pas besoin : chaque registre y a sa propre adresse, et un
     * accès est un accès mémoire indivisible.
     */
    memory::IrqSpinlock g_port_lock;

    [[nodiscard]] std::uint32_t PortAddress(const PciAddress& address,
                                            std::uint16_t offset) {
        // Les deux bits bas du décalage sont laissés à zéro : le cycle porte
        // toujours sur un mot de quatre octets, et c'est le port de données qui
        // sélectionne l'octet voulu à l'intérieur.
        return CONFIG_ENABLE | (static_cast<std::uint32_t>(address.Bus()) << 16) |
               (static_cast<std::uint32_t>(address.DeviceFunction()) << 8) |
               (offset & 0xFCu);
    }

} /* namespace */

const char* Describe(ConfigMechanism mechanism) {
    switch (mechanism) {
    case ConfigMechanism::None:   return "aucun";
    case ConfigMechanism::PortIo: return "ports 0xCF8/0xCFC";
    case ConfigMechanism::Ecam:   return "ECAM projetée";
    }
    return "inconnu";
}

memory::MemoryStatus ConfigSpace::Initialise(std::uint16_t segment,
                                             std::uint8_t bus_start,
                                             std::uint8_t bus_end,
                                             memory::PhysicalAddress ecam_base,
                                             std::uint64_t ecam_size) {
    if (bus_end < bus_start) {
        return lib::Err(memory::MemoryError::InvalidRange);
    }

    m_segment   = segment;
    m_bus_start = bus_start;
    m_bus_end   = bus_end;

    if (!ecam_base.IsNull() && ecam_size != 0) {
        auto window = memory::MapDevice(ecam_base, ecam_size, "pci-ecam");
        if (window.IsError()) {
            return lib::Err(window.Error());
        }
        m_window = new (static_cast<void*>(m_storage))
            memory::MmioRegion(static_cast<memory::MmioRegion&&>(window.Value()));
        m_mechanism = ConfigMechanism::Ecam;
        return {};
    }

    // Pas d'ECAM. Les ports restent, là où ils existent — et seul le segment
    // zéro leur est accessible : le mécanisme historique n'a aucun champ pour
    // en désigner un autre.
    if (HAL::Pci::HasPortAccess() && segment == 0) {
        m_mechanism = ConfigMechanism::PortIo;
        return {};
    }

    m_mechanism = ConfigMechanism::None;
    return lib::Err(memory::MemoryError::NotPresent);
}

bool ConfigSpace::Accepts(const PciAddress& address, std::uint16_t offset,
                          std::uint16_t width) const {
    if (!Covers(address)) {
        return false;
    }
    // Un accès doit être aligné sur sa propre largeur : le pont hôte ignore les
    // bits bas de l'adresse, et un accès désaligné rendrait silencieusement le
    // registre aligné qui précède.
    if ((offset & (width - 1)) != 0) {
        return false;
    }
    return offset + width <= ConfigSize();
}

memory::VirtualAddress ConfigSpace::EcamAddress(const PciAddress& address,
                                                std::uint16_t offset) const {
    // Un mébioctet par bus, 4 Kio par fonction. Le décalage se compte depuis
    // `bus_start` et non depuis zéro : un segment qui ne commence pas au bus 0
    // ferait autrement lire hors de sa fenêtre.
    const std::uint64_t bus_offset =
        static_cast<std::uint64_t>(address.Bus() - m_bus_start) << 20;
    const std::uint64_t function_offset =
        static_cast<std::uint64_t>(address.DeviceFunction()) << 12;

    return m_window->Base() + bus_offset + function_offset + offset;
}

// ============================================================================
// Lecture
// ============================================================================
lib::Option<std::uint32_t> ConfigSpace::Read32(const PciAddress& address,
                                               std::uint16_t offset) const {
    if (!Accepts(address, offset, 4)) {
        return lib::NONE;
    }

    if (m_mechanism == ConfigMechanism::Ecam) {
        return lib::Some(memory::Register<std::uint32_t>{EcamAddress(address, offset)}
                             .Read());
    }

    memory::LockGuard<memory::IrqSpinlock> guard(g_port_lock);
    HAL::IO::PortOut32(CONFIG_ADDRESS_PORT, PortAddress(address, offset));
    return lib::Some(HAL::IO::PortIn32(CONFIG_DATA_PORT));
}

lib::Option<std::uint16_t> ConfigSpace::Read16(const PciAddress& address,
                                               std::uint16_t offset) const {
    if (!Accepts(address, offset, 2)) {
        return lib::NONE;
    }

    if (m_mechanism == ConfigMechanism::Ecam) {
        return lib::Some(memory::Register<std::uint16_t>{EcamAddress(address, offset)}
                             .Read());
    }

    memory::LockGuard<memory::IrqSpinlock> guard(g_port_lock);
    HAL::IO::PortOut32(CONFIG_ADDRESS_PORT, PortAddress(address, offset));
    // Le cycle porte sur le mot aligné ; le bit 1 du décalage choisit laquelle
    // de ses deux moitiés le port de données présente.
    return lib::Some(HAL::IO::PortIn16(
        static_cast<std::uint16_t>(CONFIG_DATA_PORT + (offset & 2u))));
}

lib::Option<std::uint8_t> ConfigSpace::Read8(const PciAddress& address,
                                             std::uint16_t offset) const {
    if (!Accepts(address, offset, 1)) {
        return lib::NONE;
    }

    if (m_mechanism == ConfigMechanism::Ecam) {
        return lib::Some(memory::Register<std::uint8_t>{EcamAddress(address, offset)}
                             .Read());
    }

    memory::LockGuard<memory::IrqSpinlock> guard(g_port_lock);
    HAL::IO::PortOut32(CONFIG_ADDRESS_PORT, PortAddress(address, offset));
    return lib::Some(HAL::IO::PortIn8(
        static_cast<std::uint16_t>(CONFIG_DATA_PORT + (offset & 3u))));
}

// ============================================================================
// Écriture
// ============================================================================
memory::MemoryStatus ConfigSpace::Write32(const PciAddress& address,
                                          std::uint16_t offset,
                                          std::uint32_t value) const {
    if (!Accepts(address, offset, 4)) {
        return lib::Err(memory::MemoryError::InvalidAddress);
    }

    if (m_mechanism == ConfigMechanism::Ecam) {
        memory::Register<std::uint32_t>{EcamAddress(address, offset)}.Write(value);
        m_window->Barrier();
        return {};
    }

    memory::LockGuard<memory::IrqSpinlock> guard(g_port_lock);
    HAL::IO::PortOut32(CONFIG_ADDRESS_PORT, PortAddress(address, offset));
    HAL::IO::PortOut32(CONFIG_DATA_PORT, value);
    return {};
}

memory::MemoryStatus ConfigSpace::Write16(const PciAddress& address,
                                          std::uint16_t offset,
                                          std::uint16_t value) const {
    if (!Accepts(address, offset, 2)) {
        return lib::Err(memory::MemoryError::InvalidAddress);
    }

    if (m_mechanism == ConfigMechanism::Ecam) {
        memory::Register<std::uint16_t>{EcamAddress(address, offset)}.Write(value);
        m_window->Barrier();
        return {};
    }

    memory::LockGuard<memory::IrqSpinlock> guard(g_port_lock);
    HAL::IO::PortOut32(CONFIG_ADDRESS_PORT, PortAddress(address, offset));
    HAL::IO::PortOut16(static_cast<std::uint16_t>(CONFIG_DATA_PORT + (offset & 2u)),
                       value);
    return {};
}

memory::MemoryStatus ConfigSpace::Write8(const PciAddress& address,
                                         std::uint16_t offset,
                                         std::uint8_t value) const {
    if (!Accepts(address, offset, 1)) {
        return lib::Err(memory::MemoryError::InvalidAddress);
    }

    if (m_mechanism == ConfigMechanism::Ecam) {
        memory::Register<std::uint8_t>{EcamAddress(address, offset)}.Write(value);
        m_window->Barrier();
        return {};
    }

    memory::LockGuard<memory::IrqSpinlock> guard(g_port_lock);
    HAL::IO::PortOut32(CONFIG_ADDRESS_PORT, PortAddress(address, offset));
    HAL::IO::PortOut8(static_cast<std::uint16_t>(CONFIG_DATA_PORT + (offset & 3u)),
                      value);
    return {};
}

} /* namespace kernel::pci */