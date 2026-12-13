#include "dev/device.hpp"

#include "dev/class.hpp"
#include "dev/driver.hpp"
#include "kernel/memory.hpp"

namespace aura::kernel::dev {

// ============================================================================
// CLASSES DE PÉRIPHÉRIQUES
// ============================================================================

const char* Describe(DeviceClass device_class) {
    switch (device_class) {
    case DeviceClass::Generic:             return "générique";
    case DeviceClass::Block:               return "bloc";
    case DeviceClass::Stream:              return "flux";
    case DeviceClass::Network:             return "réseau";
    case DeviceClass::Display:             return "affichage";
    case DeviceClass::Input:               return "entrée";
    case DeviceClass::Audio:               return "audio";
    case DeviceClass::Clock:               return "horloge";
    case DeviceClass::Bus:                 return "bus";
    case DeviceClass::Memory:              return "mémoire";
    case DeviceClass::InterruptController: return "interruptions";
    case DeviceClass::Other:               return "autre";
    }
    return "?";
}

DeviceClass ClassifyPci(std::uint8_t class_code) {
    switch (class_code) {
    case 0x01: return DeviceClass::Block;   // mass storage
    case 0x02: return DeviceClass::Network;
    case 0x03: return DeviceClass::Display;
    case 0x04: return DeviceClass::Audio;   // multimedia
    case 0x05: return DeviceClass::Memory;
    case 0x06: return DeviceClass::Bus;     // bridges
    case 0x07: return DeviceClass::Stream;  // communication
    case 0x09: return DeviceClass::Input;
    case 0x0C: return DeviceClass::Bus;     // serial bus controllers
    case 0x0D: return DeviceClass::Network; // wireless
    default:   return DeviceClass::Generic;
    }
}

// ============================================================================
// NOMS LISIBLES
// ============================================================================

const char* Describe(DeviceError error) {
    switch (error) {
    case DeviceError::NotFound:        return "périphérique introuvable";
    case DeviceError::NotPresent:      return "périphérique absent";
    case DeviceError::OutOfRange:      return "bloc hors du support";
    case DeviceError::Unaligned:       return "transfert non aligné sur un bloc";
    case DeviceError::HardwareError:   return "erreur matérielle";
    case DeviceError::Timeout:         return "le matériel ne répond pas";
    case DeviceError::Busy:            return "occupé";
    case DeviceError::NoMemory:        return "mémoire épuisée";
    case DeviceError::NoSpace:         return "table pleine";
    case DeviceError::ReadOnly:        return "support en lecture seule";
    case DeviceError::NotSupported:    return "opération non prise en charge";
    case DeviceError::InvalidArgument: return "argument invalide";
    case DeviceError::AlreadyExists:   return "existe déjà";
    case DeviceError::ProbeDeferred:   return "liaison reportée";
    }
    return "?";
}

const char* Describe(BusKind kind) {
    switch (kind) {
    case BusKind::Root:     return "bus";
    case BusKind::Virtual:  return "virtuel";
    case BusKind::Platform: return "plateforme";
    case BusKind::Pci:      return "pci";
    case BusKind::Virtio:   return "virtio";
    }
    return "?";
}

const char* Describe(ResourceKind kind) {
    switch (kind) {
    case ResourceKind::None:      return "aucune";
    case ResourceKind::Memory:    return "mmio";
    case ResourceKind::Port:      return "ports";
    case ResourceKind::Interrupt: return "irq";
    }
    return "?";
}

const char* Describe(DeviceState state) {
    switch (state) {
    case DeviceState::Unbound:  return "libre";
    case DeviceState::Probing:  return "sondage";
    case DeviceState::Bound:    return "lié";
    case DeviceState::Deferred: return "en attente";
    }
    return "?";
}

// ============================================================================
// DESCRIPTION
// ============================================================================

DeviceStatus DeviceDescription::AddResource(Resource resource) {
    if (!resource.IsValid()) {
        return lib::Err(DeviceError::InvalidArgument);
    }
    if (resource_count >= MAX_RESOURCES) {
        return lib::Err(DeviceError::NoSpace);
    }
    resources[resource_count++] = resource;
    return {};
}

// ============================================================================
// PÉRIPHÉRIQUE
// ============================================================================

DeviceStatus Device::Assign(const DeviceDescription& description) {
    const std::size_t name_length = description.name.GetLength();
    if (name_length == 0 || name_length > MAX_DEVICE_NAME) {
        return lib::Err(DeviceError::InvalidArgument);
    }

    // La liste est refusée si elle ne tient pas, et non tronquée : une chaîne
    // coupée en son milieu pourrait en devenir une autre, et faire lier le
    // périphérique au mauvais pilote.
    const std::size_t compatible_length = description.compatible.GetLength();
    if (compatible_length > MAX_COMPATIBLE) {
        return lib::Err(DeviceError::InvalidArgument);
    }
    if (description.resource_count > MAX_RESOURCES ||
        description.interrupts.count > MAX_INTERRUPT_CELLS) {
        return lib::Err(DeviceError::InvalidArgument);
    }

    Clear();

    memcpy(m_name, description.name.GetData(), name_length);
    m_name[name_length] = '\0';
    m_name_length       = name_length;

    if (compatible_length != 0) {
        memcpy(m_compatible, description.compatible.GetData(), compatible_length);
    }
    m_compatible[compatible_length] = '\0';
    m_compatible_length             = compatible_length;

    for (std::size_t index = 0; index < description.resource_count; ++index) {
        m_resources[index] = description.resources[index];
    }
    m_resource_count = description.resource_count;
    m_interrupts     = description.interrupts;
    m_pci            = description.pci;

    m_bus      = description.bus;
    m_class    = description.device_class;
    m_parent   = description.parent;
    m_bus_data = description.bus_data;
    m_state    = DeviceState::Unbound;
    m_present  = true;
    return {};
}

DeviceClass Device::Class() const {
    if (m_class != DeviceClass::Generic) {
        return m_class;
    }
    if (m_driver != nullptr) {
        return m_driver->Class();
    }
    return DeviceClass::Generic;
}

void Device::Clear() {
    m_name[0]           = '\0';
    m_name_length       = 0;
    m_compatible[0]     = '\0';
    m_compatible_length = 0;
    m_resource_count    = 0;
    m_interrupts        = InterruptSpecifier{};
    m_pci               = PciIdentity{};
    m_bus               = BusKind::Virtual;
    m_class             = DeviceClass::Generic;
    m_parent            = nullptr;
    m_bus_data          = nullptr;
    m_state             = DeviceState::Unbound;
    m_driver            = nullptr;
    m_driver_data       = nullptr;
    m_present           = false;
}

lib::Option<lib::StringView> Device::CompatibleAt(std::size_t index) const {
    std::size_t position = 0;
    std::size_t current  = 0;

    while (position < m_compatible_length) {
        std::size_t length = 0;
        while (position + length < m_compatible_length && m_compatible[position + length] != '\0') {
            ++length;
        }

        // Une chaîne vide — deux zéros de suite — ne désigne rien : la
        // compter ferait correspondre un pilote dont la table en contient une.
        if (length != 0) {
            if (current == index) {
                return lib::Some{lib::StringView{m_compatible + position, length}};
            }
            ++current;
        }
        position += length + 1;
    }
    return lib::NONE;
}

bool Device::IsCompatible(lib::StringView entry) const {
    if (entry.IsEmpty()) {
        return false;
    }
    for (std::size_t index = 0;; ++index) {
        const auto candidate = CompatibleAt(index);
        if (candidate.IsNone()) {
            return false;
        }
        if (candidate.Value() == entry) {
            return true;
        }
    }
}

const PciIdentity& Device::Pci() const {
    KERNEL_REQUIRE(m_bus == BusKind::Pci, "Device::Pci : périphérique hors du bus PCI");
    return m_pci;
}

lib::Option<Resource> Device::FindResource(ResourceKind kind, std::size_t index) const {
    std::size_t seen = 0;
    for (std::size_t slot = 0; slot < m_resource_count; ++slot) {
        if (m_resources[slot].kind != kind) {
            continue;
        }
        if (seen == index) {
            return lib::Some{m_resources[slot]};
        }
        ++seen;
    }
    return lib::NONE;
}

// ============================================================================
// TABLES D'APPARIEMENT
// ============================================================================

bool PciMatch::Matches(const PciIdentity& identity) const {
    return (vendor == PCI_ANY || vendor == identity.vendor) &&
           (device == PCI_ANY || device == identity.device) &&
           (class_code == PCI_ANY || class_code == identity.class_code) &&
           (subclass == PCI_ANY || subclass == identity.subclass);
}

bool MatchCompatible(const Device& device, lib::Span<const char* const> table) {
    for (const char* entry : table) {
        if (device.IsCompatible(lib::StringView{entry})) {
            return true;
        }
    }
    return false;
}

bool MatchPci(const Device& device, lib::Span<const PciMatch> table) {
    if (device.Bus() != BusKind::Pci) {
        return false;
    }
    for (const PciMatch& entry : table) {
        if (entry.Matches(device.Pci())) {
            return true;
        }
    }
    return false;
}

} // namespace aura::kernel::dev
