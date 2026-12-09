#pragma once

/**
 * @file paging.hpp
 * @brief Backend de pagination AArch64 : quatre niveaux, granule de 4 Kio[cite: 67].
 *
 * ## Particularités du format
 *
 * - Le bit 1 distingue table et bloc, mais son sens *s'inverse* au dernier
 *   niveau : à 1 il désigne une table aux niveaux 0 à 2, et une page au
 *   niveau 3[cite: 67]. Une entrée de niveau 3 avec ce bit à zéro est invalide[cite: 67].
 * - Les permissions ne sont pas des bits indépendants mais un champ AP de deux
 *   bits, qui code simultanément les droits du noyau et ceux de l'utilisateur[cite: 67].
 *   Il n'y a pas d'encodage pour l'écriture seule[cite: 67].
 * - L'interdiction d'exécution est double : PXN pour le noyau, UXN pour
 *   l'utilisateur[cite: 67]. Une page de code noyau doit poser UXN, faute de quoi
 *   l'utilisateur pourrait l'exécuter[cite: 67].
 * - Le type de mémoire n'est pas dans l'entrée : elle ne porte qu'un index de
 *   trois bits vers l'un des huit octets de MAIR_EL1[cite: 67].
 * - Le drapeau d'accès (AF) doit être posé : sans lui, le premier accès lève une
 *   faute que ce noyau ne sait pas encore traiter[cite: 67].
 */

#include <cstdint>

#include "arch/aarch64/arch_registers.hpp"
#include "hal/interrupt.hpp"
#include "memory/core/memory_attributes.hpp"
#include "memory/vmm/page_table.hpp"
#include "memory/vmm/page_table_walker.hpp"

namespace aarch64 {

    struct PagingFormat {
        using Entry = std::uint64_t;

        static constexpr unsigned LEVELS = 4;

        static constexpr Entry VALID = 1ull << 0;
        /// Aux niveaux 0..2 : table. Au niveau 3 : page. Voir la note ci-dessus[cite: 67].
        static constexpr Entry TABLE_OR_PAGE = 1ull << 1;
        static constexpr unsigned ATTR_INDEX_SHIFT = 2;

        static constexpr Entry ACCESS_FLAG   = 1ull << 10;
        static constexpr Entry NOT_GLOBAL    = 1ull << 11;
        static constexpr Entry PRIVILEGED_XN = 1ull << 53;
        static constexpr Entry USER_XN       = 1ull << 54;

        static constexpr Entry SHAREABLE_INNER = 3ull << 8;

