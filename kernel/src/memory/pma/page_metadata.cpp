#include "memory/pma/page_metadata.hpp"

#include <new>

namespace aura::kernel::memory {

MemoryStatus PageMetadataTable::Initialise(PhysicalRange covered,
                                           BootstrapAllocator& source) {
    if (m_entries != nullptr) {
        return lib::Err(MemoryError::InvalidState);
    }
    if (covered.IsEmpty()) {
        return lib::Err(MemoryError::InvalidRange);
    }
    if (!covered.IsAlignedTo(Page::SIZE)) {
        return lib::Err(MemoryError::InvalidAlignment);
    }

    const std::uint64_t first = covered.Start().Value() >> Page::SHIFT;
    const std::uint64_t count = covered.Length() >> Page::SHIFT;

    const auto storage = source.Allocate(count * sizeof(PageMetadata), alignof(PageMetadata));
    if (storage.IsError()) {
        return lib::Err(storage.Error());
    }

    auto* entries = reinterpret_cast<PageMetadata*>(
        static_cast<std::uintptr_t>(storage.Value().Value()));

    // Construction explicite : la mémoire rendue par l'allocateur d'amorçage est
    // nulle, mais NO_FRAME ne l'est pas — un chaînage laisse a zero désignerait
    // la trame zero au lieu de « aucune ».
    for (std::uint64_t index = 0; index < count; ++index) {
        PageMetadata* entry = new (static_cast<void*>(&entries[index])) PageMetadata{};
        // Réservée par défaut : une trame ne devient distribuable que lorsque
        // l'allocateur la reçoit explicitement. L'oubli inverse — tout libre par
        // défaut — distribuerait l'image du noyau.
        entry->flags = static_cast<std::uint16_t>(PageFlag::Reserved);
    }

    m_entries     = entries;
    m_first_frame = first;
    m_count       = count;
    return {};
}

PhysicalRange PageMetadataTable::Covered() const {
    return PhysicalRange::FromLength(PhysicalPage{m_first_frame}.Address(),
                                     m_count << Page::SHIFT);
}

PhysicalRange UsableFrameSpan(const HAL::BootInfo& info) {
    bool            found  = false;
    PhysicalAddress lowest{};
    PhysicalAddress highest{};

    for (std::size_t index = 0; index < info.region_count; ++index) {
        const HAL::MemoryRegion& region = info.regions[index];
        if (region.type != HAL::MemoryType::Usable || region.length == 0) {
            continue;
        }

        const PhysicalAddress start{region.base};
        const PhysicalAddress end{region.base + region.length};

        if (!found || start < lowest) {
            lowest = start;
        }
        if (!found || end > highest) {
            highest = end;
        }
        found = true;
    }

    if (!found) {
        return PhysicalRange{};
    }

    // Vers l'exterieur : une region utilisable qui ne commence pas sur une
    // frontiere de page doit tout de meme etre entierement decrite.
    return PhysicalRange::FromBounds(lowest, highest).AlignedOutward(Page::SIZE);
}

} /* namespace aura::kernel::memory */
