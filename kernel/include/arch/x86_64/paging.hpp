#pragma once

/**
 * @brief Backend de pagination x86_64 : PML4 -> PDPT -> PD -> PT.
 *
 * Ne contient que ce qui touche a l'encodage des entrees et aux registres du
 * processeur ; toute la logique de parcours vit dans PageTableWalker.
 *
 * ## Particularites du format
 *
 * - La lecture est *implicite* : une page presente est toujours lisible, et
 *   aucun bit ne permet de l'interdire. C'est la raison pour laquelle
 *   MemoryPermissions ne propose pas l'ecriture seule.
 * - Le bit NX est actif *bas* : il faut le poser pour *interdire* l'execution,
 *   l'inverse de l'intuition et de ce que font les deux autres architectures.
 * - Le bit qui distingue un bloc d'une table (PS, bit 7) n'existe qu'aux niveaux
 *   intermediaires : au dernier, toute entree valide est une page.
 */

#include <cstdint>

#include "arch/x86_64/arch_registers.hpp"
#include "arch/x86_64/cpuid.hpp"
#include "hal/interrupt.hpp"
#include "memory/core/memory_attributes.hpp"
#include "memory/vmm/page_table.hpp"
#include "memory/vmm/page_table_walker.hpp"
#include "memory/vmm/page_fault.hpp"

namespace x86_64 {

    /// Encodage d'une entree de table x86_64, identique aux quatre niveaux.
    struct PagingFormat {
        using Entry = std::uint64_t;

        static constexpr unsigned LEVELS = 4;

        static constexpr Entry PRESENT       = 1ull << 0;
        static constexpr Entry WRITABLE      = 1ull << 1;
        static constexpr Entry USER          = 1ull << 2;
        static constexpr Entry WRITE_THROUGH = 1ull << 3;
        static constexpr Entry CACHE_DISABLE = 1ull << 4;
        static constexpr Entry ACCESSED      = 1ull << 5;
        static constexpr Entry DIRTY         = 1ull << 6;
        /// Page Size : l'entree designe un bloc et non une table.
        static constexpr Entry HUGE          = 1ull << 7;
        static constexpr Entry GLOBAL        = 1ull << 8;
        static constexpr Entry NO_EXECUTE    = 1ull << 63;

        /// Bit PAT aux deux positions que le format lui reserve : bit 7 dans
        /// une page de 4 Kio, bit 12 dans un bloc (2 Mio ou 1 Gio).
        static constexpr Entry PAT_LEAF      = 1ull << 7;
        static constexpr Entry PAT_BLOCK     = 1ull << 12;

        /// Bits 12..51 : l'adresse physique portee par l'entree.
        static constexpr Entry ADDRESS_MASK = 0x000F'FFFF'FFFF'F000ull;

        static constexpr Entry EmptyEntry() { return 0; }

        static constexpr bool IsValid(Entry entry) { return (entry & PRESENT) != 0; }

        static constexpr bool IsLeaf(Entry entry, unsigned level) {
            // Au dernier niveau il n'y a plus de table possible : toute entree
            // valide est une page, et le bit HUGE y à un autre sens (PAT).
            return (level + 1 == LEVELS) || (entry & HUGE) != 0;
        }

        /// Les blocs existent aux niveaux 2 (2 Mio) et 1 (1 Gio), pas à la racine.
        static constexpr bool SupportsLeafAt(unsigned level) {
            return level == 1 || level == 2;
        }

        static constexpr aura::kernel::memory::PhysicalAddress AddressOf(Entry entry, unsigned) {
            return aura::kernel::memory::PhysicalAddress{entry & ADDRESS_MASK};
        }

        static constexpr Entry MakeTable(aura::kernel::memory::PhysicalAddress physical) {
            // Une table intermediaire reste permissive : les restrictions se
            // posent sur la feuille, et le processeur intersecte les deux.
            return (physical.Value() & ADDRESS_MASK) | PRESENT | WRITABLE | USER;
        }

        static constexpr bool Accepts(aura::kernel::memory::MemoryAttributes attributes) {
            // Toute combinaison exprimable par MemoryPermissions l'est ici.
            (void)attributes;
            return true;
        }