        // Champ AP, bits 6-7. Il code d'un coup les droits des deux niveaux[cite: 67].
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
                // Au dernier niveau, le bit doit être armé pour que l'entrée
                // désigne une page ; sinon elle est simplement invalide[cite: 67].
                return (entry & TABLE_OR_PAGE) != 0;
            }
            return (entry & TABLE_OR_PAGE) == 0;
        }

        /// Blocs de 2 Mio au niveau 2, de 1 Gio au niveau 1[cite: 67].
        static constexpr bool SupportsLeafAt(unsigned level) {
            return level == 1 || level == 2;
        }

        static constexpr kernel::memory::PhysicalAddress AddressOf(Entry entry, unsigned) {
            return kernel::memory::PhysicalAddress{entry & ADDRESS_MASK};
        }

        static constexpr Entry MakeTable(kernel::memory::PhysicalAddress physical) {
            // Un descripteur de table ne porte aucune permission : les
            // restrictions sont entièrement décidées par la feuille[cite: 67].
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
                       : ((attributes.type == MemoryType::WriteCombining ||
                           !IsCacheable(attributes.type))
                              ? MAIR_INDEX_NORMAL_NC
                              : MAIR_INDEX_NORMAL_WB);
            entry |= attribute_index << ATTR_INDEX_SHIFT;

            // La mémoire de périphérique est par nature non partageable ; la
            // mémoire normale doit être « inner shareable » pour rester cohérente
            // entre les cœurs[cite: 67].
            if (!device) {
                entry |= SHAREABLE_INNER;
            }

            const bool writable = IsWritable(attributes.permissions);
            const bool user     = attributes.privilege == Privilege::User;

            if (user) {
                entry |= writable ? AP_ALL_RW : AP_ALL_RO;
                // Marquée par ASID : invalidée lors d'un changement d'espace[cite: 67].
                entry |= NOT_GLOBAL;
            } else {
                entry |= writable ? AP_KERNEL_RW : AP_KERNEL_RO;
            }

            // Les deux interdictions sont indépendantes. Une page de code noyau
            // doit rester interdite à l'utilisateur, et réciproquement[cite: 67].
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
            // TLBI prend un numéro de page, non une adresse[cite: 67].
            const std::uint64_t page = address.Value() >> kernel::memory::Page::SHIFT;
            asm volatile(
                "dsb ishst        \n"
                "tlbi vaae1is, %0 \n"
                "dsb ish          \n"
                "isb              \n"
                : : "r"(page) : "memory");
        }

        static void Barrier() {
            // Les écritures de tables doivent être achevées avant que le
            // matériel ne les relise : sur ARM, rien ne le garantit sans DSB[cite: 67].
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
            // Les deux registres reçoivent la même racine : TTBR0 couvre la
            // moitié basse, TTBR1 la moitié haute. Tant que le noyau vit dans la
            // moitié basse, laisser TTBR1 pendant ferait fauter le moindre accès
            // à une adresse haute au lieu de le refuser proprement[cite: 67].
            AARCH64_WRITE_SYSREG("ttbr0_el1", root.physical.Value());
            AARCH64_WRITE_SYSREG("ttbr1_el1", root.physical.Value());

            // Écrire la racine ne suffit pas : contrairement au x86 où la
            // pagination est déjà active, et au RISC-V où satp porte le mode,
            // ARM exige d'armer séparément le bit M de SCTLR_EL1[cite: 67]. C'est cette
            // écriture qui met la traduction en service[cite: 67].
            std::uint64_t control = AARCH64_READ_SYSREG("sctlr_el1");
            control |= SCTLR_M | SCTLR_C | SCTLR_I;
            AARCH64_WRITE_SYSREG("sctlr_el1", control);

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

        /**
         * @brief Champ IPS du TCR, déduit de ce que le processeur annonce[cite: 67].
         *
         * IPS borne la **sortie** de la traduction : une entrée de table qui
         * désignerait une adresse physique au-delà produit une « faute de
         * taille d'adresse », et non une faute de page ordinaire[cite: 67]. Le piège est
         * qu'elle ne se manifeste qu'au premier accès à une adresse haute —
         * une machine dont toute la RAM tient sous la limite fonctionne
         * parfaitement jusqu'à ce qu'on projette un registre de périphérique
         * plus haut[cite: 67]. C'est exactement ce qui est arrivé en voulant projeter la
         * fenêtre de configuration PCI de la machine `virt`, à 256 Gio[cite: 67].
         *
         * La valeur ne peut donc pas être écrite en dur : elle se lit dans
         * `ID_AA64MMFR0_EL1.PARange`, qui emploie le même encodage que IPS[cite: 67].
         *
         * | Code | Bits | | Code | Bits |
         * | ---- | ---- | | ---- | ---- |
         * | 0    | 32   | | 4    | 44   |
         * | 1    | 36   | | 5    | 48   |
         * | 2    | 40   | | 6    | 52   |
         * | 3    | 42   | | 7    | 56   |
         *
         * Le résultat est plafonné à 48 bits : au-delà, le format des entrées
         * change — les bits hauts de l'adresse physique émigrent dans des bits
         * que ce backend n'écrit pas — et annoncer une capacité qu'on ne sait
         * pas encoder produirait des traductions silencieusement fausses[cite: 67].
         */
        [[nodiscard]] static std::uint64_t PhysicalAddressSize() {
            /// Plus grand encodage dont ce backend sait écrire les entrées (48 bits)[cite: 67].
            constexpr std::uint64_t MAXIMUM_SUPPORTED = 5;

            const std::uint64_t mmfr0 = AARCH64_READ_SYSREG("id_aa64mmfr0_el1");
            const std::uint64_t range = mmfr0 & 0xFull;
            return (range > MAXIMUM_SUPPORTED) ? MAXIMUM_SUPPORTED : range;
        }

        static kernel::memory::MemoryStatus PrepareTranslation() {
            using namespace kernel::memory;

            // MAIR décrit les types de mémoire ; les entrées de table n'en
            // portent qu'un index de trois bits[cite: 67]. Sans lui, cet index désignerait
            // n'importe quoi[cite: 67].
            AARCH64_WRITE_SYSREG("mair_el1", MAIR_VALUE);

            // TCR fixe la taille de l'espace virtuel, la granularité et la
            // politique de cache des tables elles-mêmes[cite: 67].
            constexpr std::uint64_t ADDRESS_SIZE = 64 - VirtualAddress::BITS;
            const std::uint64_t tcr =
                (ADDRESS_SIZE << TCR_T0SZ_SHIFT) | (ADDRESS_SIZE << TCR_T1SZ_SHIFT) |
                TCR_TG0_4K | TCR_TG1_4K |
                TCR_IRGN0_WBWA | TCR_ORGN0_WBWA | TCR_SH0_INNER |
                TCR_IRGN1_WBWA | TCR_ORGN1_WBWA | TCR_SH1_INNER |
                (PhysicalAddressSize() << TCR_IPS_SHIFT);
            AARCH64_WRITE_SYSREG("tcr_el1", tcr);

            return {};
        }

        /// Classes d'exception d'ESR_EL1 correspondant à une faute de traduction[cite: 67].
        static constexpr std::uint64_t EC_INSTRUCTION_LOWER = 0x20;
        static constexpr std::uint64_t EC_INSTRUCTION_SAME  = 0x21;
        static constexpr std::uint64_t EC_DATA_LOWER        = 0x24;
        static constexpr std::uint64_t EC_DATA_SAME         = 0x25;

        static kernel::memory::PageFault DecodeFault(const HAL::Interrupt::Frame& frame) {
            using namespace kernel::memory;

            PageFault fault{};
            fault.address     = VirtualAddress{frame.fault_address};
            fault.instruction = frame.instruction;

            const std::uint64_t syndrome = frame.error_code;  // ESR_EL1
            const std::uint64_t exception_class = EsrExceptionClass(syndrome);

            // Les classes « lower » désignent une faute venue d'EL0[cite: 67].
            fault.user = (exception_class == EC_INSTRUCTION_LOWER) ||
                         (exception_class == EC_DATA_LOWER);

            if (exception_class == EC_INSTRUCTION_LOWER ||
                exception_class == EC_INSTRUCTION_SAME) {
                fault.access = AccessType::Execute;
            } else {
                // Bit WnR du syndrome : 1 pour une écriture[cite: 67].
                fault.access = ((syndrome & (1ull << 6)) != 0) ? AccessType::Write
                                                               : AccessType::Read;
            }

            // DFSC, bits 0 à 5 : 0b0001xx est une faute de traduction, 0b0011xx
            // une faute de permission[cite: 67]. Les deux se distinguent au bit 4[cite: 67].
            const std::uint64_t status = syndrome & 0x3F;
            const std::uint64_t family = status >> 2;

            if (family == 0b0001) {
                fault.reason = FaultReason::NotPresent;
            } else if (family == 0b0011) {
                fault.reason = FaultReason::ProtectionViolation;
            } else if (family == 0b0000) {
                // Faute d'adressage : l'adresse sort de l'espace traduisible[cite: 67].
                fault.reason = FaultReason::MalformedEntry;
            } else {
                fault.reason = FaultReason::Unknown;
            }

            return fault;
        }

        static bool InstallFaultHandler(HAL::Interrupt::Handler handler) {
            // Le répartiteur AArch64 indexe les exceptions synchrones par leur
            // classe, décalée au-delà des INTID du GIC[cite: 67].
            static constexpr std::uint64_t CLASSES[] = {
                EC_INSTRUCTION_LOWER, EC_INSTRUCTION_SAME,
                EC_DATA_LOWER, EC_DATA_SAME,
            };

            bool installed = true;
            for (const std::uint64_t exception_class : CLASSES) {
                installed &= HAL::Interrupt::Register(
                    static_cast<std::uint32_t>(EXCEPTION_VECTOR_BASE + exception_class),
                    handler);
            }
            return installed;
        }
    };

} // namespace aarch64