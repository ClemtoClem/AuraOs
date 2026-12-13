#pragma once

/**
 * @brief Backend de pagination RISC-V 64 : Sv39 ou Sv48.
 *
 * ## Particularites du format
 *
 * - C'est le seul des trois formats ou l'*absence* de permission distingue une
 *   table d'une feuille : une entree dont R, W et X sont tous nuls designe la
 *   table du niveau inferieur. Il n'existe donc pas de bit dedie.
 * - Les trois permissions sont independantes, mais l'encodage R=0, W=1 est
 *   reserve par la specification et faute sur le materiel — d'ou l'absence
 *   d'ecriture seule dans MemoryPermissions.
 * - L'adresse n'est pas a sa place naturelle : le numero de page occupe les bits
 *   10 a 53, et non 12 a 55. Un masque d'adresse ne suffit pas, il faut decaler.
 * - Aucun attribut de cache dans l'entree : le type de memoire est fixe par le
 *   plan d'adressage physique de la plateforme. FLAG_DEVICE n'a donc pas
 *   d'equivalent ici, et c'est une difference de fond avec les deux autres.
 * - Trois niveaux et non quatre : l'espace virtuel n'a que 39 bits en Sv39.
 *
 * ## Sv39 ou Sv48
 *
 * RISC-V definit plusieurs formats emboites : Sv39 (trois niveaux, 39 bits de
 * virtuel), Sv48 (quatre niveaux, 48 bits), Sv57 (cinq niveaux). Passer de l'un
 * a l'autre ne change **que** le nombre de niveaux et le champ MODE de `satp` :
 * l'encodage d'une entree, les permissions et les tailles de page sont
 * identiques. C'est ce qui rend le portage si court.
 *
 * Le choix se fait **a la compilation**, comme celui du backend lui-meme : le
 * nombre de niveaux est un parametre de type du parcoureur de tables, pas une
 * variable. `make ARCH=riscv64 SV=48` batit la variante a quatre niveaux ; sans
 * cela, Sv39 — le seul format que toute implementation RV64 doit fournir.
 *
 * Un noyau bati pour Sv48 ne demarrera pas sur un processeur qui l'ignore : le
 * champ MODE de `satp` est WARL, une valeur non reconnue y est silencieusement
 * ecartee, et la traduction resterait desactivee sans que rien ne le signale.
 * `Activate` relit donc `satp` et panique plutot que de laisser courir.
 */

#include <cstdint>

#include "arch/riscv64/arch_registers.hpp"
#include "hal/interrupt.hpp"
#include "kernel/panic.hpp"
#include "memory/core/memory_attributes.hpp"
#include "memory/vmm/page_table.hpp"
#include "memory/vmm/page_table_walker.hpp"

namespace riscv64 {

    struct PagingFormat {
        using Entry = std::uint64_t;

#if defined(RISCV_SV48)
        /// Sv48 : quatre niveaux, 48 bits de virtuel.
        static constexpr unsigned      LEVELS    = 4;
        static constexpr std::uint64_t SATP_MODE = SATP_MODE_SV48;
        static constexpr const char*   MODE_NAME = "Sv48";
#else
        /// Sv39 : trois niveaux, 39 bits de virtuel. Le format de base du RV64.
        static constexpr unsigned      LEVELS    = 3;
        static constexpr std::uint64_t SATP_MODE = SATP_MODE_SV39;
        static constexpr const char*   MODE_NAME = "Sv39";
#endif

        static constexpr Entry VALID    = 1ull << 0;
        static constexpr Entry READ     = 1ull << 1;
        static constexpr Entry WRITE    = 1ull << 2;
        static constexpr Entry EXECUTE  = 1ull << 3;
        static constexpr Entry USER     = 1ull << 4;
        static constexpr Entry GLOBAL   = 1ull << 5;
        static constexpr Entry ACCESSED = 1ull << 6;
        static constexpr Entry DIRTY    = 1ull << 7;

        static constexpr Entry PERMISSIONS = READ | WRITE | EXECUTE;
        static constexpr unsigned PPN_SHIFT = 10;