        static Entry MakeLeaf(aura::kernel::memory::PhysicalAddress physical,
                              aura::kernel::memory::MemoryAttributes attributes,
                              unsigned level) {
            using namespace aura::kernel::memory;

            Entry entry = (physical.Value() & ADDRESS_MASK) | PRESENT;

            // Accessed et Dirty sont poses d'emblee : le processeur les
            // ecrirait de toute facon au premier acces, et lui epargner cette
            // ecriture evite une invalidation de ligne de cache partagee.
            entry |= ACCESSED | DIRTY;

            if (IsWritable(attributes.permissions)) {
                entry |= WRITABLE;
            }
            if (!IsExecutable(attributes.permissions)) {
                // Actif bas, et seulement si EFER.NXE a ete arme par boot.asm.
                entry |= NO_EXECUTE;
            }
            if (attributes.privilege == Privilege::User) {
                entry |= USER;
            }
            if (attributes.global) {
                entry |= GLOBAL;
            }

            switch (attributes.type) {
            case MemoryType::Device:
            case MemoryType::Uncached:
                entry |= CACHE_DISABLE;
                break;
            case MemoryType::WriteThrough:
                entry |= WRITE_THROUGH;
                break;
            case MemoryType::WriteCombining:
                // Entree 4 du PAT, programmee en WC par PrepareTranslation().
                // Une page de dernier niveau utilise le bit 7 ; un bloc utilise
                // le bit 12, libre car son adresse est alignee sur sa taille.
                entry |= (level + 1 == LEVELS) ? PAT_LEAF : PAT_BLOCK;
                break;
            case MemoryType::Normal:
            case MemoryType::WriteBack:
                break;
            }

            if (level + 1 != LEVELS) {
                entry |= HUGE;
            }
            return entry;
        }

        static aura::kernel::memory::MemoryAttributes AttributesOf(Entry entry, unsigned level) {
            using namespace aura::kernel::memory;

            MemoryAttributes attributes{};

            const bool writable   = (entry & WRITABLE) != 0;
            const bool executable = (entry & NO_EXECUTE) == 0;

            if (writable && executable) {
                attributes.permissions = MemoryPermissions::ReadWriteExecute;
            } else if (writable) {
                attributes.permissions = MemoryPermissions::ReadWrite;
            } else if (executable) {
                attributes.permissions = MemoryPermissions::ReadExecute;
            } else {
                attributes.permissions = MemoryPermissions::Read;
            }

            attributes.privilege = ((entry & USER) != 0) ? Privilege::User
                                                         : Privilege::Kernel;
            attributes.global = (entry & GLOBAL) != 0;

            const bool pat = (level + 1 == LEVELS)
                                 ? ((entry & PAT_LEAF) != 0)
                                 : ((entry & PAT_BLOCK) != 0);
            if (pat) {
                attributes.type = MemoryType::WriteCombining;
            } else if ((entry & CACHE_DISABLE) != 0) {
                attributes.type = MemoryType::Device;
            } else if ((entry & WRITE_THROUGH) != 0) {
                attributes.type = MemoryType::WriteThrough;
            } else {
                attributes.type = MemoryType::Normal;
            }

            return attributes;
        }

        static void InvalidatePage(aura::kernel::memory::VirtualAddress address) {
            asm volatile("invlpg (%0)" : : "r"(address.Value()) : "memory");
        }

        static void Barrier() {
            // Les ecritures de tables sont des ecritures memoire ordinaires ; le
            // processeur les voit dans l'ordre, mais le compilateur doit etre
            // empeche de les deplacer au-dela de l'invalidation.
            asm volatile("" : : : "memory");
        }
    };

    /**
     * @brief Backend x86_64 satisfaisant le concept HardwarePaging.
     */
    struct Paging {
        using Walker = aura::kernel::memory::PageTableWalker<PagingFormat>;

        static constexpr unsigned LEVELS = PagingFormat::LEVELS;

        static bool Supports(aura::kernel::memory::PageSize size) {
            return Walker::LevelFor(size).Match(
                [](unsigned level) {
                    return PagingFormat::SupportsLeafAt(level) || level + 1 == LEVELS;
                },
                [] { return false; });
        }

        static aura::kernel::memory::MemoryResult<aura::kernel::memory::PageTableRoot> CreateRoot(
            aura::kernel::memory::PhysicalMemoryManager& frames) {
            return Walker::CreateRoot(frames);
        }

        static void DestroyRoot(aura::kernel::memory::PageTableRoot root,
                                aura::kernel::memory::PhysicalMemoryManager& frames) {
            Walker::DestroyRoot(root, frames);
        }

        static aura::kernel::memory::PageTableRoot CurrentRoot() {
            return aura::kernel::memory::PageTableRoot{
                aura::kernel::memory::PhysicalAddress{ReadCr3() & PagingFormat::ADDRESS_MASK}, 0};
        }

        static void Activate(aura::kernel::memory::PageTableRoot root) {
            // Ecrire CR3 vide integralement le TLB des entrees non globales :
            // aucune invalidation supplementaire n'est necessaire.
            WriteCr3(root.physical.Value());
        }

