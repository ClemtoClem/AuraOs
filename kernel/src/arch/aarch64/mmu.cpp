#include "hal/mmu.hpp"

#include "arch/aarch64/arch_registers.hpp"
#include "hal/boot_info.hpp"
#include "kernel/memory.hpp"

namespace HAL::MMU {

namespace {

    using namespace aarch64;

    constexpr std::size_t ENTRIES_PER_TABLE = 512;

    /// Nombre de bits d'adresse virtuelle décrits par chaque table (48 bits => 4 niveaux).
    constexpr std::uint64_t VIRTUAL_ADDRESS_BITS = 48;
    constexpr std::uint64_t TxSZ = 64 - VIRTUAL_ADDRESS_BITS;

    // ====================================================
    // TABLES DE TRADUCTION
    // ====================================================

    /// Table racine de l'espace bas (TTBR0_EL1), utilisée pour l'identity mapping
    /// du noyau et des périphériques tant qu'il n'y a pas d'espace utilisateur.
    alignas(PAGE_SIZE) std::uint64_t g_root_table[ENTRIES_PER_TABLE];

    /// Réserve de tables intermédiaires, en attendant un gestionnaire de mémoire
    /// physique. Voir la même construction dans l'implémentation x86_64.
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
        // level 0 = table racine (bits 39..47), level 3 = feuille (bits 12..20)
        return (address >> (PAGE_SHIFT + 9 * (3 - level))) & 0x1FF;
    }

    /// Traduit les attributs portables en bits de descripteur ARMv8.
    std::uint64_t ToArchFlags(PageFlags flags) {
        // AF doit être posé : sans lui, le premier accès lève une faute d'accès
        // que ce noyau ne sait pas encore traiter.
        std::uint64_t value = DESC_VALID | DESC_PAGE | DESC_AF;

        const bool device = (flags & FLAG_DEVICE) != 0;
        const bool cached = (flags & FLAG_NO_CACHE) == 0 && !device;

        const std::uint64_t attribute_index =
            device ? MAIR_INDEX_DEVICE
                   : (cached ? MAIR_INDEX_NORMAL_WB : MAIR_INDEX_NORMAL_NC);
        value |= attribute_index << DESC_ATTR_SHIFT;

        // La mémoire de type Device est par nature non partageable ; la mémoire
        // normale doit être marquée « inner shareable » pour rester cohérente
        // entre les cœurs.
        if (!device) {
            value |= DESC_SH_INNER;
        }

        const bool writable = (flags & FLAG_WRITE) != 0;
        const bool user     = (flags & FLAG_USER) != 0;

        if (user) {
            value |= writable ? DESC_AP_RW_ALL : DESC_AP_RO_ALL;
            value |= DESC_nG; // Marquée par ASID : invalidée au changement d'espace
        } else {
            value |= writable ? DESC_AP_RW_EL1 : DESC_AP_RO_EL1;
        }

        // Les deux bits d'interdiction d'exécution sont indépendants : une page
        // noyau exécutable doit rester interdite à l'utilisateur.
        if ((flags & FLAG_EXECUTE) == 0) {
            value |= DESC_PXN | DESC_UXN;
        } else if (!user) {
            value |= DESC_UXN;
        } else {
            value |= DESC_PXN;
        }

        return value;
    }

    /// Taille d'un bloc de niveau 2 : une seule entrée couvre 2 Mio.
    constexpr std::size_t BLOCK_SIZE = 2 * 1024 * 1024;

    /**
     * @brief Descend jusqu'au descripteur de niveau `target_level` couvrant `address`.
     * @param create Alloue les tables intermédiaires manquantes si `true`.
     */
    std::uint64_t* WalkToLevel(VirtAddr address, unsigned target_level, bool create) {
        std::uint64_t* table = g_root_table;

        for (unsigned level = 0; level < target_level; ++level) {
            std::uint64_t& entry = table[IndexOf(address, level)];

            if ((entry & DESC_VALID) == 0) {
                if (!create) {
                    return nullptr;
                }

                const PhysAddr frame = AllocateFrame();
                if (frame == 0) {
                    return nullptr;
                }

                // Un descripteur de table ne porte aucune permission : les
                // restrictions sont entièrement décidées par la feuille.
                entry = frame | DESC_VALID | DESC_TABLE;
            } else if ((entry & DESC_TABLE) == 0) {
                // Un descripteur de bloc occupe déjà cette plage ; le découper
                // n'est pas géré par cette implémentation.
                return nullptr;
            }

            table = TableAt(entry & DESC_ADDRESS_MASK);
        }

        return &table[IndexOf(address, target_level)];
    }

    /// Raccourci vers le descripteur de page (niveau 3).
    std::uint64_t* WalkTo(VirtAddr address, bool create) {
        return WalkToLevel(address, 3, create);
    }

    /// Invalide l'entrée de TLB d'EL1 correspondant à une adresse virtuelle.
    void InvalidatePage(VirtAddr address) {
        // TLBI prend un numéro de page (adresse >> 12), pas une adresse.
        const std::uint64_t page = address >> PAGE_SHIFT;

        asm volatile(
            "dsb ishst      \n"   // Les écritures de tables doivent être visibles
            "tlbi vaae1is, %0\n"  // Invalidation partagée entre tous les cœurs
            "dsb ish        \n"
            "isb            \n"
            :
            : "r"(page)
            : "memory");
    }

} /* namespace */