        static constexpr Entry EmptyEntry() { return 0; }

        static constexpr bool IsValid(Entry entry) { return (entry & VALID) != 0; }

        /// Une entree sans aucune permission designe une table, pas une page.
        static constexpr bool IsLeaf(Entry entry, unsigned) {
            return (entry & PERMISSIONS) != 0;
        }

        /// Megapages de 2 Mio au niveau 1, gigapages de 1 Gio au niveau 0.
        /**
         * @brief Une feuille est permise à **tout** niveau.
         *
         * C'est la lettre de la spécification : « any level of PTE may be a leaf
         * PTE ». Une entrée portant au moins une permission est une feuille, où
         * qu'elle se trouve, et couvre alors toute la plage de son niveau — 4 Kio,
         * 2 Mio, 1 Gio, et 512 Gio en Sv48.
         *
         * La première rédaction énumérait `level == 0 || level == 1`, ce qui
         * était juste **en Sv39 seulement** : les niveaux y sont numérotés depuis
         * la racine, et ajouter un quatrième niveau décale tout d'un cran. En
         * Sv48, les pages de 2 Mio tombaient au niveau 2 et se retrouvaient
         * refusées — un format de traduction plus large qui savait faire *moins*
         * de choses que l'étroit.
         */
        static constexpr bool SupportsLeafAt(unsigned) { return true; }

        static constexpr aura::kernel::memory::PhysicalAddress AddressOf(Entry entry, unsigned) {
            return aura::kernel::memory::PhysicalAddress{
                ((entry >> PPN_SHIFT) & ((1ull << 44) - 1)) << 12};
        }

        static constexpr Entry Encode(aura::kernel::memory::PhysicalAddress physical) {
            return (physical.Value() >> 12) << PPN_SHIFT;
        }

        static constexpr Entry MakeTable(aura::kernel::memory::PhysicalAddress physical) {
            // Valide, sans aucune permission : c'est exactement ce qui la
            // distingue d'une feuille.
            return Encode(physical) | VALID;
        }

        static constexpr bool Accepts(aura::kernel::memory::MemoryAttributes attributes) {
            // Une feuille sans aucune permission serait relue comme une table :
            // une page de garde ne peut donc pas etre mappee, elle doit
            // simplement rester absente.
            return attributes.permissions != aura::kernel::memory::MemoryPermissions::None;
        }

        static Entry MakeLeaf(aura::kernel::memory::PhysicalAddress physical,
                              aura::kernel::memory::MemoryAttributes attributes,
                              unsigned) {
            using namespace aura::kernel::memory;

            // A et D poses d'emblee : certaines implementations levent une faute
            // au lieu de les mettre a jour elles-memes, et ce noyau ne saurait
            // pas encore la traiter.
            Entry entry = Encode(physical) | VALID | ACCESSED | DIRTY;

            // Toute feuille doit porter au moins une permission, sans quoi elle
            // serait relue comme une table. Accepts() l'a deja garanti.
            if (IsReadable(attributes.permissions)) {
                entry |= READ;
            }
            if (IsWritable(attributes.permissions)) {
                entry |= WRITE;
            }
            if (IsExecutable(attributes.permissions)) {
                entry |= EXECUTE;
            }

            if (attributes.privilege == Privilege::User) {
                entry |= USER;
            }
            if (attributes.global) {
                entry |= GLOBAL;
            }

            // Le type de memoire n'a pas d'encodage : il decoule du plan
            // d'adressage physique. Rien a poser ici.
            return entry;
        }

        static aura::kernel::memory::MemoryAttributes AttributesOf(Entry entry, unsigned) {
            using namespace aura::kernel::memory;

            MemoryAttributes attributes{};

            const bool writable   = (entry & WRITE) != 0;
            const bool executable = (entry & EXECUTE) != 0;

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

            // Faute d'encodage, le type ne peut pas etre relu depuis l'entree.
            attributes.type = MemoryType::Normal;
            return attributes;
        }

        static void InvalidatePage(aura::kernel::memory::VirtualAddress address) {
            asm volatile("sfence.vma %0, zero" : : "r"(address.Value()) : "memory");
        }

