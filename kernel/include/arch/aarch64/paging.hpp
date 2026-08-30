#pragma once

/**
 * @brief Backend de pagination AArch64 : quatre niveaux, granule de 4 Kio.
 *
 * ## Particularites du format
 *
 * - Le bit 1 distingue table et bloc, mais son sens *s'inverse* au dernier
 *   niveau : a 1 il designe une table aux niveaux 0 a 2, et une page au
 *   niveau 3. Une entree de niveau 3 avec ce bit a zero est invalide.
 * - Les permissions ne sont pas des bits independants mais un champ AP de deux
 *   bits, qui code simultanement les droits du noyau et ceux de l'utilisateur.
 *   Il n'y a pas d'encodage pour l'ecriture seule.
 * - L'interdiction d'execution est double : PXN pour le noyau, UXN pour
 *   l'utilisateur. Une page de code noyau doit poser UXN, faute de quoi
 *   l'utilisateur pourrait l'executer.
 * - Le type de memoire n'est pas dans l'entree : elle ne porte qu'un index de
 *   trois bits vers l'un des huit octets de MAIR_EL1.
 * - Le drapeau d'acces (AF) doit etre pose : sans lui, le premier acces leve une
 *   faute que ce noyau ne sait pas encore traiter.
 */

#include <cstdint>

#include "arch/aarch64/arch_registers.hpp"
#include "memory/core/memory_attributes.hpp"
#include "memory/vmm/page_table.hpp"
#include "memory/vmm/page_table_walker.hpp"

namespace aarch64 {

    struct PagingFormat {
        using Entry = std::uint64_t;

        static constexpr unsigned LEVELS = 4;

        static constexpr Entry VALID = 1ull << 0;
        /// Aux niveaux 0..2 : table. Au niveau 3 : page. Voir la note ci-dessus.
        static constexpr Entry TABLE_OR_PAGE = 1ull << 1;

        static constexpr unsigned ATTR_INDEX_SHIFT = 2;
        static constexpr Entry    ACCESS_FLAG      = 1ull << 10;
        static constexpr Entry    NOT_GLOBAL       = 1ull << 11;
        static constexpr Entry    PRIVILEGED_XN    = 1ull << 53;
        static constexpr Entry    USER_XN          = 1ull << 54;

        static constexpr Entry SHAREABLE_INNER = 3ull << 8;

        // Champ AP, bits 6-7. Il code d'un coup les droits des deux niveaux.
        static constexpr Entry AP_KERNEL_RW = 0ull << 6;
        static constexpr Entry AP_ALL_RW    = 1ull << 6;
        static constexpr Entry AP_KERNEL_RO = 2ull << 6;
        static constexpr Entry AP_ALL_RO    = 3ull << 6;
        static constexpr Entry AP_MASK      = 3ull << 6;

        static constexpr Entry ADDRESS_MASK = 0x0000'FFFF'FFFF'F000ull;

        static constexpr Entry EmptyEntry() { return 0; }

        static constexpr bool IsValid(Entry entry) { return (entry & VALID) != 0; }

        static constexpr bool IsLeaf(Entry entry, unsigned level) {
            if (level + 1 == LEVELS) {
                // Au dernier niveau, le bit doit etre arme pour que l'entree
                // designe une page ; sinon elle est simplement invalide.
                return (entry & TABLE_OR_PAGE) != 0;
            }
            return (entry & TABLE_OR_PAGE) == 0;
        }

        /// Blocs de 2 Mio au niveau 2, de 1 Gio au niveau 1.
        static constexpr bool SupportsLeafAt(unsigned level) {
            return level == 1 || level == 2;
        }

        static constexpr kernel::memory::PhysicalAddress AddressOf(Entry entry, unsigned) {
            return kernel::memory::PhysicalAddress{entry & ADDRESS_MASK};
        }

        static constexpr Entry MakeTable(kernel::memory::PhysicalAddress physical) {
            // Un descripteur de table ne porte aucune permission : les
            // restrictions sont entierement decidees par la feuille.
            return (physical.Value() & ADDRESS_MASK) | VALID | TABLE_OR_PAGE;
        }

        static constexpr bool Accepts(kernel::memory::MemoryAttributes attributes) {
            (void)attributes;
            return true;
        }

        static Entry MakeLeaf(kernel::memory::PhysicalAddress physical,
                              kernel::memory::MemoryAttributes attributes,
                              unsigned level) {
            using namespace kernel::memory;

            Entry entry = (physical.Value() & ADDRESS_MASK) | VALID | ACCESS_FLAG;

            if (level + 1 == LEVELS) {
                entry |= TABLE_OR_PAGE;  // Page de dernier niveau.
            }

            const bool device = attributes.type == MemoryType::Device;
            const std::uint64_t attribute_index =
                device ? MAIR_INDEX_DEVICE
                       : (IsCacheable(attributes.type) ? MAIR_INDEX_NORMAL_WB
                                                       : MAIR_INDEX_NORMAL_NC);
            entry |= attribute_index << ATTR_INDEX_SHIFT;

            // La memoire de peripherique est par nature non partageable ; la
            // memoire normale doit etre « inner shareable » pour rester coherente
            // entre les coeurs.
            if (!device) {
                entry |= SHAREABLE_INNER;
            }

            const bool writable = IsWritable(attributes.permissions);
            const bool user     = attributes.privilege == Privilege::User;

            if (user) {
                entry |= writable ? AP_ALL_RW : AP_ALL_RO;
                // Marquee par ASID : invalidee lors d'un changement d'espace.
                entry |= NOT_GLOBAL;
            } else {
                entry |= writable ? AP_KERNEL_RW : AP_KERNEL_RO;
            }

            // Les deux interdictions sont independantes. Une page de code noyau
            // doit rester interdite a l'utilisateur, et reciproquement.
            if (!IsExecutable(attributes.permissions)) {
                entry |= PRIVILEGED_XN | USER_XN;
            } else if (user) {
                entry |= PRIVILEGED_XN;
            } else {
                entry |= USER_XN;
            }

            return entry;
        }

