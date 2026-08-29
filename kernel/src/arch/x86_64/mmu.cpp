#include "hal/mmu.hpp"

#include "arch/x86_64/arch_registers.hpp"
#include "kernel/memory.hpp"

namespace HAL::MMU {

namespace {

    // ====================================================
    // FORMAT D'UNE ENTRÉE DE TABLE (identique aux 4 niveaux)
    // ====================================================

    constexpr std::uint64_t PTE_PRESENT       = 1ull << 0;
    constexpr std::uint64_t PTE_WRITABLE      = 1ull << 1;
    constexpr std::uint64_t PTE_USER          = 1ull << 2;
    constexpr std::uint64_t PTE_WRITE_THROUGH = 1ull << 3;
    constexpr std::uint64_t PTE_CACHE_DISABLE = 1ull << 4;
    constexpr std::uint64_t PTE_HUGE          = 1ull << 7; // 2 Mio (PD) ou 1 Gio (PDPT)
    constexpr std::uint64_t PTE_GLOBAL        = 1ull << 8;
    constexpr std::uint64_t PTE_NO_EXECUTE    = 1ull << 63;

    /// Masque des bits 12..51 : l'adresse physique portée par l'entrée.
    constexpr std::uint64_t PTE_ADDRESS_MASK = 0x000F'FFFF'FFFF'F000ull;

    constexpr std::size_t ENTRIES_PER_TABLE = 512;

    // ====================================================
    // ALLOCATEUR DE SECOURS
    // ====================================================

    /// Réserve de tables de pages utilisée tant que le gestionnaire de mémoire
    /// physique du noyau n'existe pas. 32 tables couvrent largement les premiers
    /// mappages (MMIO, framebuffer) faits pendant le démarrage.
    constexpr std::size_t BOOTSTRAP_FRAME_COUNT = 32;

    alignas(PAGE_SIZE) std::uint8_t g_bootstrap_pool[BOOTSTRAP_FRAME_COUNT * PAGE_SIZE];
    std::size_t    g_bootstrap_used = 0;
    FrameAllocator g_allocator      = nullptr;
    std::size_t    g_frames_used    = 0;

    PhysAddr BootstrapAllocate() {
        if (g_bootstrap_used >= BOOTSTRAP_FRAME_COUNT) {
            return 0;
        }
        return reinterpret_cast<PhysAddr>(&g_bootstrap_pool[g_bootstrap_used++ * PAGE_SIZE]);
    }

    PhysAddr AllocateFrame() {
        const PhysAddr frame = (g_allocator != nullptr) ? g_allocator() : BootstrapAllocate();
        if (frame == 0) {
            return 0;
        }

        ++g_frames_used;
        memset(reinterpret_cast<void*>(frame), 0, PAGE_SIZE);
        return frame;
    }

    // ====================================================
    // PARCOURS DES TABLES
    // ====================================================

    // Le premier Gio est en identity mapping depuis boot.asm : une adresse
    // physique de table y est donc directement déréférençable. Toute évolution
    // vers un noyau en adressage haut devra remplacer cette conversion.
    std::uint64_t* TableAt(PhysAddr physical) {
        return reinterpret_cast<std::uint64_t*>(static_cast<VirtAddr>(physical));
    }

    constexpr std::size_t IndexOf(VirtAddr address, unsigned level) {
        // level 4 = PML4, 3 = PDPT, 2 = PD, 1 = PT
        return (address >> (PAGE_SHIFT + 9 * (level - 1))) & 0x1FF;
    }

    /// Traduit les attributs portables en bits d'entrée x86_64.
    std::uint64_t ToArchFlags(PageFlags flags) {
        std::uint64_t value = PTE_PRESENT;

        if ((flags & FLAG_WRITE) != 0)    { value |= PTE_WRITABLE; }
        if ((flags & FLAG_USER) != 0)     { value |= PTE_USER; }
        if ((flags & FLAG_GLOBAL) != 0)   { value |= PTE_GLOBAL; }
        if ((flags & FLAG_NO_CACHE) != 0) { value |= PTE_CACHE_DISABLE; }
        if ((flags & FLAG_DEVICE) != 0)   { value |= PTE_CACHE_DISABLE | PTE_WRITE_THROUGH; }
        // Le bit NX est actif *bas* : il faut le poser quand l'exécution n'est
        // pas demandée. EFER.NXE a été armé par boot.asm.
        if ((flags & FLAG_EXECUTE) == 0)  { value |= PTE_NO_EXECUTE; }

        return value;
    }

