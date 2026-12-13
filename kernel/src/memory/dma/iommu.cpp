/**
 * @file iommu.cpp
 * @brief Allocateur d'adresses de périphérique, domaines et gestionnaire.
 */
#include "memory/dma/iommu.hpp"

#include "arch/current_iommu.hpp"

namespace aura::kernel::memory {

// ============================================================================
// Messages
// ============================================================================

const char * Describe(DmaPermissions permissions) {
    switch (permissions) {
    case DmaPermissions::None:
      return "--";
    case DmaPermissions::Read:
      return "r-";
    case DmaPermissions::Write:
     return "-w";
    case DmaPermissions::ReadWrite: return "rw";
    }
    return "??";
}

const char* Describe(DmaAccess access) {
    switch (access) {
    case DmaAccess::Read:
    return "lecture";
    case DmaAccess::Write:   return "écriture";
    case DmaAccess::Unknown: return "inconnu";
    }
    return "inconnu";
}

const char* Describe(DmaFaultReason reason) {
    switch (reason) {
    case DmaFaultReason::NotMapped:
         return "adresse non mappée";
    case DmaFaultReason::PermissionDenied:  return "droits insuffisants";
    case DmaFaultReason::DeviceNotAttached: return "périphérique sans domaine";
    case DmaFaultReason::MalformedTable:
    return "table de traduction malformée";
    case DmaFaultReason::Unknown:
           return "cause non qualifiee";
    }
    return "cause non qualifiee";
}

// ============================================================================
// Allocateur d'adresses de périphérique
// ============================================================================

void DeviceAddressAllocator::Initialise(DeviceRange window) {
    m_count = 0;
    m_ready = false;

    if (window.IsEmpty()) {
        return;
    }

    // La première page n'est jamais distribuée : une adresse de périphérique
    // nulle doit rester reconnaissable comme invalide. Une fenêtre qui
    // commencerait à zéro et servirait sa première page rendrait indiscernables
    // « pas encore alloué » et « alloué, tout en bas ».
    DeviceAddress start = window.Start();
    if (start.IsNull()) {
        start = DeviceAddress{Page::SIZE};
    }
    if (start >= window.End()) {
        return;
    }

    m_free[0] = DeviceRange::FromBounds(start, window.End());
    m_count   = 1;
    m_ready   = true;
}

void DeviceAddressAllocator::Reset() {
    m_count = 0;
    m_ready = false;
}

MemoryResult<DeviceAddress> DeviceAddressAllocator::Allocate(std::uint64_t bytes,
                                                             std::uint64_t alignment) {
    if (bytes == 0) {
        return lib::Err(MemoryError::InvalidRange);
    }
    if (alignment == 0 || (alignment & (alignment - 1)) != 0) {
        return lib::Err(MemoryError::InvalidAlignment);
    }
    if (!m_ready) {
        return lib::Err(MemoryError::InvalidState);
    }

    // Premier ajustement. La liste est courte et triée ; un parcours linéaire
    // coûte moins qu'une structure d'index, et le chemin n'est pas chaud.
    for (std::size_t index = 0; index < m_count; ++index) {
        const DeviceRange fragment = m_free[index];
        const DeviceAddress start  = fragment.Start().AlignUp(alignment);

        // Le calcul se fait sur les bornes, jamais sur `start + bytes` seul :
        // une demande démesurée déborderait l'entier et paraîtrait tenir.
        if (start < fragment.Start() || start >= fragment.End()) {
            continue;
        }
        if (fragment.End() - start < bytes) {
            continue;
        }

        const DeviceRange taken = DeviceRange::FromLength(start, bytes);

        // Le fragment se scinde en au plus deux restes : l'espace perdu par
        // l'alignement devant, et ce qui dépasse derrière.
        const DeviceRange before = DeviceRange::FromBounds(fragment.Start(), taken.Start());
        const DeviceRange after  = DeviceRange::FromBounds(taken.End(), fragment.End());

        // Retirer avant de réinsérer : sinon un fragment scindé en deux pourrait
        // demander une place de plus que la liste n'en a, alors qu'il en libère
        // une en partant.
        for (std::size_t shift = index + 1; shift < m_count; ++shift) {
            m_free[shift - 1] = m_free[shift];
        }
        --m_count;

        if (!before.IsEmpty()) {
            Insert(before);
        }
        if (!after.IsEmpty()) {
            Insert(after);
        }

        return lib::Ok(taken.Start());
    }

    return lib::Err(MemoryError::NoSpace);
}

void DeviceAddressAllocator::Free(DeviceAddress address, std::uint64_t bytes) {
    if (bytes == 0) {
        return;
    }
    Insert(DeviceRange::FromLength(address, bytes));
}

void DeviceAddressAllocator::Insert(DeviceRange range) {
    if (range.IsEmpty()) {
        return;
    }

    // Place triée, pour que la fusion n'ait à regarder que les deux voisins.
    std::size_t position = 0;
    while (position < m_count && m_free[position].Start() < range.Start()) {
        ++position;
    }

    // Fusion avec le voisin de gauche, s'il touche.
    if (position > 0 && m_free[position - 1].End() == range.Start()) {
        range = DeviceRange::FromBounds(m_free[position - 1].Start(), range.End());
        --position;
        for (std::size_t shift = position + 1; shift < m_count; ++shift) {
            m_free[shift - 1] = m_free[shift];
        }
        --m_count;
    }

    // Puis avec celui de droite.
    if (position < m_count && range.End() == m_free[position].Start()) {
        range = DeviceRange::FromBounds(range.Start(), m_free[position].End());
        for (std::size_t shift = position + 1; shift < m_count; ++shift) {
            m_free[shift - 1] = m_free[shift];
        }
        --m_count;
    }

    if (m_count >= MAX_FREE_RANGES) {
        // La liste est pleine. Perdre la plage est préférable à en écraser une
        // autre : l'espace d'adressage d'un périphérique se compte en
        // téraoctets, et la prochaine allocation échouera franchement par
        // `NoSpace` plutôt que de distribuer deux fois la même adresse.
        return;
    }

    for (std::size_t shift = m_count; shift > position; --shift) {
        m_free[shift] = m_free[shift - 1];
    }
    m_free[position] = range;
    ++m_count;
}

std::uint64_t DeviceAddressAllocator::FreeBytes() const {
    std::uint64_t total = 0;
    for (std::size_t index = 0; index < m_count; ++index) {
        total += m_free[index].Length();
    }
    return total;
}

// ============================================================================
// Domaine
// ============================================================================

namespace {

