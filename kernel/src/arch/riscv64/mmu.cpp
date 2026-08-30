#include "hal/mmu.hpp"

#include "arch/riscv64/arch_registers.hpp"
#include "hal/boot_info.hpp"
#include "kernel/memory.hpp"

namespace HAL::MMU {

namespace {

    using namespace riscv64;

    constexpr std::size_t ENTRIES_PER_TABLE = 512;

    /// Sv39 : 39 bits d'adresse virtuelle décrits par trois niveaux de tables.
    constexpr unsigned LEVEL_COUNT = 3;

    /// Une entrée de niveau 1 couvre 2 Mio, une entrée de niveau 0 couvre 1 Gio.
    constexpr std::size_t MEGAPAGE_SIZE = 2ull * 1024 * 1024;
    constexpr std::size_t GIGAPAGE_SIZE = 1024ull * 1024 * 1024;

    // ====================================================
    // TABLES DE TRADUCTION
    // ====================================================

    alignas(PAGE_SIZE) std::uint64_t g_root_table[ENTRIES_PER_TABLE];

    /// Réserve de tables intermédiaires, en attendant un gestionnaire de mémoire
    /// physique. Voir la même construction dans les implémentations x86_64 et
    /// AArch64.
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

    // Les tables sont en identity mapping : leur adresse physique est aussi leur
    // adresse virtuelle. Un futur noyau en adressage haut devra convertir ici.
    std::uint64_t* TableAt(PhysAddr physical) {
        return reinterpret_cast<std::uint64_t*>(static_cast<VirtAddr>(physical));
    }

    constexpr std::size_t IndexOf(VirtAddr address, unsigned level) {
        // level 0 = racine (bits 30..38), level 2 = feuille (bits 12..20)
        return (address >> (PAGE_SHIFT + 9 * (LEVEL_COUNT - 1 - level))) & 0x1FF;
    }

    /// Traduit les attributs portables en bits d'entrée Sv39.
    std::uint64_t ToArchFlags(PageFlags flags) {
        // A et D sont posés d'emblée : certaines implémentations lèvent une faute
        // au lieu de les mettre à jour elles-mêmes, et ce noyau ne saurait pas
        // encore la traiter.
        std::uint64_t value = PTE_VALID | PTE_ACCESSED | PTE_DIRTY;

        // Une entrée sans aucune permission désignerait une table : toute feuille
        // doit donc être au minimum lisible.
        value |= PTE_READ;

        if ((flags & FLAG_WRITE) != 0)   { value |= PTE_WRITE; }
        if ((flags & FLAG_EXECUTE) != 0) { value |= PTE_EXECUTE; }
        if ((flags & FLAG_USER) != 0)    { value |= PTE_USER; }
        if ((flags & FLAG_GLOBAL) != 0)  { value |= PTE_GLOBAL; }

        // Sv39 ne code aucun attribut de cache dans ses entrées : la nature de la
        // mémoire est fixée par le plan d'adressage physique de la plateforme.
        // FLAG_NO_CACHE et FLAG_DEVICE n'ont donc pas d'équivalent ici.

        return value;
    }