        static void Barrier() {
            asm volatile("fence w, w" : : : "memory");
        }
    };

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
            const std::uint64_t satp = RISCV_READ_CSR("satp");
            return aura::kernel::memory::PageTableRoot{
                aura::kernel::memory::PhysicalAddress{(satp & SATP_PPN_MASK) << 12}, 0};
        }

        /// Nom du format de traduction bati dans cette image.
        static constexpr const char* ModeName() { return PagingFormat::MODE_NAME; }

        static void Activate(aura::kernel::memory::PageTableRoot root) {
            RISCV_WRITE_CSR("satp",
                            MakeSatp(PagingFormat::SATP_MODE, root.physical.Value()));
            InvalidateAll();

            // Le champ MODE de `satp` est WARL : une valeur que le processeur
            // ignore n'est pas refusee, elle est **ecartee en silence**. La
            // traduction resterait alors desactivee, et le noyau — identite
            // oblige — continuerait de tourner comme si de rien n'etait, jusqu'a
            // la premiere page qui ne serait pas a son adresse physique.
            //
            // Une relecture coute un acces CSR, a l'activation seulement.
            const std::uint64_t effectif =
                RISCV_READ_CSR("satp") & (0xFull << SATP_MODE_SHIFT);
            if (effectif != PagingFormat::SATP_MODE) {
                aura::kernel::Panic("Le processeur n'accepte pas le format de traduction %s.",
                              PagingFormat::MODE_NAME);
            }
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
            asm volatile("sfence.vma zero, zero" : : : "memory");
        }

        static void Barrier() { PagingFormat::Barrier(); }

        static aura::kernel::memory::MemoryStatus PrepareTranslation() {
            // Rien a programmer : satp porte a lui seul le mode de traduction et
            // la racine, et il n'est ecrit qu'a l'activation. Le type de memoire
            // n'etant pas encode dans les entrees, il n'y a pas non plus
            // d'equivalent de MAIR a preparer.
            return {};
        }

        static aura::kernel::memory::PageFault DecodeFault(const HAL::Interrupt::Frame& frame) {
            using namespace aura::kernel::memory;

            PageFault fault{};
            // stval porte l'adresse fautive, transmise par le repartiteur.
            fault.address     = VirtualAddress{frame.fault_address};
            fault.instruction = frame.instruction;

            // SPSS : le bit SPP de sstatus vaut 0 si la trappe vient du mode
            // utilisateur. Le repartiteur a range sstatus dans `flags`.
            fault.user = (frame.flags & SSTATUS_SPP) == 0;

            switch (CauseCode(frame.error_code)) {
            case EXCEPTION_INSTRUCTION_PAGE_FAULT:
                fault.access = AccessType::Execute;
                break;
            case EXCEPTION_STORE_PAGE_FAULT:
                fault.access = AccessType::Write;
                break;
            default:
                fault.access = AccessType::Read;
                break;
            }

            // Contrairement aux deux autres architectures, scause ne distingue
            // pas l'absence de traduction d'un refus de droits : la cause vaut
            // « faute de page » dans les deux cas. La seule facon de trancher est
            // de consulter les tables — ce qui est exact, la faute venant d'etre
            // prise et l'espace d'adressage n'ayant pas pu changer depuis.
            fault.reason = Translate(CurrentRoot(), fault.address).IsSome()
                               ? FaultReason::ProtectionViolation
                               : FaultReason::NotPresent;

            return fault;
        }

        static bool InstallFaultHandler(HAL::Interrupt::Handler handler) {
            static constexpr std::uint64_t CAUSES[] = {
                EXCEPTION_INSTRUCTION_PAGE_FAULT,
                EXCEPTION_LOAD_PAGE_FAULT,
                EXCEPTION_STORE_PAGE_FAULT,
            };

            bool installed = true;
            for (const std::uint64_t cause : CAUSES) {
                installed &= HAL::Interrupt::Register(
                    static_cast<std::uint32_t>(EXCEPTION_VECTOR_BASE + cause), handler);
            }
            return installed;
        }
    };

} // namespace riscv64