    /// Vérifie qu'une demande de mappage est posée sur des frontières de page.
    [[nodiscard]] MemoryStatus CheckAlignment(DeviceAddress device, std::uint64_t bytes) {
        if (bytes == 0) {
            return lib::Err(MemoryError::InvalidRange);
        }
        if (!device.IsAlignedTo(Page::SIZE) || (bytes & (Page::SIZE - 1)) != 0) {
            return lib::Err(MemoryError::InvalidAlignment);
        }
        return {};
    }

} /* namespace */

MemoryStatus IommuDomain::Map(DeviceAddress device, PhysicalAddress physical,
                              std::uint64_t bytes, DmaPermissions permissions) {
    if (!m_live || m_ops == nullptr) {
        return lib::Err(MemoryError::InvalidState);
    }
    if (const auto check = CheckAlignment(device, bytes); check.IsError()) {
        return check;
    }
    if (!physical.IsAlignedTo(Page::SIZE)) {
        return lib::Err(MemoryError::InvalidAlignment);
    }
    // Un mappage sans aucun droit n'ouvre rien et consomme une entrée de table :
    // c'est toujours une erreur d'appel, jamais une intention.
    if (permissions == DmaPermissions::None) {
        return lib::Err(MemoryError::InvalidArgument);
    }

    LockGuard<IrqSpinlock> guard(m_lock);

    const auto status = m_ops->Map(*this, device, physical, bytes, permissions);
    if (status.IsError()) {
        return status;
    }

    m_mapped += bytes;
    return m_ops->Invalidate(*this, DeviceRange::FromLength(device, bytes));
}

MemoryStatus IommuDomain::MapScattered(DeviceAddress device, const ScatterList& chunks,
                                       DmaPermissions permissions) {
    if (!m_live || m_ops == nullptr) {
        return lib::Err(MemoryError::InvalidState);
    }
    if (chunks.IsEmpty()) {
        return lib::Err(MemoryError::InvalidRange);
    }
    if (!chunks.IsAlignedTo(Page::SIZE)) {
        return lib::Err(MemoryError::InvalidAlignment);
    }
    if (const auto check = CheckAlignment(device, chunks.TotalBytes()); check.IsError()) {
        return check;
    }
    if (permissions == DmaPermissions::None) {
        return lib::Err(MemoryError::InvalidArgument);
    }

    LockGuard<IrqSpinlock> guard(m_lock);

    // Les morceaux se posent bout à bout : le périphérique voit une plage
    // continue là où les trames sont dispersées. C'est tout l'intérêt.
    DeviceAddress cursor = device;
    std::uint64_t posed  = 0;

    for (const PhysicalChunk& chunk : chunks) {
        const auto status =
            m_ops->Map(*this, cursor, chunk.physical, chunk.length, permissions);

        if (status.IsError()) {
            // Retirer ce qui a déjà été posé. Un mappage partiel laisserait le
            // périphérique atteindre le début d'un tampon dont l'appelant
            // croirait, lui, qu'il n'existe pas.
            if (posed != 0) {
                (void)UnmapLocked(device, posed);
            }
            return status;
        }

        cursor += chunk.length;
        posed  += chunk.length;
    }

    m_mapped += posed;
    return m_ops->Invalidate(*this, DeviceRange::FromLength(device, posed));
}

MemoryStatus IommuDomain::Unmap(DeviceAddress device, std::uint64_t bytes) {
    if (!m_live || m_ops == nullptr) {
        return lib::Err(MemoryError::InvalidState);
    }
    if (const auto check = CheckAlignment(device, bytes); check.IsError()) {
        return check;
    }

    LockGuard<IrqSpinlock> guard(m_lock);
    return UnmapLocked(device, bytes);
}

MemoryStatus IommuDomain::UnmapLocked(DeviceAddress device, std::uint64_t bytes) {
    const auto status = m_ops->Unmap(*this, device, bytes);
    if (status.IsError()) {
        return status;
    }

    m_mapped -= (bytes <= m_mapped) ? bytes : m_mapped;

    // L'invalidation suit immédiatement, et n'est pas différée : entre le
    // retrait de la traduction et son invalidation, le matériel continue de
    // servir l'ancienne depuis son cache. C'est exactement la fenêtre par
    // laquelle un périphérique écrirait dans une trame déjà redistribuée.
    return m_ops->Invalidate(*this, DeviceRange::FromLength(device, bytes));}

MemoryStatus IommuDomain::Protect(DeviceAddress device, std::uint64_t bytes,
                                  DmaPermissions permissions) {
    if (!m_live || m_ops == nullptr) {
        return lib::Err(MemoryError::InvalidState);
    }
    if (const auto check = CheckAlignment(device, bytes); check.IsError()) {
        return check;
    }

    LockGuard<IrqSpinlock> guard(m_lock);

    const auto status = m_ops->Protect(*this, device, bytes, permissions);
    if (status.IsError()) {
        return status;
    }
    return m_ops->Invalidate(*this, DeviceRange::FromLength(device, bytes));
}

MemoryStatus IommuDomain::Flush() {
    if (!m_live || m_ops == nullptr) {
        return lib::Err(MemoryError::InvalidState);
    }

    LockGuard<IrqSpinlock> guard(m_lock);
    return m_ops->InvalidateAll(*this);
}

lib::Option<PhysicalAddress> IommuDomain::Translate(DeviceAddress device) const {
    if (!m_live || m_ops == nullptr) {
        return lib::NONE;
    }

    LockGuard<IrqSpinlock> guard(m_lock);
    return m_ops->Translate(*this, device);
}

MemoryResult<DeviceAddress> IommuDomain::Reserve(std::uint64_t bytes,
                                                 std::uint64_t alignment) {
    if (!m_live) {
        return lib::Err(MemoryError::InvalidState);
    }

    LockGuard<IrqSpinlock> guard(m_lock);

    // La réservation se fait par pages entières : le matériel ne sait pas
    // traduire plus finement, et servir une adresse au milieu d'une page
    // rendrait le reste de cette page visible du périphérique.
    const std::uint64_t rounded = AlignUp(bytes, Page::SIZE);
    const std::uint64_t aligned = (alignment < Page::SIZE) ? Page::SIZE : alignment;

    return m_addresses.Allocate(rounded, aligned);
}

void IommuDomain::Release(DeviceAddress device, std::uint64_t bytes) {
    if (!m_live) {
        return;
    }

    LockGuard<IrqSpinlock> guard(m_lock);
    m_addresses.Free(device, AlignUp(bytes, Page::SIZE));
}

// ============================================================================
// Gestionnaire
// ============================================================================

namespace {

