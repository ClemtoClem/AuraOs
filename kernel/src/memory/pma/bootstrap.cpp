#include "memory/pma/bootstrap.hpp"

#include "kernel/memory.hpp"
#include "lib/contract.hpp"

namespace kernel::memory {

namespace {

    /// Une region de la carte memoire est-elle distribuable ?
    ///
    /// Seul `Usable` l'est. Les zones ACPI recuperables le deviendront un jour,
    /// mais pas avant que leurs tables n'aient ete lues : les traiter comme
    /// libres pendant l'amorcage detruirait les informations qu'on n'a pas
    /// encore consultees.
    bool IsAllocatable(HAL::MemoryType type) {
        return type == HAL::MemoryType::Usable;
    }

    /// Conversion d'une region de la HAL vers une plage typee.
    PhysicalRange ToRange(const HAL::MemoryRegion& region) {
        return PhysicalRange::FromLength(PhysicalAddress{region.base}, region.length);
    }

    /**
     * @brief Plus grand fragment de `candidate` qu'aucune region reservee ne
     *        recouvre.
     *
     * L'algorithme balaye le candidat de gauche a droite : a chaque tour il
     * cherche la region reservee qui commence le plus tot apres le curseur, en
     * retient l'ecart precedent comme fragment possible, puis saute derriere
     * elle. Trier au prealable serait plus rapide, mais demanderait un tableau
     * de travail — et la carte memoire ne compte jamais plus de quelques
     * dizaines d'entrees.
     */
    PhysicalRange LargestGapIn(PhysicalRange candidate, const HAL::BootInfo& info) {
        PhysicalRange   best{};
        PhysicalAddress cursor = candidate.Start();

        while (cursor < candidate.End()) {
            // Region reservee la plus proche a droite du curseur.
            bool            blocked = false;
            PhysicalAddress obstacle_start = candidate.End();
            PhysicalAddress obstacle_end   = candidate.End();

            for (std::size_t index = 0; index < info.region_count; ++index) {
                const HAL::MemoryRegion& region = info.regions[index];
                if (IsAllocatable(region.type)) {
                    continue;
                }

                const PhysicalRange reserved = ToRange(region);
                if (reserved.IsEmpty() || reserved.End() <= cursor) {
                    continue;
                }

                if (reserved.Start() < obstacle_start) {
                    obstacle_start = (reserved.Start() > cursor) ? reserved.Start() : cursor;
                    obstacle_end   = reserved.End();
                    blocked        = true;
                }
            }

            // L'espace entre le curseur et l'obstacle est un fragment libre.
            const PhysicalAddress gap_end =
                (obstacle_start < candidate.End()) ? obstacle_start : candidate.End();

            if (cursor < gap_end) {
                const PhysicalRange gap = PhysicalRange::FromBounds(cursor, gap_end);
                if (gap.Length() > best.Length()) {
                    best = gap;
                }
            }

            if (!blocked) {
                break;
            }

            // Sauter derriere l'obstacle. La progression est garantie :
            // obstacle_end depasse strictement le curseur, sinon la region aurait
            // ete ecartee plus haut.
            cursor = (obstacle_end > cursor) ? obstacle_end : candidate.End();
        }

        return best;
    }

    /// Instance globale, nulle en .bss faute de constructeur a executer.
    BootstrapAllocator g_bootstrap;

} /* namespace */

PhysicalRange LargestFreeRange(const HAL::BootInfo& info) {
    PhysicalRange best{};

    for (std::size_t index = 0; index < info.region_count; ++index) {
        const HAL::MemoryRegion& region = info.regions[index];
        if (!IsAllocatable(region.type)) {
            continue;
        }

        const PhysicalRange gap = LargestGapIn(ToRange(region), info);

        // Alignement vers l'interieur : on ne distribue que des pages entieres,
        // et une page partiellement libre n'est pas libre.
        const PhysicalRange usable = gap.AlignedInward(Page::SIZE);
        if (usable.Length() > best.Length()) {
            best = usable;
        }
    }

    return best;
}

MemoryStatus BootstrapAllocator::Initialise(PhysicalRange arena) {
    if (m_active) {
        return lib::Err(MemoryError::InvalidState);
    }
    if (arena.IsEmpty()) {
        return lib::Err(MemoryError::InvalidRange);
    }
    if (!arena.IsAlignedTo(Page::SIZE)) {
        return lib::Err(MemoryError::InvalidAlignment);
    }

    m_arena  = arena;
    m_cursor = arena.Start();
    m_active = true;
    return {};
}

MemoryStatus BootstrapAllocator::InitialiseFrom(const HAL::BootInfo& info) {
    const PhysicalRange arena = LargestFreeRange(info);
    if (arena.IsEmpty()) {
        // Aucune plage libre : la carte memoire est inexploitable, et rien de ce
        // qui suit dans la sequence de demarrage ne pourra aboutir.
        return lib::Err(MemoryError::OutOfMemory);
    }
    return Initialise(arena);
}

MemoryResult<PhysicalAddress> BootstrapAllocator::Allocate(std::uint64_t bytes,
                                                           std::uint64_t alignment) {
    if (!m_active) {
        return lib::Err(MemoryError::InvalidState);
    }
    if (bytes == 0) {
        return lib::Err(MemoryError::InvalidRange);
    }
    if (alignment == 0 || (alignment & (alignment - 1)) != 0) {
        return lib::Err(MemoryError::InvalidAlignment);
    }

    const PhysicalAddress start = m_cursor.AlignUp(alignment);

    // Le test porte sur l'espace restant et non sur `start + bytes`, dont le
    // calcul pourrait deborder au sommet de l'espace d'adressage.
    if (start >= m_arena.End() || bytes > (m_arena.End() - start)) {
        return lib::Err(MemoryError::OutOfMemory);
    }

    m_cursor = start + bytes;

    // Remise a zero systematique : les tables de traduction et les bitmaps
    // exigent des octets nuls, et un appelant qui l'oublierait heriterait de ce
    // que le firmware a laisse.
    memset(reinterpret_cast<void*>(static_cast<std::uintptr_t>(start.Value())), 0, bytes);

    return lib::Ok(start);
}

MemoryResult<PhysicalPage> BootstrapAllocator::AllocatePages(std::uint64_t count) {
    if (count == 0) {
        return lib::Err(MemoryError::InvalidRange);
    }

    const auto address = Allocate(count * Page::SIZE, Page::SIZE);
    if (address.IsError()) {
        return lib::Err(address.Error());
    }

    return lib::Ok(PhysicalPage::Containing(address.Value()));
}

PhysicalRange BootstrapAllocator::Remaining() const {
    if (!m_active) {
        return PhysicalRange{};
    }
    return PhysicalRange::FromBounds(m_cursor, m_arena.End()).AlignedInward(Page::SIZE);
}

std::uint64_t BootstrapAllocator::Used() const {
    return m_active ? (m_cursor - m_arena.Start()) : 0;
}

std::uint64_t BootstrapAllocator::Available() const {
    return m_active ? (m_arena.End() - m_cursor) : 0;
}

PhysicalRange BootstrapAllocator::Retire() {
    const PhysicalRange leftover = Remaining();
    m_active = false;
    return leftover;
}

BootstrapAllocator& Bootstrap() {
    return g_bootstrap;
}

} /* namespace kernel::memory */
