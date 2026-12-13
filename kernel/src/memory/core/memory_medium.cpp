#include "memory/core/memory_medium.hpp"

#include "kernel/memory.hpp"
#include "lib/text.hpp"
#include "memory/sync/lock_guard.hpp"
#include "memory/vmm/page_table.hpp"

namespace aura::kernel::memory {

namespace {

    /// Accès volatil : le support est une fenêtre de registres, ou le
    /// compilateur ne doit pas pouvoir fusionner deux accès.
    [[nodiscard]] bool NeedsVolatileAccess(MemoryMediumKind kind) {
        return kind == MemoryMediumKind::Mmio;
    }

    /// Remplit les propriétés d'une région d'amorçage.
    [[nodiscard]] MemoryMediumTraits BootTraits(HAL::MemoryType type) {
        MemoryMediumTraits traits{};

        switch (type) {
        case HAL::MemoryType::Usable:
            traits.access           = MediumAccess::ReadWrite;
            traits.executable       = true;
            traits.dma_capable      = true;
            traits.cache_coherent   = true;
            traits.allocatable      = true;
            traits.shareable        = true;
            traits.write_granularity = 1;
            break;

        case HAL::MemoryType::AcpiReclaimable:
        case HAL::MemoryType::AcpiNvs:
            traits.access         = MediumAccess::ReadOnly;
            traits.cache_coherent = true;
            break;

        case HAL::MemoryType::KernelImage:
            traits.access         = MediumAccess::ReadOnly;
            traits.executable     = true;
            traits.cache_coherent = true;
            break;

        case HAL::MemoryType::Reserved:
        case HAL::MemoryType::Defective:
            traits.access = MediumAccess::None;
            break;
        }

        return traits;
    }