    /**
     * @brief Descend jusqu'à l'entrée de PT couvrant `address`.
     * @param create Alloue les tables intermédiaires manquantes si `true`.
     * @returns Un pointeur sur l'entrée de niveau 1, ou nullptr.
     */
    std::uint64_t* WalkTo(VirtAddr address, bool create) {
        std::uint64_t* table = TableAt(x86_64::ReadCr3() & PTE_ADDRESS_MASK);

        for (unsigned level = 4; level > 1; --level) {
            std::uint64_t& entry = table[IndexOf(address, level)];

            if ((entry & PTE_PRESENT) == 0) {
                if (!create) {
                    return nullptr;
                }

                const PhysAddr frame = AllocateFrame();
                if (frame == 0) {
                    return nullptr;
                }

                // Les restrictions se posent au niveau de la feuille : les tables
                // intermédiaires restent permissives (écriture + user autorisés).
                entry = frame | PTE_PRESENT | PTE_WRITABLE | PTE_USER;
            } else if ((entry & PTE_HUGE) != 0) {
                // Une grande page recouvre déjà cette plage : la fragmenter
                // demanderait de recopier ses attributs sur 512 entrées, ce que
                // cette implémentation ne fait pas.
                return nullptr;
            }

            table = TableAt(entry & PTE_ADDRESS_MASK);
        }

        return &table[IndexOf(address, 1)];
    }

} /* namespace */

bool Init(void) {
    g_frames_used = 0;

    // Les tables construites par boot.asm sont déjà actives : il suffit de les
    // reprendre telles quelles. Un rechargement de CR3 vide le TLB au passage.
    x86_64::WriteCr3(x86_64::ReadCr3());

    // CR4.PGE autorise les pages globales, qui survivent aux rechargements de
    // CR3 : c'est ce qui rend un futur changement d'espace utilisateur peu coûteux.
    x86_64::WriteCr4(x86_64::ReadCr4() | x86_64::CR4_PGE);

    return true;
}

void SetFrameAllocator(FrameAllocator allocator) {
    g_allocator = allocator;
}

bool Map(VirtAddr virtual_address, PhysAddr physical_address, std::size_t length,
         PageFlags flags) {
    if ((virtual_address % PAGE_SIZE) != 0 || (physical_address % PAGE_SIZE) != 0) {
        return false;
    }

    const std::size_t   pages      = (length + PAGE_SIZE - 1) / PAGE_SIZE;
    const std::uint64_t arch_flags = ToArchFlags(flags);

    for (std::size_t page = 0; page < pages; ++page) {
        const VirtAddr target = virtual_address + page * PAGE_SIZE;

        std::uint64_t* entry = WalkTo(target, true);
        if (entry == nullptr) {
            return false;
        }

        *entry = ((physical_address + page * PAGE_SIZE) & PTE_ADDRESS_MASK) | arch_flags;
        FlushPage(target);
    }

    return true;
}

bool Unmap(VirtAddr virtual_address, std::size_t length) {
    if ((virtual_address % PAGE_SIZE) != 0) {
        return false;
    }

    const std::size_t pages = (length + PAGE_SIZE - 1) / PAGE_SIZE;

    for (std::size_t page = 0; page < pages; ++page) {
        const VirtAddr target = virtual_address + page * PAGE_SIZE;

        std::uint64_t* entry = WalkTo(target, false);
        if (entry == nullptr) {
            continue; // Déjà absente : rien à défaire.
        }

        *entry = 0;
        FlushPage(target);
    }

    return true;
}

bool SetFlags(VirtAddr virtual_address, std::size_t length, PageFlags flags) {
    if ((virtual_address % PAGE_SIZE) != 0) {
        return false;
    }

    const std::size_t   pages      = (length + PAGE_SIZE - 1) / PAGE_SIZE;
    const std::uint64_t arch_flags = ToArchFlags(flags);

    for (std::size_t page = 0; page < pages; ++page) {
        const VirtAddr target = virtual_address + page * PAGE_SIZE;

        std::uint64_t* entry = WalkTo(target, false);
        if (entry == nullptr || (*entry & PTE_PRESENT) == 0) {
            return false;
        }

        *entry = (*entry & PTE_ADDRESS_MASK) | arch_flags;
        FlushPage(target);
    }

    return true;
}

PhysAddr Translate(VirtAddr virtual_address) {
    std::uint64_t* table = TableAt(x86_64::ReadCr3() & PTE_ADDRESS_MASK);

    for (unsigned level = 4; level > 1; --level) {
        const std::uint64_t entry = table[IndexOf(virtual_address, level)];

        if ((entry & PTE_PRESENT) == 0) {
            return 0;
        }

        // Une grande page termine le parcours : l'offset restant est plus large
        // que les 12 bits habituels.
        if ((entry & PTE_HUGE) != 0) {
            const unsigned      offset_bits = PAGE_SHIFT + 9 * (level - 1);
            const std::uint64_t page_mask   = (1ull << offset_bits) - 1;
            return (entry & PTE_ADDRESS_MASK & ~page_mask) | (virtual_address & page_mask);
        }

        table = TableAt(entry & PTE_ADDRESS_MASK);
    }

    const std::uint64_t entry = table[IndexOf(virtual_address, 1)];
    if ((entry & PTE_PRESENT) == 0) {
        return 0;
    }

    return (entry & PTE_ADDRESS_MASK) | (virtual_address & (PAGE_SIZE - 1));
}

void FlushPage(VirtAddr virtual_address) {
    asm volatile("invlpg (%0)" : : "r"(virtual_address) : "memory");
}

void FlushAll(void) {
    x86_64::WriteCr3(x86_64::ReadCr3());
}

PhysAddr RootTable(void) {
    return x86_64::ReadCr3() & PTE_ADDRESS_MASK;
}

std::size_t TableFramesUsed(void) {
    return g_frames_used;
}

} /* namespace HAL::MMU */