        static kernel::memory::MemoryAttributes AttributesOf(Entry entry, unsigned) {
            using namespace kernel::memory;

            MemoryAttributes attributes{};

            const Entry access   = entry & AP_MASK;
            const bool  user     = (access == AP_ALL_RW) || (access == AP_ALL_RO);
            const bool  writable = (access == AP_KERNEL_RW) || (access == AP_ALL_RW);

            attributes.privilege = user ? Privilege::User : Privilege::Kernel;

            const bool execute_denied =
                user ? ((entry & USER_XN) != 0) : ((entry & PRIVILEGED_XN) != 0);

            if (writable && !execute_denied) {
                attributes.permissions = MemoryPermissions::ReadWriteExecute;
            } else if (writable) {
                attributes.permissions = MemoryPermissions::ReadWrite;
            } else if (!execute_denied) {
                attributes.permissions = MemoryPermissions::ReadExecute;
            } else {
                attributes.permissions = MemoryPermissions::Read;
            }

            const std::uint64_t index = (entry >> ATTR_INDEX_SHIFT) & 0x7;
            if (index == MAIR_INDEX_DEVICE) {
                attributes.type = MemoryType::Device;
            } else if (index == MAIR_INDEX_NORMAL_NC) {
                attributes.type = MemoryType::Uncached;
            } else {
                attributes.type = MemoryType::Normal;
            }

            attributes.global = (entry & NOT_GLOBAL) == 0;
            return attributes;
        }

        static void InvalidatePage(kernel::memory::VirtualAddress address) {
            // TLBI prend un numero de page, non une adresse.
            const std::uint64_t page = address.Value() >> kernel::memory::Page::SHIFT;
            asm volatile(
                "dsb ishst        \n"
                "tlbi vaae1is, %0 \n"
                "dsb ish          \n"
                "isb              \n"
                : : "r"(page) : "memory");
        }

        static void Barrier() {
            // Les ecritures de tables doivent etre achevees avant que le
            // materiel ne les relise : sur ARM, rien ne le garantit sans DSB.
            asm volatile("dsb ishst\n\tisb" : : : "memory");
        }
    };

    struct Paging {
        using Walker = kernel::memory::PageTableWalker<PagingFormat>;

        static constexpr unsigned LEVELS = PagingFormat::LEVELS;

        static bool Supports(kernel::memory::PageSize size) {
            return Walker::LevelFor(size).Match(
                [](unsigned level) {
                    return PagingFormat::SupportsLeafAt(level) || level + 1 == LEVELS;
                },
                [] { return false; });
        }

        static kernel::memory::MemoryResult<kernel::memory::PageTableRoot> CreateRoot(
            kernel::memory::PhysicalMemoryManager& frames) {
            return Walker::CreateRoot(frames);
        }

        static void DestroyRoot(kernel::memory::PageTableRoot root,
                                kernel::memory::PhysicalMemoryManager& frames) {
            Walker::DestroyRoot(root, frames);
        }

        static kernel::memory::PageTableRoot CurrentRoot() {
            return kernel::memory::PageTableRoot{
                kernel::memory::PhysicalAddress{AARCH64_READ_SYSREG("ttbr0_el1") &
                                                PagingFormat::ADDRESS_MASK},
                0};
        }

        static void Activate(kernel::memory::PageTableRoot root) {
            AARCH64_WRITE_SYSREG("ttbr0_el1", root.physical.Value());
            InvalidateAll();
        }

        static kernel::memory::MemoryStatus Map(
            kernel::memory::PageTableRoot root, kernel::memory::VirtualAddress virtual_address,
            kernel::memory::PhysicalAddress physical_address, std::uint64_t length,
            kernel::memory::MemoryAttributes attributes,
            kernel::memory::PhysicalMemoryManager& frames) {
            return Walker::Map(root, virtual_address, physical_address, length,
                               attributes, frames);
        }

        static kernel::memory::MemoryStatus Unmap(
            kernel::memory::PageTableRoot root,
            kernel::memory::VirtualAddress virtual_address, std::uint64_t length) {
            return Walker::Unmap(root, virtual_address, length);
        }

        static kernel::memory::MemoryStatus Protect(
            kernel::memory::PageTableRoot root,
            kernel::memory::VirtualAddress virtual_address, std::uint64_t length,
            kernel::memory::MemoryAttributes attributes) {
            return Walker::Protect(root, virtual_address, length, attributes);
        }

        static kernel::lib::Option<kernel::memory::PhysicalAddress> Translate(
            kernel::memory::PageTableRoot root,
            kernel::memory::VirtualAddress virtual_address) {
            return Walker::Translate(root, virtual_address);
        }

        static kernel::lib::Option<kernel::memory::MemoryAttributes> Query(
            kernel::memory::PageTableRoot root,
            kernel::memory::VirtualAddress virtual_address) {
            return Walker::Query(root, virtual_address);
        }

        static void InvalidatePage(kernel::memory::VirtualAddress address) {
            PagingFormat::InvalidatePage(address);
        }

        static void InvalidateAll() {
            asm volatile(
                "dsb ishst    \n"
                "tlbi vmalle1 \n"
                "dsb ish      \n"
                "isb          \n"
                : : : "memory");
        }

        static void Barrier() { PagingFormat::Barrier(); }
    };

} // namespace aarch64