    [[nodiscard]] MemoryMediumKind BootKind(HAL::MemoryType type) {
        switch (type) {
        case HAL::MemoryType::Usable:
        case HAL::MemoryType::KernelImage:
            return MemoryMediumKind::Dram;
        case HAL::MemoryType::AcpiReclaimable:
        case HAL::MemoryType::AcpiNvs:
            return MemoryMediumKind::Firmware;
        case HAL::MemoryType::Reserved:
        case HAL::MemoryType::Defective:
            return MemoryMediumKind::Other;
        }
        return MemoryMediumKind::Other;
    }

} /* namespace */

// ============================================================================
// NOMS LISIBLES
// ============================================================================

const char* Describe(MemoryMediumKind kind) {
    switch (kind) {
    case MemoryMediumKind::Dram:       return "dram";
    case MemoryMediumKind::Sram:       return "sram";
    case MemoryMediumKind::Rom:        return "rom";
    case MemoryMediumKind::NorFlash:   return "nor-flash";
    case MemoryMediumKind::NandFlash:  return "nand-flash";
    case MemoryMediumKind::Nvram:      return "nvram";
    case MemoryMediumKind::Persistent:  return "persistante";
    case MemoryMediumKind::Mmio:        return "mmio";
    case MemoryMediumKind::Framebuffer: return "framebuffer";
    case MemoryMediumKind::Firmware:    return "firmware";
    case MemoryMediumKind::Other:      return "autre";
    }
    return "?";
}

const char* Describe(MediumAccess access) {
    switch (access) {
    case MediumAccess::None:      return "---";
    case MediumAccess::ReadOnly:  return "r--";
    case MediumAccess::WriteOnly: return "-w-";
    case MediumAccess::ReadWrite: return "rw-";
    }
    return "???";
}

// ============================================================================
// SUPPORT ADRESSABLE DIRECTEMENT
// ============================================================================

MemoryStatus DirectMappedMedium::Configure(lib::StringView name, PhysicalRange range,
                                           MemoryMediumKind kind,
                                           MemoryMediumTraits traits) {
    if (name.IsEmpty() || name.GetLength() > MAX_MEDIUM_NAME) {
        return lib::Err(MemoryError::InvalidArgument);
    }
    if (range.IsEmpty()) {
        return lib::Err(MemoryError::InvalidRange);
    }
    if (!range.Start().IsValid()) {
        return lib::Err(MemoryError::InvalidAddress);
    }

    for (std::size_t index = 0; index < name.GetLength(); ++index) {
        m_name[index] = name[index];
    }
    m_name[name.GetLength()] = '\0';
    m_name_length            = name.GetLength();
    m_range                  = range;
    m_kind                   = kind;
    m_traits                 = traits;
    return {};
}

bool DirectMappedMedium::Contains(std::uint64_t offset, std::size_t bytes) const {
    // Deux comparaisons plutôt qu'une addition : offset + bytes peut déborder
    // et passer le contrôle qu'il était censé faire échouer.
    return offset <= m_range.Length() && bytes <= m_range.Length() - offset;
}

MemoryResult<std::size_t> DirectMappedMedium::Read(
    std::uint64_t offset, lib::Span<std::uint8_t> destination) const {
    if (!m_traits.IsReadable()) {
        return lib::Err(MemoryError::PermissionDenied);
    }
    if (!Contains(offset, destination.Size())) {
        return lib::Err(MemoryError::InvalidRange);
    }

    const auto* source =
        DirectPointer<const std::uint8_t>(m_range.Start() + offset);
    if (NeedsVolatileAccess(m_kind)) {
        const volatile std::uint8_t* registers = source;
        for (std::size_t index = 0; index < destination.Size(); ++index) {
            destination[index] = registers[index];
        }
    } else if (!destination.IsEmpty()) {
        memcpy(destination.Data(), source, destination.Size());
    }
    return lib::Ok(destination.Size());
}

MemoryStatus DirectMappedMedium::Write(std::uint64_t offset,
                                       lib::Span<const std::uint8_t> source) {
    if (!m_traits.IsWritable()) {
        return lib::Err(MemoryError::PermissionDenied);
    }
    if (m_traits.erase_before_write) {
        // Cette classe ne connaît aucune commande d'effacement. Prétendre
        // écrire directement dans une flash donnerait un résultat faux sans
        // qu'aucun appelant ne le voie.
        return lib::Err(MemoryError::NotSupported);
    }
    if (!Contains(offset, source.Size())) {
        return lib::Err(MemoryError::InvalidRange);
    }

    auto* destination = DirectPointer<std::uint8_t>(m_range.Start() + offset);
    if (NeedsVolatileAccess(m_kind)) {
        volatile std::uint8_t* registers = destination;
        for (std::size_t index = 0; index < source.Size(); ++index) {
            registers[index] = source[index];
        }
    } else if (!source.IsEmpty()) {
        memcpy(destination, source.Data(), source.Size());
    }
    return {};
}

// ============================================================================
// SUPPORT D'AMORÇAGE
// ============================================================================

MemoryStatus BootRegionMedium::ConfigureBoot(std::size_t index,
                                             const HAL::MemoryRegion& region) {
    if (region.length == 0) {
        return lib::Err(MemoryError::InvalidRange);
    }

    lib::BasicString<MAX_MEDIUM_NAME> name;
    name.Append("boot").AppendDecimal(index);
    if (name.IsTruncated()) {
        return lib::Err(MemoryError::NoSpace);
    }

    return Configure(name.View(),
                     PhysicalRange::FromLength(PhysicalAddress{region.base},
                                               region.length),
                     BootKind(region.type), BootTraits(region.type));
}

// ============================================================================
// REGISTRE
// ============================================================================

MemoryStatus MemoryMediumRegistry::InitialiseFrom(const HAL::BootInfo& info) {
    const LockGuard guard(m_lock);

    if (m_boot_count != 0) {
        return lib::Err(MemoryError::InvalidState);
    }

    for (std::size_t index = 0; index < info.region_count; ++index) {
        const HAL::MemoryRegion& region = info.regions[index];
        if (region.length == 0) {
            continue;
        }
        if (m_boot_count >= HAL::MAX_MEMORY_REGIONS) {
            return lib::Err(MemoryError::NoSpace);
        }

        auto* storage = m_boot_storage + m_boot_count * sizeof(BootRegionMedium);
        auto* medium  = new (static_cast<void*>(storage)) BootRegionMedium();

        const auto configured = medium->ConfigureBoot(index, region);
        if (configured.IsError()) {
            medium->~BootRegionMedium();
            return configured;
        }

        if (!RegisterLocked(*medium)) {
            medium->~BootRegionMedium();
            return lib::Err(MemoryError::NoSpace);
        }
        ++m_boot_count;
    }

    return {};
}

MemoryStatus MemoryMediumRegistry::Register(MemoryMedium& medium) {
    const LockGuard guard(m_lock);

    if (medium.Name().IsEmpty()) {
        return lib::Err(MemoryError::InvalidArgument);
    }
    if (m_count >= CAPACITY) {
        return lib::Err(MemoryError::NoSpace);
    }
    if (FindLocked(medium.Name()) != nullptr) {
        return lib::Err(MemoryError::AlreadyMapped);
    }

    m_media[m_count++] = &medium;
    return {};
}

bool MemoryMediumRegistry::RegisterLocked(MemoryMedium& medium) {
    if (m_count >= CAPACITY || medium.Name().IsEmpty()) {
        return false;
    }
    if (FindLocked(medium.Name()) != nullptr) {
        return false;
    }
    m_media[m_count++] = &medium;
    return true;
}

bool MemoryMediumRegistry::Unregister(MemoryMedium& medium) {
    const LockGuard guard(m_lock);

    for (std::size_t index = 0; index < m_count; ++index) {
        if (m_media[index] != &medium) {
            continue;
        }
        for (std::size_t next = index + 1; next < m_count; ++next) {
            m_media[next - 1] = m_media[next];
        }
        --m_count;
        m_media[m_count] = nullptr;
        return true;
    }
    return false;
}

MemoryMedium* MemoryMediumRegistry::FindLocked(lib::StringView name) const {
    for (std::size_t index = 0; index < m_count; ++index) {
        if (m_media[index]->Name() == name) {
            return m_media[index];
        }
    }
    return nullptr;
}

lib::Option<MemoryMedium*> MemoryMediumRegistry::Find(lib::StringView name) {
    const LockGuard guard(m_lock);
    MemoryMedium*   found = FindLocked(name);
    if (found == nullptr) {
        return lib::NONE;
    }
    return lib::Some{found};
}

lib::Option<const MemoryMedium*> MemoryMediumRegistry::Find(lib::StringView name) const {
    const LockGuard guard(m_lock);
    for (std::size_t index = 0; index < m_count; ++index) {
        if (m_media[index]->Name() == name) {
            return lib::Some{static_cast<const MemoryMedium*>(m_media[index])};
        }
    }
    return lib::NONE;
}

lib::Option<MemoryMedium*> MemoryMediumRegistry::At(std::size_t index) {
    const LockGuard guard(m_lock);
    if (index >= m_count) {
        return lib::NONE;
    }
    return lib::Some{m_media[index]};
}

lib::Option<const MemoryMedium*> MemoryMediumRegistry::At(std::size_t index) const {
    const LockGuard guard(m_lock);
    if (index >= m_count) {
        return lib::NONE;
    }
    return lib::Some{static_cast<const MemoryMedium*>(m_media[index])};
}

lib::Option<MemoryMedium*> MemoryMediumRegistry::FindContaining(PhysicalAddress address) {
    const LockGuard guard(m_lock);
    for (std::size_t index = 0; index < m_count; ++index) {
        if (m_media[index]->Range().Contains(address)) {
            return lib::Some{m_media[index]};
        }
    }
    return lib::NONE;
}

lib::Option<MemoryMedium*> MemoryMediumRegistry::FindByKind(MemoryMediumKind kind,
                                                            std::size_t occurrence) {
    const LockGuard guard(m_lock);
    for (std::size_t index = 0; index < m_count; ++index) {
        if (m_media[index]->Kind() != kind) {
            continue;
        }
        if (occurrence == 0) {
            return lib::Some{m_media[index]};
        }
        --occurrence;
    }
    return lib::NONE;
}

std::size_t MemoryMediumRegistry::Count() const {
    const LockGuard guard(m_lock);
    return m_count;
}

std::size_t MemoryMediumRegistry::Count(MemoryMediumKind kind) const {
    const LockGuard guard(m_lock);
    std::size_t count = 0;
    for (std::size_t index = 0; index < m_count; ++index) {
        count += m_media[index]->Kind() == kind ? std::size_t{1} : std::size_t{0};
    }
    return count;
}

std::uint64_t MemoryMediumRegistry::TotalBytes(MemoryMediumKind kind) const {
    const LockGuard guard(m_lock);
    std::uint64_t total = 0;
    for (std::size_t index = 0; index < m_count; ++index) {
        if (m_media[index]->Kind() == kind) {
            total += m_media[index]->Range().Length();
        }
    }
    return total;
}

MemoryMediumRegistry& MemoryMedia() {
    // `constinit` : aucun constructeur à exécuter, ce qui est indispensable
    // avant que le noyau n'ait de quoi en exécuter un.
    static constinit MemoryMediumRegistry g_media;
    return g_media;
}

MemoryAttributes AttributesForMedium(const MemoryMedium& medium, Privilege privilege) {
    const MemoryMediumTraits traits = medium.Traits();

    MemoryAttributes attributes{};
    attributes.privilege = privilege;
    attributes.global    = privilege == Privilege::Kernel;

    switch (traits.access) {
    case MediumAccess::None:
        attributes.permissions = MemoryPermissions::None;
        break;
    case MediumAccess::ReadOnly:
        attributes.permissions = MemoryPermissions::Read;
        break;
    case MediumAccess::WriteOnly:
        // Aucune architecture ne sait exprimer « écriture sans lecture ».
        // La page doit être présente pour que l'écriture atteigne le support ;
        // l'accesseur typé reste la vraie barrière.
        attributes.permissions = MemoryPermissions::ReadWrite;
        break;
    case MediumAccess::ReadWrite:
        attributes.permissions = MemoryPermissions::ReadWrite;
        break;
    }

    switch (medium.Kind()) {
    case MemoryMediumKind::Mmio:
        attributes.type = MemoryType::Device;
        break;
    case MemoryMediumKind::Framebuffer:
        // Une surface graphique est écrite en masse et jamais relue par le
        // processeur : le write-combining est le seul type qui tienne le débit.
        attributes.type = MemoryType::WriteCombining;
        break;
    case MemoryMediumKind::Nvram:
        // Une écriture dans la NVRAM doit atteindre le support sans attendre
        // une éviction de cache.
        attributes.type = MemoryType::WriteThrough;
        break;
    case MemoryMediumKind::NorFlash:
    case MemoryMediumKind::NandFlash:
        // Une flash est lue comme de la mémoire, mais programmée par commandes.
        attributes.type = MemoryType::Uncached;
        break;
    default:
        attributes.type = MemoryType::Normal;
        break;
    }

    return attributes;
}

} /* namespace aura::kernel::memory */
