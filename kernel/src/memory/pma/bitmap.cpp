#include "memory/pma/bitmap.hpp"

#include <bit>

#include "kernel/memory.hpp"
#include "memory/sync/lock_guard.hpp"

namespace aura::kernel::memory {

namespace {

    /// Nombre de mots necessaires pour `bits` bits.
    constexpr std::uint64_t WordsFor(std::uint64_t bits) {
        return (bits + 63) / 64;
    }

} /* namespace */

MemoryStatus BitmapAllocator::Initialise(PhysicalRange range, BootstrapAllocator& source) {
    if (m_words != nullptr) {
        return lib::Err(MemoryError::InvalidState);
    }
    if (range.IsEmpty()) {
        return lib::Err(MemoryError::InvalidRange);
    }
    if (!range.IsAlignedTo(Page::SIZE)) {
        return lib::Err(MemoryError::InvalidAlignment);
    }

    const std::uint64_t count = range.PageCount();
    const std::uint64_t words = WordsFor(count);

    const auto storage = source.Allocate(words * sizeof(std::uint64_t),
                                         alignof(std::uint64_t));
    if (storage.IsError()) {
        return lib::Err(storage.Error());
    }

    m_words = reinterpret_cast<std::uint64_t*>(
        static_cast<std::uintptr_t>(storage.Value().Value()));
    m_word_count  = words;
    m_first_frame = range.Start().Value() >> Page::SHIFT;
    m_count       = count;
    m_free        = 0;
    m_hint        = 0;

    // Tout occupe : rien n'est distribuable avant un Release() explicite.
    memset(m_words, 0xFF, words * sizeof(std::uint64_t));
    return {};
}

bool BitmapAllocator::TestBit(std::uint64_t index) const {
    return (m_words[index / BITS_PER_WORD] &
            (std::uint64_t{1} << (index % BITS_PER_WORD))) != 0;
}

void BitmapAllocator::SetBit(std::uint64_t index) {
    m_words[index / BITS_PER_WORD] |= std::uint64_t{1} << (index % BITS_PER_WORD);
}

void BitmapAllocator::ClearBit(std::uint64_t index) {
    m_words[index / BITS_PER_WORD] &=
        ~(std::uint64_t{1} << (index % BITS_PER_WORD));
}

PhysicalRange BitmapAllocator::Covered() const {
    return PhysicalRange::FromLength(PhysicalPage{m_first_frame}.Address(),
                                     m_count << Page::SHIFT);
}

bool BitmapAllocator::Covers(PhysicalPage page) const {
    return page.Index() >= m_first_frame && page.Index() < m_first_frame + m_count;
}

bool BitmapAllocator::IsFree(PhysicalPage page) const {
    const LockGuard guard(m_lock);
    if (!Covers(page)) {
        return false;
    }
    return !TestBit(IndexOf(page));
}

MemoryStatus BitmapAllocator::Release(PhysicalRange range) {
    const LockGuard guard(m_lock);

    if (!IsReady()) {
        return lib::Err(MemoryError::InvalidState);
    }

    const PhysicalRange usable = range.AlignedInward(Page::SIZE)
                                      .Intersection(Covered());
    if (usable.IsEmpty()) {
        return lib::Err(MemoryError::InvalidRange);
    }

    const std::uint64_t first = (usable.Start().Value() >> Page::SHIFT) - m_first_frame;
    const std::uint64_t count = usable.PageCount();

    for (std::uint64_t offset = 0; offset < count; ++offset) {
        // Le compteur ne bouge que sur transition : rendre deux fois la meme
        // plage ne doit pas inventer de la memoire libre.
        if (TestBit(first + offset)) {
            ClearBit(first + offset);
            ++m_free;
        }
    }

    if (first < m_hint) {
        m_hint = first;
    }
    return {};
}

MemoryStatus BitmapAllocator::Reserve(PhysicalRange range) {
    const LockGuard guard(m_lock);

    if (!IsReady()) {
        return lib::Err(MemoryError::InvalidState);
    }

    // Vers l'exterieur : une region reservee qui ne couvre qu'une partie d'une
    // trame condamne la trame entiere.
    const PhysicalRange blocked = range.AlignedOutward(Page::SIZE)
                                       .Intersection(Covered());
    if (blocked.IsEmpty()) {
        return {};
    }

    const std::uint64_t first = (blocked.Start().Value() >> Page::SHIFT) - m_first_frame;
    const std::uint64_t count = blocked.PageCount();

    for (std::uint64_t offset = 0; offset < count; ++offset) {
        if (!TestBit(first + offset)) {
            SetBit(first + offset);
            --m_free;
        }
    }
    return {};
}

std::uint64_t BitmapAllocator::FindRun(std::uint64_t count, std::uint64_t alignment) const {
    if (count == 0 || count > m_count) {
        return NO_INDEX;
    }

    // Deux fenetres de recherche : d'abord depuis l'indice memorise, puis depuis
    // le debut. Sans la seconde, la memoire liberee avant l'indice resterait
    // invisible tant que la premiere fenetre n'est pas epuisee.
    const std::uint64_t windows[2][2] = {
        {m_hint, m_count},
        {0, (m_hint + count < m_count) ? m_hint + count : m_count},
    };

    for (const auto& window : windows) {
        std::uint64_t       index = window[0];
        const std::uint64_t end   = window[1];

        for (;;) {
            // Aligner le candidat avant de l'examiner : un bloc d'ordre n doit
            // etre aligne sur sa propre taille.
            index = (index + alignment - 1) & ~(alignment - 1);
            if (index + count > end) {
                break;
            }

            // Un mot entierement occupe se saute d'un bloc plutot que bit a bit.
            if ((index % BITS_PER_WORD) == 0 &&
                m_words[index / BITS_PER_WORD] == ~std::uint64_t{0}) {
                index += BITS_PER_WORD;
                continue;
            }

            std::uint64_t offset = 0;
            while (offset < count && !TestBit(index + offset)) {
                ++offset;
            }
            if (offset == count) {
                return index;
            }

            // Reprendre juste apres le bit occupe rencontre : tout point de
            // depart intermediaire buterait sur ce meme bit.
            index += offset + 1;
        }
    }

    return NO_INDEX;
}

MemoryResult<PhysicalPage> BitmapAllocator::AllocatePages(std::uint64_t count) {
    const LockGuard guard(m_lock);

    if (!IsReady()) {
        return lib::Err(MemoryError::InvalidState);
    }
    if (count == 0) {
        return lib::Err(MemoryError::InvalidRange);
    }
    if (count > m_free) {
        return lib::Err(MemoryError::OutOfMemory);
    }

    const std::uint64_t index = FindRun(count, 1);
    if (index == NO_INDEX) {
        // Assez de trames libres, mais pas consecutives : c'est de la
        // fragmentation, pas un manque de memoire.
        return lib::Err(MemoryError::NoSpace);
    }

    for (std::uint64_t offset = 0; offset < count; ++offset) {
        SetBit(index + offset);
    }
    m_free -= count;
    m_hint = index + count;

    return lib::Ok(PhysicalPage{m_first_frame + index});
}

MemoryResult<PhysicalPage> BitmapAllocator::AllocatePage() {
    return AllocatePages(1);
}

MemoryResult<PhysicalPage> BitmapAllocator::AllocateOrder(Order order) {
    const std::uint64_t count = PagesInOrder(order);

    const LockGuard guard(m_lock);
    if (!IsReady()) {
        return lib::Err(MemoryError::InvalidState);
    }
    if (count > m_free) {
        return lib::Err(MemoryError::OutOfMemory);
    }

    // Un bloc d'ordre n doit etre aligne sur sa propre taille : c'est ce que
    // reclament les tables de traduction et les tampons DMA.
    const std::uint64_t index = FindRun(count, count);
    if (index == NO_INDEX) {
        return lib::Err(MemoryError::NoSpace);
    }

    for (std::uint64_t offset = 0; offset < count; ++offset) {
        SetBit(index + offset);
    }
    m_free -= count;
    m_hint = index + count;

    return lib::Ok(PhysicalPage{m_first_frame + index});
}

void BitmapAllocator::FreePages(PhysicalPage page, std::uint64_t count) {
    const LockGuard guard(m_lock);

    KERNEL_REQUIRE(IsReady(), "BitmapAllocator : liberation avant initialisation");
    KERNEL_REQUIRE(Covers(page), "BitmapAllocator : trame hors de la plage geree");

    const std::uint64_t index = IndexOf(page);
    KERNEL_REQUIRE(index + count <= m_count,
                   "BitmapAllocator : liberation debordant la plage geree");

    for (std::uint64_t offset = 0; offset < count; ++offset) {
        // Une double liberation corromprait le compteur et, pire, rendrait la
        // meme trame a deux appelants. Elle doit s'arreter net.
        KERNEL_REQUIRE(TestBit(index + offset),
                       "BitmapAllocator : double liberation");
        ClearBit(index + offset);
    }

    m_free += count;
    if (index < m_hint) {
        m_hint = index;
    }
}

void BitmapAllocator::FreePage(PhysicalPage page) {
    FreePages(page, 1);
}

void BitmapAllocator::FreeOrder(PhysicalPage page, Order order) {
    FreePages(page, PagesInOrder(order));
}

} /* namespace aura::kernel::memory */