    IommuManager g_iommu;

} /* namespace */

IommuManager& Iommu() {
    return g_iommu;
}

DeviceRange IommuManager::DefaultWindow() const {
    // Les premiers quatre gigaoctets sont évités : beaucoup de plateformes y
    // projettent des fenêtres réservées — MSI, mémoire du firmware — et une
    // adresse de périphérique qui y tomberait serait interceptée avant
    // d'atteindre l'IOMMU.
    constexpr std::uint64_t WINDOW_START = 0x1'0000'0000ull;
    const unsigned bits = (m_capabilities.device_address_bits != 0)
                              ? m_capabilities.device_address_bits
                              : 48u;

    const std::uint64_t limit =
        (bits >= 64) ? ~std::uint64_t{0} : ((std::uint64_t{1} << bits) - 1);

    if (limit <= WINDOW_START) {
        return DeviceRange::FromBounds(DeviceAddress{Page::SIZE}, DeviceAddress{limit});
    }
    return DeviceRange::FromBounds(DeviceAddress{WINDOW_START}, DeviceAddress{limit});
}

MemoryStatus IommuManager::Initialise() {
    if (m_ready) {
        return lib::Err(MemoryError::InvalidState);
    }

    std::size_t count = 0;
    const IommuOps* const* candidates = arch::IommuBackends(count);

    m_ops     = &NO_IOMMU_OPS;
    m_present = false;

    // Le premier qui répond l'emporte. L'ordre est celui de l'architecture, et
    // il compte : une machine peut déclarer les tables des deux constructeurs.
    for (std::size_t index = 0; index < count && candidates != nullptr; ++index) {
        IommuCapabilities probed{};
        if (candidates[index] != nullptr && candidates[index]->Probe(probed)) {
            m_ops          = candidates[index];
            m_capabilities = probed;
            m_present      = true;
            break;
        }
    }

    if (!m_present) {
        IommuCapabilities fallback{};
        (void)NoIommu::Probe(fallback);
        m_capabilities = fallback;
    }

    m_ready        = true;
    m_live_domains = 0;

    // Le domaine de repli est créé le premier, et porte donc l'identifiant zéro.
    // Il reste vide : c'est la fermeture par défaut, et elle n'a de valeur que
    // si rien n'y est jamais mappé.
    IommuDomain& fallback = m_domains[DEFAULT_DOMAIN];
    fallback.m_ops = m_ops;
    fallback.m_id  = DEFAULT_DOMAIN;

    if (const auto status = m_ops->CreateDomain(fallback); status.IsError()) {
        m_ready = false;
        return status;
    }

    fallback.m_addresses.Initialise(DefaultWindow());
    fallback.m_live = true;
    ++m_live_domains;

    return {};
}

MemoryResult<IommuDomain*> IommuManager::CreateDomain(DeviceRange window) {
    if (!m_ready) {
        return lib::Err(MemoryError::InvalidState);
    }

    // Zéro est réservé au domaine de repli : la recherche commence à un.
    for (std::size_t index = 1; index < MAX_DOMAINS; ++index) {
        IommuDomain& domain = m_domains[index];
        if (domain.m_live) {
            continue;
        }

        domain.m_ops = m_ops;
        domain.m_id  = static_cast<DomainId>(index);

        if (const auto status = m_ops->CreateDomain(domain); status.IsError()) {
            return lib::Err(status.Error());
        }

        domain.m_addresses.Initialise(window.IsEmpty() ? DefaultWindow() : window);
        domain.m_mapped  = 0;
        domain.m_devices = 0;
        domain.m_live    = true;
        ++m_live_domains;

        return lib::Ok(&domain);
    }

    return lib::Err(MemoryError::NoSpace);
}

MemoryStatus IommuManager::DestroyDomain(IommuDomain& domain) {
    if (!m_ready || !domain.m_live) {
        return lib::Err(MemoryError::InvalidState);
    }
    if (domain.m_id == DEFAULT_DOMAIN) {
        // Le détruire laisserait les périphériques non réclamés sans domaine,
        // c'est-à-dire sans isolation.
        return lib::Err(MemoryError::InvalidState);
    }
    if (domain.m_devices != 0) {
        // Détacher à la place du pilote masquerait son oubli, et le matériel
        // continuerait de router vers des tables qu'on vient de rendre.
        return lib::Err(MemoryError::Busy);
    }

    m_ops->DestroyDomain(domain);

    domain.m_addresses.Reset();
    domain.m_live   = false;
    domain.m_mapped = 0;
    domain.m_root   = PhysicalAddress{};
    domain.m_cookie = 0;
    --m_live_domains;

    return {};
}

lib::Option<IommuDomain*> IommuManager::Find(DomainId id) {
    if (!m_ready || id >= MAX_DOMAINS || !m_domains[id].m_live) {
        return lib::NONE;
    }
    return lib::Some(&m_domains[id]);
}

MemoryStatus IommuManager::Attach(IommuDomain& domain, const IommuDevice& device) {
    if (!m_ready || !domain.m_live) {
        return lib::Err(MemoryError::InvalidState);
    }
    if (domain.m_devices >= MAX_DEVICES_PER_DOMAIN) {
        return lib::Err(MemoryError::NoSpace);
    }

    // Un périphérique déjà rattaché ici : rien à faire, et surtout pas une
    // seconde entrée qui ferait diverger le compte du matériel.
    for (std::size_t index = 0; index < domain.m_devices; ++index) {
        if (domain.m_attached[index] == device) {
            return {};
        }
    }

    // Rattaché ailleurs : le silence ferait croire à une isolation qui n'aurait
    // pas lieu, le matériel ne gardant qu'une seule association par source.
    for (std::size_t index = 0; index < MAX_DOMAINS; ++index) {
        if (!m_domains[index].m_live || &m_domains[index] == &domain) {
            continue;
        }
        for (std::size_t slot = 0; slot < m_domains[index].m_devices; ++slot) {
            if (m_domains[index].m_attached[slot] == device) {
                return lib::Err(MemoryError::Busy);
            }
        }
    }

    if (const auto status = m_ops->Attach(domain, device); status.IsError()) {
        return status;
    }

    domain.m_attached[domain.m_devices] = device;
    ++domain.m_devices;
    return {};
}

MemoryStatus IommuManager::Detach(IommuDomain& domain, const IommuDevice& device) {
    if (!m_ready || !domain.m_live) {
        return lib::Err(MemoryError::InvalidState);
    }

    for (std::size_t index = 0; index < domain.m_devices; ++index) {
        if (!(domain.m_attached[index] == device)) {
            continue;
        }

        if (const auto status = m_ops->Detach(domain, device); status.IsError()) {
            return status;
        }

        for (std::size_t shift = index + 1; shift < domain.m_devices; ++shift) {
            domain.m_attached[shift - 1] = domain.m_attached[shift];
        }
        --domain.m_devices;
        return {};
    }

    return lib::Err(MemoryError::InvalidDevice);
}

void IommuManager::ReportFault(const DmaFault& fault) {
    ++m_faults;
    m_last_fault = fault;
}

MemoryStatus InitialiseIommu() {
    return g_iommu.Initialise();
}

} /* namespace aura::kernel::memory */