        static aura::kernel::memory::MemoryStatus Map(
            aura::kernel::memory::PageTableRoot root, aura::kernel::memory::VirtualAddress virtual_address,
            aura::kernel::memory::PhysicalAddress physical_address, std::uint64_t length,
            aura::kernel::memory::MemoryAttributes attributes,
            aura::kernel::memory::PhysicalMemoryManager& frames) {
            return Walker::Map(root, virtual_address, physical_address, length,
                               attributes, frames);
        }

        static aura::kernel::memory::MemoryStatus Unmap(
            aura::kernel::memory::PageTableRoot root,
            aura::kernel::memory::VirtualAddress virtual_address, std::uint64_t length) {
            return Walker::Unmap(root, virtual_address, length);
        }

        static aura::kernel::memory::MemoryStatus Protect(
            aura::kernel::memory::PageTableRoot root,
            aura::kernel::memory::VirtualAddress virtual_address, std::uint64_t length,
            aura::kernel::memory::MemoryAttributes attributes) {
            return Walker::Protect(root, virtual_address, length, attributes);
        }

        static aura::kernel::lib::Option<aura::kernel::memory::PhysicalAddress> Translate(
            aura::kernel::memory::PageTableRoot root,
            aura::kernel::memory::VirtualAddress virtual_address) {
            return Walker::Translate(root, virtual_address);
        }

        static aura::kernel::lib::Option<aura::kernel::memory::MemoryAttributes> Query(
            aura::kernel::memory::PageTableRoot root,
            aura::kernel::memory::VirtualAddress virtual_address) {
            return Walker::Query(root, virtual_address);
        }

        static void InvalidatePage(aura::kernel::memory::VirtualAddress address) {
            PagingFormat::InvalidatePage(address);
        }

        static void InvalidateAll() {
            // Recharger CR3 avec sa propre valeur purge tout ce qui n'est pas
            // global. Les entrees globales survivraient : les chasser demande de
            // basculer CR4.PGE, ce que ne fait aucun chemin courant.
            WriteCr3(ReadCr3());
        }

        static void Barrier() { PagingFormat::Barrier(); }

        static aura::kernel::memory::MemoryStatus PrepareTranslation() {
            // CR4.PGE autorise les pages globales, qui survivent aux
            // rechargements de CR3 et rendent peu couteux un futur changement
            // d'espace utilisateur.
            WriteCr4(ReadCr4() | CR4_PGE);

            // Entree 4 du PAT : write-combining. Les entrees par defaut du
            // firmware ne la definissent pas toujours, et sans elle le bit PAT
            // des pages framebuffer designerait un autre type.
            if (Cpuid::Has(CpuFeature::Pat)) {
                const std::uint64_t pat = ReadMsr(MSR_IA32_PAT);
                WriteMsr(MSR_IA32_PAT,
                         (pat & ~(0xFFull << 32)) | (0x01ull << 32));
            }
            return {};
        }

        // Vecteur de l'exception #PF.
        static constexpr std::uint32_t PAGE_FAULT_VECTOR = 14;

        /// Bits du code d'erreur empile par le processeur.
        static constexpr std::uint64_t ERROR_PRESENT     = 1ull << 0;
        static constexpr std::uint64_t ERROR_WRITE       = 1ull << 1;
        static constexpr std::uint64_t ERROR_USER        = 1ull << 2;
        static constexpr std::uint64_t ERROR_RESERVED    = 1ull << 3;
        static constexpr std::uint64_t ERROR_INSTRUCTION = 1ull << 4;

        static aura::kernel::memory::PageFault DecodeFault(const HAL::Interrupt::Frame& frame) {
            using namespace aura::kernel::memory;

            PageFault fault{};
            // CR2 a ete lu par le repartiteur : le relire ici donnerait l'adresse
            // d'une faute survenue depuis.
            fault.address     = VirtualAddress{frame.fault_address};
            fault.instruction = frame.instruction;
            fault.user        = (frame.error_code & ERROR_USER) != 0;

            if ((frame.error_code & ERROR_INSTRUCTION) != 0) {
                fault.access = AccessType::Execute;
            } else if ((frame.error_code & ERROR_WRITE) != 0) {
                fault.access = AccessType::Write;
            } else {
                fault.access = AccessType::Read;
            }

            if ((frame.error_code & ERROR_RESERVED) != 0) {
                fault.reason = FaultReason::MalformedEntry;
            } else if ((frame.error_code & ERROR_PRESENT) != 0) {
                // Le bit est arme quand la page *etait* presente : la faute vient
                // donc des droits, non de son absence.
                fault.reason = FaultReason::ProtectionViolation;
            } else {
                fault.reason = FaultReason::NotPresent;
            }

            return fault;
        }

        static bool InstallFaultHandler(HAL::Interrupt::Handler handler) {
            return HAL::Interrupt::Register(PAGE_FAULT_VECTOR, handler);
        }
    };

} // namespace x86_64