    /**
     * @brief Descend jusqu'au descripteur de niveau `target_level`.
     * @param create Alloue les tables intermédiaires manquantes si `true`.
     */
    std::uint64_t* WalkToLevel(VirtAddr address, unsigned target_level, bool create) {
        std::uint64_t* table = g_root_table;

        for (unsigned level = 0; level < target_level; ++level) {
            std::uint64_t& entry = table[IndexOf(address, level)];

            if ((entry & PTE_VALID) == 0) {
                if (!create) {
                    return nullptr;
                }

                const PhysAddr frame = AllocateFrame();
                if (frame == 0) {
                    return nullptr;
                }

                // R, W et X nuls : c'est ce qui distingue un pointeur de table
                // d'une feuille dans le format Sv39.
                entry = PhysicalToPte(frame) | PTE_VALID;
            } else if (IsLeaf(entry)) {
                // Une méga- ou gigapage recouvre déjà cette plage ; la découper
                // n'est pas géré par cette implémentation.
                return nullptr;
            }

            table = TableAt(PteToPhysical(entry));
        }

        return &table[IndexOf(address, target_level)];
    }

} /* namespace */

bool Init(void) {
    g_frames_used = 0;
    memset(g_root_table, 0, sizeof(g_root_table));

    // --- Identity mapping ---
    // Le noyau s'exécute déjà à son adresse physique : le mappage doit être
    // l'identité, sinon l'écriture de satp ferait disparaître le code en cours
    // d'exécution.
    const BootInfo& info = GetBootInfo();

    // Les périphériques de la machine `virt` (PLIC, UART, virtio) vivent tous
    // sous 0x8000_0000, en dessous de la RAM.
    if (!Map(0, 0, 0x8000'0000, FLAG_READ | FLAG_WRITE | FLAG_DEVICE)) {
        return false;
    }

    const std::uint64_t ram_end = (info.highest_address > 0x8000'0000)
                                      ? info.highest_address
                                      : 0x8800'0000; // 128 Mio par défaut
    if (!Map(0x8000'0000, 0x8000'0000, ram_end - 0x8000'0000,
             FLAG_READ | FLAG_WRITE | FLAG_EXECUTE)) {
        return false;
    }

    // --- Activation ---
    // satp réunit en un seul registre le mode de traduction et la racine, là où
    // le x86 sépare CR0.PG et CR3. L'écriture prend effet immédiatement, d'où le
    // sfence.vma qui suit pour purger toute traduction mise en cache.
    const auto root = reinterpret_cast<std::uint64_t>(g_root_table);
    RISCV_WRITE_CSR("satp", MakeSatp(SATP_MODE_SV39, root));
    FlushTlbAll();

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

    const std::uint64_t arch_flags = ToArchFlags(flags);
    std::size_t         remaining  = AlignUp(length, PAGE_SIZE);
    VirtAddr            current_va = virtual_address;
    PhysAddr            current_pa = physical_address;

    while (remaining > 0) {
        // Une gigapage remplace 512 mégapages et la table qui les contient, une
        // mégapage 512 pages : sans elles, l'identity mapping des premiers
        // gigaoctets épuiserait à lui seul l'allocateur de tables.
        unsigned    level = LEVEL_COUNT - 1;
        std::size_t step  = PAGE_SIZE;

        if ((current_va % GIGAPAGE_SIZE) == 0 && (current_pa % GIGAPAGE_SIZE) == 0 &&
            remaining >= GIGAPAGE_SIZE) {
            level = 0;
            step  = GIGAPAGE_SIZE;
        } else if ((current_va % MEGAPAGE_SIZE) == 0 && (current_pa % MEGAPAGE_SIZE) == 0 &&
                   remaining >= MEGAPAGE_SIZE) {
            level = 1;
            step  = MEGAPAGE_SIZE;
        }

        std::uint64_t* entry = WalkToLevel(current_va, level, true);
        if (entry == nullptr) {
            return false;
        }

        *entry = PhysicalToPte(current_pa) | arch_flags;

        current_va += step;
        current_pa += step;
        remaining  -= step;
    }

    // Une seule invalidation globale en fin de course : sur de grandes plages,
    // c'est bien moins coûteux qu'un sfence.vma par page.
    FlushTlbAll();
    return true;
}

bool Unmap(VirtAddr virtual_address, std::size_t length) {
    if ((virtual_address % PAGE_SIZE) != 0) {
        return false;
    }

    const std::size_t pages = (length + PAGE_SIZE - 1) / PAGE_SIZE;

    for (std::size_t page = 0; page < pages; ++page) {
        const VirtAddr target = virtual_address + page * PAGE_SIZE;

        std::uint64_t* entry = WalkToLevel(target, LEVEL_COUNT - 1, false);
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

        std::uint64_t* entry = WalkToLevel(target, LEVEL_COUNT - 1, false);
        if (entry == nullptr || (*entry & PTE_VALID) == 0) {
            return false;
        }

        *entry = (PteToPhysical(*entry) >> 12 << PTE_PPN_SHIFT) | arch_flags;
        FlushPage(target);
    }

    return true;
}

PhysAddr Translate(VirtAddr virtual_address) {
    std::uint64_t* table = g_root_table;

    for (unsigned level = 0; level < LEVEL_COUNT; ++level) {
        const std::uint64_t entry = table[IndexOf(virtual_address, level)];

        if ((entry & PTE_VALID) == 0) {
            return 0;
        }

        if (IsLeaf(entry)) {
            // Méga- ou gigapage : l'offset restant est plus large que les 12 bits
            // habituels.
            const unsigned      offset_bits = PAGE_SHIFT + 9 * (LEVEL_COUNT - 1 - level);
            const std::uint64_t page_mask   = (1ull << offset_bits) - 1;
            return (PteToPhysical(entry) & ~page_mask) | (virtual_address & page_mask);
        }

        table = TableAt(PteToPhysical(entry));
    }

    return 0;
}

void FlushPage(VirtAddr virtual_address) {
    FlushTlbPage(virtual_address);
}

void FlushAll(void) {
    FlushTlbAll();
}

PhysAddr RootTable(void) {
    return (RISCV_READ_CSR("satp") & SATP_PPN_MASK) << 12;
}

std::size_t TableFramesUsed(void) {
    return g_frames_used;
}

} /* namespace HAL::MMU */