bool Init(void) {
    g_frames_used = 0;
    memset(g_root_table, 0, sizeof(g_root_table));

    // --- Identity mapping de la mémoire physique ---
    // Le noyau s'exécute déjà à son adresse physique : le mappage doit être
    // l'identité, sinon l'activation de la MMU ferait disparaître le code en
    // cours d'exécution.
    const BootInfo& info = GetBootInfo();

    // Les périphériques de la machine `virt` (GIC, PL011, PCI) vivent tous sous
    // 0x4000_0000, en dessous de la RAM.
    if (!Map(0, 0, 0x4000'0000, FLAG_READ | FLAG_WRITE | FLAG_DEVICE)) {
        return false;
    }

    const std::uint64_t ram_end = (info.highest_address > 0x4000'0000)
                                      ? info.highest_address
                                      : 0x4800'0000; // 128 Mio par défaut
    if (!Map(0x4000'0000, 0x4000'0000, ram_end - 0x4000'0000,
             FLAG_READ | FLAG_WRITE | FLAG_EXECUTE)) {
        return false;
    }

    // --- Configuration des registres de traduction ---
    AARCH64_WRITE_SYSREG("mair_el1", MAIR_VALUE);

    const std::uint64_t tcr =
        (TxSZ << TCR_T0SZ_SHIFT) | (TxSZ << TCR_T1SZ_SHIFT) |
        TCR_TG0_4K | TCR_TG1_4K |
        TCR_IRGN0_WBWA | TCR_ORGN0_WBWA | TCR_SH0_INNER |
        TCR_IRGN1_WBWA | TCR_ORGN1_WBWA | TCR_SH1_INNER |
        (1ull << TCR_IPS_SHIFT); // IPS = 36 bits d'adresse physique (64 Gio)
    AARCH64_WRITE_SYSREG("tcr_el1", tcr);

    // TTBR0 couvre la moitié basse (identity mapping), TTBR1 la moitié haute :
    // cette dernière reste vide tant que le noyau n'est pas relogé en haut.
    const auto root = reinterpret_cast<std::uint64_t>(g_root_table);
    AARCH64_WRITE_SYSREG("ttbr0_el1", root);
    AARCH64_WRITE_SYSREG("ttbr1_el1", root);

    FlushAll();

    // --- Activation de la MMU et des caches ---
    std::uint64_t sctlr = AARCH64_READ_SYSREG("sctlr_el1");
    sctlr |= SCTLR_M | SCTLR_C | SCTLR_I;
    AARCH64_WRITE_SYSREG("sctlr_el1", sctlr);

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
        // Un bloc de 2 Mio remplace 512 descripteurs de page *et* la table qui
        // les contient : sans cette optimisation, l'identity mapping du premier
        // gigaoctet épuiserait à lui seul l'allocateur de tables.
        const bool block_possible = (current_va % BLOCK_SIZE) == 0 &&
                                    (current_pa % BLOCK_SIZE) == 0 &&
                                    remaining >= BLOCK_SIZE;

        const unsigned    level = block_possible ? 2u : 3u;
        const std::size_t step  = block_possible ? BLOCK_SIZE : PAGE_SIZE;

        std::uint64_t* entry = WalkToLevel(current_va, level, true);
        if (entry == nullptr) {
            return false;
        }

        // Le bit 1 distingue un bloc (0) d'une page de niveau 3 (1).
        const std::uint64_t descriptor_flags =
            block_possible ? (arch_flags & ~DESC_PAGE) : arch_flags;

        *entry = (current_pa & DESC_ADDRESS_MASK) | descriptor_flags;

        current_va += step;
        current_pa += step;
        remaining  -= step;
    }

    // Une seule invalidation globale en fin de course : sur de grandes plages,
    // c'est bien moins coûteux qu'un TLBI par page.
    FlushAll();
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
            continue;
        }

        *entry = 0;
        InvalidatePage(target);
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
        if (entry == nullptr || (*entry & DESC_VALID) == 0) {
            return false;
        }

        *entry = (*entry & DESC_ADDRESS_MASK) | arch_flags;
        InvalidatePage(target);
    }

    return true;
}

PhysAddr Translate(VirtAddr virtual_address) {
    std::uint64_t* table = g_root_table;

    for (unsigned level = 0; level < 3; ++level) {
        const std::uint64_t entry = table[IndexOf(virtual_address, level)];

        if ((entry & DESC_VALID) == 0) {
            return 0;
        }

        // Un descripteur de bloc termine le parcours avant le niveau 3.
        if ((entry & DESC_TABLE) == 0) {
            const unsigned      offset_bits = PAGE_SHIFT + 9 * (3 - level);
            const std::uint64_t block_mask  = (1ull << offset_bits) - 1;
            return (entry & DESC_ADDRESS_MASK & ~block_mask) |
                   (virtual_address & block_mask);
        }

        table = TableAt(entry & DESC_ADDRESS_MASK);
    }

    const std::uint64_t entry = table[IndexOf(virtual_address, 3)];
    if ((entry & DESC_VALID) == 0) {
        return 0;
    }

    return (entry & DESC_ADDRESS_MASK) | (virtual_address & (PAGE_SIZE - 1));
}

void FlushPage(VirtAddr virtual_address) {
    InvalidatePage(virtual_address);
}

void FlushAll(void) {
    asm volatile(
        "dsb ishst    \n"
        "tlbi vmalle1 \n"   // Invalide tout le TLB d'EL1
        "dsb ish      \n"
        "isb          \n"
        : : : "memory");
}

PhysAddr RootTable(void) {
    return AARCH64_READ_SYSREG("ttbr0_el1") & DESC_ADDRESS_MASK;
}

std::size_t TableFramesUsed(void) {
    return g_frames_used;
}

} /* namespace HAL::MMU */
