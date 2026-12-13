#include "acpi.hpp"

#include "hal/boot_info.hpp"
#include "hal/cpu.hpp"
#include "hal/io.hpp"
#include "hal/pci.hpp"
#include "kernel/console.hpp"

namespace x86_64::Acpi {

namespace {

    /// Adresse des registres du Local APIC en l'absence de redéfinition.
    constexpr std::uint64_t DEFAULT_LOCAL_APIC = 0xFEE0'0000;
    std::uint64_t g_local_apic = DEFAULT_LOCAL_APIC;

    /**
     * @brief Pointeur racine, tel que le chargeur Multiboot2 le recopie.
     *
     * Les vingt premiers octets sont ceux de l'ACPI 1.0 ; la révision 2 et
     * au-delà ajoutent la seconde moitié, dont le XSDT sur 64 bits.
     */
    struct [[gnu::packed]] Rsdp {
        char          signature[8];       ///< "RSD PTR "
        std::uint8_t  checksum;           ///< Somme des 20 premiers octets, nulle
        char          oem_id[6];
        std::uint8_t  revision;           ///< 0 pour l'ACPI 1.0, 2 au-delà
        std::uint32_t rsdt_address;
        // --- ACPI 2.0 et suivantes ---
        std::uint32_t length;
        std::uint64_t xsdt_address;
        std::uint8_t  extended_checksum;  ///< Somme des `length` octets, nulle
        std::uint8_t  reserved[3];
    };

    /// En-tête commun à toutes les tables ACPI.
    struct [[gnu::packed]] TableHeader {
        char          signature[4];
        std::uint32_t length;
        std::uint8_t  revision;
        std::uint8_t  checksum;
        char          oem_id[6];
        char          oem_table_id[8];
        std::uint32_t oem_revision;
        std::uint32_t creator_id;
        std::uint32_t creator_revision;
    };

    /// MADT : en-tête commun, puis une suite d'enregistrements de types variés.
    struct [[gnu::packed]] Madt {
        TableHeader   header;
        std::uint32_t local_apic_address;
        std::uint32_t flags;
    };

    /// En-tête de chaque enregistrement de la MADT.
    struct [[gnu::packed]] MadtEntry {
        std::uint8_t type;
        std::uint8_t length;
    };

    /**
     * @brief SRAT : « System Resource Affinity Table ».
     *
     * Elle indique quel processeur et quelle plage de RAM appartiennent à quel
     * domaine de proximité. C'est la seule source de topologie NUMA sur x86_64.
     */
    struct [[gnu::packed]] Srat {
        TableHeader   header;
        std::uint32_t reserved1;
        std::uint64_t reserved2;
    };

    constexpr std::uint8_t SRAT_PROCESSOR_APIC   = 0;
    constexpr std::uint8_t SRAT_MEMORY           = 1;
    constexpr std::uint8_t SRAT_PROCESSOR_X2APIC = 2;

    /// Le domaine d'un processeur est découpé en quatre octets non contigus,
    /// héritage d'une révision où il n'en comptait qu'un.
    struct [[gnu::packed]] SratProcessorApic {
        MadtEntry     entry;
        std::uint8_t  domain_low;        ///< Bits 0..7 du domaine
        std::uint8_t  apic_id;
        std::uint32_t flags;             ///< Bit 0 : entrée valide
        std::uint8_t  sapic_eid;
        std::uint8_t  domain_high[3];    ///< Bits 8..31 du domaine
        std::uint32_t clock_domain;
    };

    struct [[gnu::packed]] SratMemory {
        MadtEntry     entry;
        std::uint32_t domain;
        std::uint16_t reserved1;
        std::uint32_t base_low;
        std::uint32_t base_high;
        std::uint32_t length_low;
        std::uint32_t length_high;
        std::uint32_t reserved2;
        std::uint32_t flags;             ///< Bit 0 : plage activée
        std::uint64_t reserved3;
    };

    struct [[gnu::packed]] SratProcessorX2Apic {
        MadtEntry     entry;
        std::uint16_t reserved1;
        std::uint32_t domain;
        std::uint32_t x2apic_id;
        std::uint32_t flags;
        std::uint32_t clock_domain;
        std::uint32_t reserved2;
    };

    /// SLIT : matrice des distances entre domaines, une ligne par domaine.
    struct [[gnu::packed]] Slit {
        TableHeader   header;
        std::uint64_t domain_count;
        std::uint8_t  distances[1];
    };

    /// Bit 0 des drapeaux SRAT : l'entrée est prise en compte.
    constexpr std::uint32_t SRAT_ENABLED = 1u << 0;

    /**
     * @brief MCFG : fenêtres de configuration étendue du PCI Express.
     *
     * Les ports 0xCF8 / 0xCFC n'atteignent que les 256 premiers octets de
     * l'espace de configuration d'une fonction. Le PCIe en compte 4096, et
     * c'est là que vivent ses capacités étendues — dont celles que l'IOMMU
     * voudra lire. Seule cette table dit où la fenêtre est projetée.
     */
    struct [[gnu::packed]] McfgAllocation {
        std::uint64_t address;     ///< Adresse physique du début de la fenêtre
        std::uint16_t segment;     ///< Domaine PCI
        std::uint8_t  bus_start;
        std::uint8_t  bus_end;
        std::uint32_t reserved;
    };

    struct [[gnu::packed]] Mcfg {
        TableHeader   header;
        std::uint64_t reserved;
        /// Suivie de (length - 44) / 16 allocations.
    };

    // ------------------------------------------------------------------------
    // DMAR (Intel) et IVRS (AMD)
    // ------------------------------------------------------------------------
    /**
     * @brief DMAR : « DMA Remapping Reporting ».
     *
     * Elle décrit les unités de remappage d'Intel et, pour chacune, les
     * périphériques qu'elle couvre. `width` est la largeur d'adresse physique
     * de l'hôte, moins un — une valeur de 38 signifie 39 bits, ce qui décide du
     * nombre de niveaux des tables de traduction.
     */
    struct [[gnu::packed]] Dmar {
        TableHeader  header;
        std::uint8_t width;
        std::uint8_t flags;       ///< Bit 0 : remappage des interruptions
        std::uint8_t reserved[10];
    };

    /// En-tête de chaque structure de remappage, à la suite de la DMAR.
    struct [[gnu::packed]] DmarEntry {
        std::uint16_t type;
        std::uint16_t length;
    };

    constexpr std::uint16_t DMAR_HARDWARE_UNIT   = 0;
    constexpr std::uint16_t DMAR_RESERVED_MEMORY = 1;

    /// Bit 0 des drapeaux d'une DRHD : l'unité couvre tout le segment.
    constexpr std::uint8_t DRHD_INCLUDE_ALL = 1u << 0;
    /// Bit 0 des drapeaux de la DMAR : remappage des interruptions disponible.
    constexpr std::uint8_t DMAR_INTERRUPT_REMAP = 1u << 0;

    struct [[gnu::packed]] Drhd {
        DmarEntry     entry;
        std::uint8_t  flags;
        std::uint8_t  size;
        std::uint16_t segment;
        std::uint64_t address;
        /// Suivie d'une liste de portées de périphériques.
    };

    /// En-tête d'une portée, suivie de `(length - 6) / 2` couples (dev, fonction).
    struct [[gnu::packed]] ScopeHeader {
        std::uint8_t type;
        std::uint8_t length;
        std::uint8_t flags;
        std::uint8_t reserved;
        std::uint8_t enumeration_id;
        std::uint8_t start_bus;
    };

    /**
     * @brief IVRS : « I/O Virtualization Reporting Structure ».
     *
     * L'équivalent AMD de la DMAR. Son champ IVinfo porte notamment la largeur
     * d'adresse physique que l'unité sait émettre.
     */
    struct [[gnu::packed]] Ivrs {
        TableHeader   header;
        std::uint32_t info;        ///< Bits 14:8 : largeur d'adresse physique
        std::uint64_t reserved;
    };

    /**
     * @brief IVHD : une unité AMD-Vi.
     *
     * Trois types coexistent — 0x10, 0x11 et 0x40 — qui diffèrent par la taille
     * de leur en-tête et la richesse de leurs champs. Les trois partagent les
     * vingt-quatre premiers octets, seuls nécessaires ici.
     */
    struct [[gnu::packed]] Ivhd {
        std::uint8_t  type;
        std::uint8_t  flags;
        std::uint16_t length;
        std::uint16_t device_id;            ///< BDF de l'unité elle-même
        std::uint16_t capability_offset;
        std::uint64_t address;              ///< Adresse physique des registres
        std::uint16_t segment;
        std::uint16_t info;
    };

    constexpr std::uint8_t IVHD_TYPE_10 = 0x10;
    constexpr std::uint8_t IVHD_TYPE_11 = 0x11;
    constexpr std::uint8_t IVHD_TYPE_40 = 0x40;

    RemappingUnit g_units[MAX_REMAPPING_UNITS]{};
    std::size_t   g_unit_count = 0;
    bool          g_interrupt_remap = false;

    AmdRemappingUnit g_amd_units[MAX_REMAPPING_UNITS]{};
    std::size_t      g_amd_count = 0;

    constexpr std::uint8_t MADT_LOCAL_APIC          = 0;
    constexpr std::uint8_t MADT_IO_APIC             = 1;
    constexpr std::uint8_t MADT_SOURCE_OVERRIDE     = 2;
    constexpr std::uint8_t MADT_LOCAL_APIC_OVERRIDE = 5;
    constexpr std::uint8_t MADT_LOCAL_X2APIC        = 9;

    /// Routeur d'interruptions de périphériques : adresse et tranche couverte.
    struct [[gnu::packed]] IoApicEntry {
        MadtEntry     entry;
        std::uint8_t  id;
        std::uint8_t  reserved;
        std::uint32_t address;
        std::uint32_t gsi_base;
    };

    /**
     * @brief Redirection d'une ligne héritée du PC/AT.
     *
     * Le firmware s'en sert pour indiquer qu'une IRQ ISA n'arrive pas là où son
     * numéro le laisserait croire, et sous quelle électricité. Le cas le plus
     * fréquent est l'IRQ 0 de l'horloge, déplacée sur la ligne globale 2.
     */
    struct [[gnu::packed]] SourceOverrideEntry {
        MadtEntry     entry;
        std::uint8_t  bus;       ///< Toujours 0 : le bus ISA
        std::uint8_t  source;    ///< Numéro de l'IRQ héritée
        std::uint32_t gsi;       ///< Numéro global effectif
        std::uint16_t flags;     ///< Polarité (bits 0..1) et déclenchement (bits 2..3)
    };

    /// Bits 0..1 des drapeaux : polarité. 0 = conforme au bus, 3 = actif bas.
    constexpr std::uint16_t FLAG_POLARITY_MASK = 0x3;
    constexpr std::uint16_t FLAG_ACTIVE_LOW    = 0x3;
    /// Bits 2..3 : déclenchement. 0 = conforme au bus, 3 = par niveau.
    constexpr std::uint16_t FLAG_TRIGGER_MASK  = 0xC;
    constexpr std::uint16_t FLAG_LEVEL         = 0xC;

    /// Table HPET : son unique intérêt ici est l'adresse du bloc de registres.
    struct [[gnu::packed]] Hpet {
        TableHeader   header;
        std::uint32_t event_timer_block_id;
        std::uint8_t  address_space_id;      ///< 0 = mémoire projetée, 1 = espace d'E/S
        std::uint8_t  register_bit_width;
        std::uint8_t  register_bit_offset;
        std::uint8_t  reserved;
        std::uint64_t address;
        std::uint8_t  hpet_number;
        std::uint16_t minimum_tick;
        std::uint8_t  page_protection;
    };

    /// Nombre maximal de redirections retenues : il y a seize IRQ héritées.
    constexpr std::size_t MAX_OVERRIDES = 16;
    IoApicDescription     g_io_apics[MAX_IO_APICS];
    std::size_t           g_io_apic_count = 0;

    SourceOverrideEntry   g_overrides[MAX_OVERRIDES];
    std::size_t           g_override_count = 0;

    std::uint64_t         g_hpet_address = 0;

    /// Ce que la FADT dit de l'arret et du redemarrage. Les adresses sont des
    /// ports d'E/S ; une FADT qui les place en MMIO n'est pas exploitee ici.
    struct PowerFadt {
        std::uint16_t pm1a_cnt = 0;
        std::uint16_t pm1b_cnt = 0;
        std::uint8_t  pm1_cnt_len = 0;
        std::uint32_t smi_cmd = 0;
        std::uint8_t  acpi_enable = 0;
        bool          reset_valid = false;
        std::uint8_t  reset_space = 0;
        std::uint64_t reset_address = 0;
        std::uint8_t  reset_value = 0;
        bool          has_s5 = false;
        std::uint8_t  s5a = 5;
        std::uint8_t  s5b = 5;
    };
    PowerFadt g_power;

    [[nodiscard]] constexpr std::uint16_t ReadLe16(const std::uint8_t* source) {
        return static_cast<std::uint16_t>(
            static_cast<std::uint16_t>(source[0]) |
            (static_cast<std::uint16_t>(source[1]) << 8));
    }

    [[nodiscard]] constexpr std::uint32_t ReadLe32(const std::uint8_t* source) {
        std::uint32_t value = 0;
        for (unsigned index = 0; index < 4; ++index) {
            value |= static_cast<std::uint32_t>(source[index]) << (index * 8u);
        }
        return value;
    }

    [[nodiscard]] constexpr std::uint64_t ReadLe64(const std::uint8_t* source) {
        std::uint64_t value = 0;
        for (unsigned index = 0; index < 8; ++index) {
            value |= static_cast<std::uint64_t>(source[index]) << (index * 8u);
        }
        return value;
    }

    struct [[gnu::packed]] LocalApicEntry {
        MadtEntry     entry;
        std::uint8_t  acpi_processor_id;
        std::uint8_t  apic_id;
        std::uint32_t flags;
    };

    struct [[gnu::packed]] LocalApicOverrideEntry {
        MadtEntry     entry;
        std::uint16_t reserved;
        std::uint64_t address;
    };

    struct [[gnu::packed]] LocalX2ApicEntry {
        MadtEntry     entry;
        std::uint16_t reserved;
        std::uint32_t x2apic_id;
        std::uint32_t flags;
        std::uint32_t acpi_processor_uid;
    };

    /// Bit 0 : le cœur est utilisable en l'état.
    constexpr std::uint32_t LOCAL_APIC_ENABLED = 1u << 0;
    /// Bit 1 : le cœur est absent mais pourra être branché à chaud.
    constexpr std::uint32_t LOCAL_APIC_ONLINE_CAPABLE = 1u << 1;

    /**
     * @brief Vérifier une somme de contrôle ACPI : le total des octets, tronqué
     *        à huit bits, doit être nul.
     */
    bool ChecksumValid(const void* table, std::uint32_t length) {
        const auto*  bytes = static_cast<const std::uint8_t*>(table);
        std::uint8_t total = 0;

        for (std::uint32_t index = 0; index < length; ++index) {
            total = static_cast<std::uint8_t>(total + bytes[index]);
        }

        return total == 0;
    }

    bool SignatureIs(const char (&signature)[4], const char* expected) {
        for (int index = 0; index < 4; ++index) {
            if (signature[index] != expected[index]) {
                return false;
            }
        }
        return true;
    }

    /**
     * @brief Lire un pointeur de table dans un RSDT (mots de 32 bits) ou un XSDT
     *        (mots de 64 bits).
     *
     * Le tableau qui suit l'en-tête n'est aligné sur rien : la lecture se fait
     * donc octet par octet, comme pour le Device Tree — mais en petit-boutiste.
     */
    std::uint64_t ReadPointer(const std::uint8_t* source, bool extended) {
        std::uint64_t value = 0;

        for (int index = 0; index < (extended ? 8 : 4); ++index) {
            value |= static_cast<std::uint64_t>(source[index]) << (index * 8);
        }

        return value;
    }

    /// Parcourir les enregistrements de la MADT et publier chaque cœur trouvé.
    void ParseMadt(const Madt* madt) {
        g_local_apic = madt->local_apic_address;

        const auto* cursor = reinterpret_cast<const std::uint8_t*>(madt) + sizeof(Madt);
        const auto* end    = reinterpret_cast<const std::uint8_t*>(madt) + madt->header.length;

        while (cursor + sizeof(MadtEntry) <= end) {
            const auto* entry = reinterpret_cast<const MadtEntry*>(cursor);

            // Une longueur nulle ferait tourner la boucle indéfiniment : c'est le
            // signe d'une table corrompue, et il n'y a rien à en tirer de plus.
            if (entry->length < sizeof(MadtEntry) || cursor + entry->length > end) {
                return;
            }

            switch (entry->type) {
            case MADT_LOCAL_APIC: {
                const auto* local = reinterpret_cast<const LocalApicEntry*>(cursor);
                const bool  usable =
                    (local->flags & (LOCAL_APIC_ENABLED | LOCAL_APIC_ONLINE_CAPABLE)) != 0;

                HAL::detail::AddProcessor(local->apic_id, usable);
                break;
            }

            case MADT_LOCAL_X2APIC: {
                // Au-delà de 255 cœurs, l'APIC ID ne tient plus sur un octet et
                // le firmware décrit le cœur par cet enregistrement à la place.
                const auto* local = reinterpret_cast<const LocalX2ApicEntry*>(cursor);
                const bool  usable =
                    (local->flags & (LOCAL_APIC_ENABLED | LOCAL_APIC_ONLINE_CAPABLE)) != 0;

                HAL::detail::AddProcessor(local->x2apic_id, usable);
                break;
            }

            case MADT_LOCAL_APIC_OVERRIDE: {
                const auto* override_entry =
                    reinterpret_cast<const LocalApicOverrideEntry*>(cursor);
                g_local_apic = override_entry->address;
                break;
            }

            case MADT_IO_APIC: {
                if (g_io_apic_count >= MAX_IO_APICS) {
                    break;
                }
                const auto* io = reinterpret_cast<const IoApicEntry*>(cursor);

                g_io_apics[g_io_apic_count] = IoApicDescription{
                    .address  = io->address,
                    .gsi_base = io->gsi_base,
                    .id       = io->id,
                };
                ++g_io_apic_count;
                break;
            }

            case MADT_SOURCE_OVERRIDE: {
                if (g_override_count >= MAX_OVERRIDES) {
                    break;
                }
                g_overrides[g_override_count] =
                    *reinterpret_cast<const SourceOverrideEntry*>(cursor);
                ++g_override_count;
                break;
            }

            default:
                // NMI locales, sources NMI : sans objet ici.
                break;
            }

            cursor += entry->length;
        }
    }

    /// Parcourir la SRAT et publier les affinités qu'elle déclare.
    void ParseSrat(const Srat* srat) {
        const auto* cursor = reinterpret_cast<const std::uint8_t*>(srat) + sizeof(Srat);
        const auto* end    = reinterpret_cast<const std::uint8_t*>(srat) + srat->header.length;

        while (cursor + sizeof(MadtEntry) <= end) {
            const auto* entry = reinterpret_cast<const MadtEntry*>(cursor);
            if (entry->length < sizeof(MadtEntry) || cursor + entry->length > end) {
                return;
            }

            switch (entry->type) {
            case SRAT_PROCESSOR_APIC: {
                const auto* processor = reinterpret_cast<const SratProcessorApic*>(cursor);
                if ((processor->flags & SRAT_ENABLED) != 0) {
                    const std::uint32_t domain =
                        static_cast<std::uint32_t>(processor->domain_low) |
                        (static_cast<std::uint32_t>(processor->domain_high[0]) << 8) |
                        (static_cast<std::uint32_t>(processor->domain_high[1]) << 16) |
                        (static_cast<std::uint32_t>(processor->domain_high[2]) << 24);
                    HAL::detail::SetProcessorNode(processor->apic_id, domain);
                }
                break;
            }

            case SRAT_PROCESSOR_X2APIC: {
                const auto* processor = reinterpret_cast<const SratProcessorX2Apic*>(cursor);
                if ((processor->flags & SRAT_ENABLED) != 0) {
                    HAL::detail::SetProcessorNode(processor->x2apic_id, processor->domain);
                }
                break;
            }

            case SRAT_MEMORY: {
                const auto* memory = reinterpret_cast<const SratMemory*>(cursor);
                const std::uint64_t base =
                    (static_cast<std::uint64_t>(memory->base_high) << 32) | memory->base_low;
                const std::uint64_t length =
                    (static_cast<std::uint64_t>(memory->length_high) << 32) |
                    memory->length_low;

                HAL::detail::AddMemoryAffinity(base, length, memory->domain,
                                               (memory->flags & SRAT_ENABLED) != 0);
                break;
            }

            default:
                break;
            }

            cursor += entry->length;
        }
    }

    /// Lire la matrice des distances, si le firmware la fournit.
    void ParseSlit(const Slit* slit) {
        const std::uint64_t count = slit->domain_count;
        if (count == 0 || count > HAL::MAX_NUMA_NODES) {
            return;
        }

        // La matrice doit tenir dans la table : une SLIT tronquée ferait lire
        // au-delà, et les distances sont trop peu critiques pour ce risque.
        const std::uint64_t needed = sizeof(TableHeader) + sizeof(std::uint64_t) +
                                     count * count;
        if (slit->header.length < needed) {
            return;
        }

        HAL::detail::SetNumaDistances(slit->distances, static_cast<std::size_t>(count));
    }

    /// Chercher une table par sa signature parmi celles listées par le RSDT/XSDT.
    const TableHeader* FindTable(std::uint64_t root_address, bool extended,
                                 const char* signature) {
        if (root_address == 0) {
            return nullptr;
        }

        const auto* root = reinterpret_cast<const TableHeader*>(root_address);
        if (root->length < sizeof(TableHeader) || !ChecksumValid(root, root->length)) {
            return nullptr;
        }

        const std::uint32_t stride  = extended ? 8u : 4u;
        const auto entries = static_cast<std::uint32_t>(
            (root->length - sizeof(TableHeader)) / stride);
        const auto* table = reinterpret_cast<const std::uint8_t*>(root) + sizeof(TableHeader);

        for (std::uint32_t index = 0; index < entries; ++index) {
            const std::uint64_t address = ReadPointer(table + index * stride, extended);
            if (address == 0) {
                continue;
            }

            const auto* header = reinterpret_cast<const TableHeader*>(address);
            if (!SignatureIs(header->signature, signature)) {
                continue;
            }
            if (header->length < sizeof(TableHeader) ||
                !ChecksumValid(header, header->length)) {
                return nullptr;
            }
            return header;
        }

        return nullptr;
    }

    /**
     * @brief Lire la topologie de proximité, si le firmware la décrit.
     *
     * Son absence n'est pas une erreur : une machine à un seul nœud n'a rien à
     * déclarer, et c'est le cas le plus courant.
     */
    void ParseAffinity(std::uint64_t root_address, bool extended) {
        const TableHeader* srat = FindTable(root_address, extended, "SRAT");
        if (srat != nullptr && srat->length >= sizeof(Srat)) {
            ParseSrat(reinterpret_cast<const Srat*>(srat));
        }

        const TableHeader* slit = FindTable(root_address, extended, "SLIT");
        if (slit != nullptr && slit->length >= sizeof(Slit)) {
            ParseSlit(reinterpret_cast<const Slit*>(slit));
        }
    }

    /**
     * @brief Retenir l'adresse du HPET, si le firmware en déclare un.
     *
     * Son absence n'est pas une erreur : le HPET est facultatif, et une machine
     * qui n'en a pas se contente d'une source de temps moins fine.
     */
    void ParseHpet(std::uint64_t root_address, bool extended) {
        const TableHeader* header = FindTable(root_address, extended, "HPET");
        if (header == nullptr || header->length < sizeof(Hpet)) {
            return;
        }

        const auto* hpet = reinterpret_cast<const Hpet*>(header);

        // Le bloc peut en théorie être décrit dans l'espace d'E/S ; aucune
        // machine réelle ne le fait, et le pilote ne sait lire que du MMIO.
        if (hpet->address_space_id != 0) {
            return;
        }

        g_hpet_address = hpet->address;
    }

    /**
     * @brief Retenir les ports PM1 et le registre de reset de la FADT.
     *
     * Le type de sommeil S5 n'est pas dans la FADT : il est declare par
     * l'objet AML `_S5` du DSDT. Sans interpreteur AML, la valeur usuelle 5 est
     * employee — c'est celle de QEMU et de la majorite des firmwares.
     */
    /**
     * @brief Lire l'objet AML `_S5` du DSDT.
     *
     * La FADT ne dit pas quel type de sommeil correspond a S5 : il est declare
     * dans le DSDT sous la forme `Name (_S5, Package (2) { a, b })`. Sans
     * interpreteur AML complet, on repere cette sequence et on lit ses deux
     * entiers. L'absence de `_S5` n'est pas fatale : la valeur usuelle 5 sert de
     * repli.
     */
    void ParseSleepStates(std::uint64_t dsdt_address) {
        if (dsdt_address == 0) {
            return;
        }
        const auto* header = reinterpret_cast<const TableHeader*>(dsdt_address);
        if (!SignatureIs(header->signature, "DSDT") ||
            header->length < sizeof(TableHeader) || header->length > 4u * 1024u * 1024u) {
            return;
        }
        const auto* aml = reinterpret_cast<const std::uint8_t*>(header) +
                          sizeof(TableHeader);
        const std::uint32_t length = header->length - sizeof(TableHeader);
        for (std::uint32_t index = 0; index + 6 < length; ++index) {
            if (aml[index] != '_' || aml[index + 1] != 'S' ||
                aml[index + 2] != '5' || aml[index + 3] != '_') {
                continue;
            }
            const std::uint8_t* cursor = aml + index + 4;
            if (*cursor != 0x12) {  // PackageOp
                continue;
            }
            ++cursor;
            const std::uint8_t lead = *cursor;
            cursor += 1u + (lead >> 6);  // Longueur du paquet.
            ++cursor;                    // Nombre d'elements.
            int first = -1;
            int second = -1;
            if (*cursor == 0x0A) {
                first = cursor[1];
                cursor += 2;
            } else if (*cursor <= 0x09) {
                first = *cursor;
                ++cursor;
            }
            if (*cursor == 0x0A) {
                second = cursor[1];
            } else if (*cursor <= 0x09) {
                second = *cursor;
            }
            if (first >= 0) {
                g_power.has_s5 = true;
                g_power.s5a = static_cast<std::uint8_t>(first);
                g_power.s5b = static_cast<std::uint8_t>(second >= 0 ? second : 0);
            }
            return;
        }
    }

    void ParseFadt(std::uint64_t root_address, bool extended) {
        const TableHeader* header = FindTable(root_address, extended, "FACP");
        if (header == nullptr || header->length < 0x5A) {
            return;
        }

        const auto* table = reinterpret_cast<const std::uint8_t*>(header);
        g_power.pm1a_cnt = ReadLe16(table + 0x40);
        g_power.pm1b_cnt = ReadLe16(table + 0x44);
        g_power.pm1_cnt_len = table[0x59];
        g_power.smi_cmd = ReadLe32(table + 0x30);
        g_power.acpi_enable = table[0x34];

        if (header->length >= 0x81) {
            const std::uint8_t reset_space = table[0x74];
            const std::uint8_t reset_width = table[0x75];
            const std::uint64_t reset_address = ReadLe64(table + 0x78);
            const std::uint8_t reset_value = table[0x80];
            if (reset_address != 0 && reset_width == 8) {
                g_power.reset_valid = true;
                g_power.reset_space = reset_space;
                g_power.reset_address = reset_address;
                g_power.reset_value = reset_value;
            }
        }

        std::uint64_t dsdt = 0;
        if (header->length >= 0x94) {
            dsdt = ReadLe64(table + 0x8C);
        }
        if (dsdt == 0) {
            dsdt = ReadLe32(table + 0x28);
        }
        ParseSleepStates(dsdt);
        aura::kernel::Console::Printf(
            "[ACPI] FADT len=%u PM1a=0x%x PM1b=0x%x S5=%u/%u SMI=0x%x/%u\n",
            static_cast<unsigned>(header->length),
            static_cast<unsigned>(g_power.pm1a_cnt),
            static_cast<unsigned>(g_power.pm1b_cnt),
            static_cast<unsigned>(g_power.s5a),
            static_cast<unsigned>(g_power.s5b),
            static_cast<unsigned>(g_power.smi_cmd),
            static_cast<unsigned>(g_power.acpi_enable));
    }

    /**
     * @brief Déclarer les fenêtres ECAM que le firmware annonce.
     *
     * Son absence n'est pas une erreur : une machine dont le pont hôte est un
     * i440FX n'en a pas, et l'espace de configuration reste atteignable par les
     * ports. C'est le cas de la machine QEMU par défaut.
     */
    void ParseMcfg(std::uint64_t root_address, bool extended) {
        const TableHeader* header = FindTable(root_address, extended, "MCFG");
        if (header == nullptr || header->length < sizeof(Mcfg)) {
            return;
        }

        const auto count = (header->length - sizeof(Mcfg)) / sizeof(McfgAllocation);
        const auto* entry = reinterpret_cast<const McfgAllocation*>(
            reinterpret_cast<const std::uint8_t*>(header) + sizeof(Mcfg));

        for (std::uint32_t index = 0; index < count; ++index) {
            const McfgAllocation& window = entry[index];

            // Chaque bus occupe un mébioctet de fenêtre : c'est le pas imposé
            // par le format, huit bits de périphérique et trois de fonction
            // au-dessus des douze bits de registre.
            const std::uint64_t size =
                (static_cast<std::uint64_t>(window.bus_end) -
                 static_cast<std::uint64_t>(window.bus_start) + 1) << 20;

            (void)HAL::Pci::detail::AddHostBridge(window.address, size, window.segment,
                                                  window.bus_start, window.bus_end);
        }
    }

    /**
     * @brief Lire les portées de périphériques d'une DRHD.
     *
     * Une portée désigne un périphérique par un bus de départ suivi d'un chemin
     * de couples (périphérique, fonction), un par pont traversé. Le chemin de
     * longueur un — le seul que produisent les machines émulées — se réduit à
     * un BDF ordinaire.
     */
    void ParseDeviceScopes(const Drhd* drhd, RemappingUnit& unit) {
        const auto* cursor = reinterpret_cast<const std::uint8_t*>(drhd) + sizeof(Drhd);
        const auto* end    = reinterpret_cast<const std::uint8_t*>(drhd) +
                             drhd->entry.length;

        while (cursor + sizeof(ScopeHeader) <= end &&
               unit.scope_count < MAX_DEVICE_SCOPES) {
            const auto* scope = reinterpret_cast<const ScopeHeader*>(cursor);

            // Une longueur nulle ferait tourner la boucle sans fin sur une table
            // corrompue ; une longueur plus courte que l'en-tête ferait lire
            // au-delà.
            if (scope->length < sizeof(ScopeHeader) ||
                cursor + scope->length > end) {
                return;
            }

            DeviceScope& target   = unit.scopes[unit.scope_count];
            target.kind           = static_cast<ScopeKind>(scope->type);
            target.bus            = scope->start_bus;
            target.enumeration_id = scope->enumeration_id;
            target.depth          =
                static_cast<std::uint8_t>((scope->length - sizeof(ScopeHeader)) / 2);

            if (target.depth >= 1) {
                target.device   = cursor[sizeof(ScopeHeader)];
                target.function = cursor[sizeof(ScopeHeader) + 1];
            }

            ++unit.scope_count;
            cursor += scope->length;
        }
    }

    /**
     * @brief Relever les unités de remappage d'Intel.
     *
     * Son absence n'est pas une erreur : la plupart des machines n'ont pas de
     * VT-d, et QEMU ne l'émule que si on le lui demande.
     */
    void ParseDmar(std::uint64_t root_address, bool extended) {
        const TableHeader* header = FindTable(root_address, extended, "DMAR");
        if (header == nullptr || header->length < sizeof(Dmar)) {
            return;
        }

        const auto* dmar = reinterpret_cast<const Dmar*>(header);
        g_interrupt_remap = (dmar->flags & DMAR_INTERRUPT_REMAP) != 0;

        const auto* cursor = reinterpret_cast<const std::uint8_t*>(header) + sizeof(Dmar);
        const auto* end    = reinterpret_cast<const std::uint8_t*>(header) +
                             header->length;

        while (cursor + sizeof(DmarEntry) <= end) {
            const auto* entry = reinterpret_cast<const DmarEntry*>(cursor);
            if (entry->length < sizeof(DmarEntry) || cursor + entry->length > end) {
                return;
            }

            if (entry->type == DMAR_HARDWARE_UNIT &&
                entry->length >= sizeof(Drhd) &&
                g_unit_count < MAX_REMAPPING_UNITS) {
                const auto* drhd = reinterpret_cast<const Drhd*>(cursor);

                RemappingUnit& unit = g_units[g_unit_count];
                unit             = RemappingUnit{};
                unit.address     = drhd->address;
                unit.segment     = drhd->segment;
                unit.include_all = (drhd->flags & DRHD_INCLUDE_ALL) != 0;

                ParseDeviceScopes(drhd, unit);
                ++g_unit_count;
            }

            cursor += entry->length;
        }
    }

    /// Relever les unités de remappage d'AMD.
    void ParseIvrs(std::uint64_t root_address, bool extended) {
        const TableHeader* header = FindTable(root_address, extended, "IVRS");
        if (header == nullptr || header->length < sizeof(Ivrs)) {
            return;
        }

        const auto* ivrs = reinterpret_cast<const Ivrs*>(header);

        // IVinfo, bits 14:8 : largeur d'adresse physique que l'unité émet.
        const auto physical_bits = static_cast<std::uint8_t>((ivrs->info >> 8) & 0x7Fu);
        const auto* cursor = reinterpret_cast<const std::uint8_t*>(header) + sizeof(Ivrs);
        const auto* end    = reinterpret_cast<const std::uint8_t*>(header) +
                             header->length;

        while (cursor + sizeof(Ivhd) <= end && g_amd_count < MAX_REMAPPING_UNITS) {
            const auto* ivhd = reinterpret_cast<const Ivhd*>(cursor);
            if (ivhd->length < sizeof(Ivhd) || cursor + ivhd->length > end) {
                return;
            }

            // Les trois types d'IVHD partagent leurs vingt-quatre premiers
            // octets ; les autres structures de l'IVRS — les IVMD, qui décrivent
            // des plages de mémoire réservées — ne nous concernent pas ici.
            if (ivhd->type == IVHD_TYPE_10 || ivhd->type == IVHD_TYPE_11 ||
                ivhd->type == IVHD_TYPE_40) {
                AmdRemappingUnit& unit = g_amd_units[g_amd_count];
                unit = AmdRemappingUnit{ivhd->address, ivhd->segment, ivhd->device_id,
                                        static_cast<std::uint8_t>(
                                            ivhd->capability_offset & 0xFFu),
                                        physical_bits};
                ++g_amd_count;
            }

            cursor += ivhd->length;
        }
    }

    /// Chercher la MADT parmi les tables listées par le RSDT ou le XSDT.
    bool FindAndParseMadt(std::uint64_t root_address, bool extended) {
        if (root_address == 0) {
            return false;
        }

        const auto* root = reinterpret_cast<const TableHeader*>(root_address);
        if (root->length < sizeof(TableHeader) || !ChecksumValid(root, root->length)) {
            return false;
        }

        const std::uint32_t stride  = extended ? 8u : 4u;
        const auto entries = static_cast<std::uint32_t>(
            (root->length - sizeof(TableHeader)) / stride);
        const auto* table = reinterpret_cast<const std::uint8_t*>(root) + sizeof(TableHeader);

        for (std::uint32_t index = 0; index < entries; ++index) {
            const std::uint64_t address = ReadPointer(table + index * stride, extended);
            if (address == 0) {
                continue;
            }

            const auto* header = reinterpret_cast<const TableHeader*>(address);
            if (!SignatureIs(header->signature, "APIC")) {
                continue;
            }
            if (header->length < sizeof(Madt) || !ChecksumValid(header, header->length)) {
                return false;
            }

            ParseMadt(reinterpret_cast<const Madt*>(header));
            return true;
        }

        return false;
    }

} /* namespace */

std::size_t RemappingUnitCount(void) {
    return g_unit_count;
}

const RemappingUnit* RemappingUnitAt(std::size_t index) {
    return (index < g_unit_count) ? &g_units[index] : nullptr;
}

bool RemappingSupportsInterrupts(void) {
    return g_interrupt_remap;
}

std::size_t AmdUnitCount(void) {
    return g_amd_count;
}

const AmdRemappingUnit* AmdUnitAt(std::size_t index) {
    return (index < g_amd_count) ? &g_amd_units[index] : nullptr;
}

std::uint64_t LocalApicAddress(void) {
    return g_local_apic;
}

bool Parse(std::uintptr_t rsdp_address) {
    if (rsdp_address == 0) {
        return false;
    }

    const auto* rsdp = reinterpret_cast<const Rsdp*>(rsdp_address);

    const char expected[] = "RSD PTR ";
    for (int index = 0; index < 8; ++index) {
        if (rsdp->signature[index] != expected[index]) {
            return false;
        }
    }

    // La somme de contrôle des vingt premiers octets vaut pour toutes les
    // révisions ; la seconde ne couvre que les champs ajoutés par l'ACPI 2.0.
    if (!ChecksumValid(rsdp, 20)) {
        return false;
    }

    // Le XSDT est préférable quand il existe : lui seul peut désigner une table
    // au-delà des quatre premiers Gio.
    if (rsdp->revision >= 2 && rsdp->length >= sizeof(Rsdp) &&
        ChecksumValid(rsdp, rsdp->length) && rsdp->xsdt_address != 0) {
        if (FindAndParseMadt(rsdp->xsdt_address, true)) {
            // La SRAT vient après, et non avant : elle rattache à des nœuds des
            // processeurs que seule la MADT a pu déclarer.
            ParseAffinity(rsdp->xsdt_address, true);
            ParseHpet(rsdp->xsdt_address, true);
            ParseFadt(rsdp->xsdt_address, true);
            ParseMcfg(rsdp->xsdt_address, true);
            ParseDmar(rsdp->xsdt_address, true);
            ParseIvrs(rsdp->xsdt_address, true);
            return true;
        }
    }

    if (!FindAndParseMadt(rsdp->rsdt_address, false)) {
        return false;
    }

    ParseAffinity(rsdp->rsdt_address, false);
    ParseHpet(rsdp->rsdt_address, false);
    ParseFadt(rsdp->rsdt_address, false);
    ParseMcfg(rsdp->rsdt_address, false);
    ParseDmar(rsdp->rsdt_address, false);
    ParseIvrs(rsdp->rsdt_address, false);
    return true;
}

std::size_t IoApicCount(void) {
    return g_io_apic_count;
}

IoApicDescription IoApicAt(std::size_t index) {
    return (index < g_io_apic_count) ? g_io_apics[index] : IoApicDescription{};
}

IrqRouting TranslateIrq(std::uint32_t irq) {
    // Règle par défaut de l'ACPI : identité du numéro, front montant, actif à
    // l'état haut. C'est le câblage historique de l'ISA, et il vaut pour toute
    // ligne que le firmware ne redirige pas explicitement.
    IrqRouting routing{.gsi = irq, .level = false, .active_low = false};
    for (std::size_t index = 0; index < g_override_count; ++index) {
        const SourceOverrideEntry& entry = g_overrides[index];
        if (entry.source != irq) {
            continue;
        }

        routing.gsi = entry.gsi;

        // « Conforme au bus » veut dire ISA, donc front montant et actif haut :
        // la valeur par défaut déjà posée. Seules les valeurs explicites
        // contraires demandent un changement.
        if ((entry.flags & FLAG_POLARITY_MASK) == FLAG_ACTIVE_LOW) {
            routing.active_low = true;
        }
        if ((entry.flags & FLAG_TRIGGER_MASK) == FLAG_LEVEL) {
            routing.level = true;
        }
        break;
    }

    return routing;
}

std::uint64_t HpetAddress(void) {
    return g_hpet_address;
}

bool PowerOff(void) {
    aura::kernel::Console::Printf("[ACPI] extinction S5=%u/%u PM1a=0x%x\n",
                            static_cast<unsigned>(g_power.s5a),
                            static_cast<unsigned>(g_power.s5b),
                            static_cast<unsigned>(g_power.pm1a_cnt));
    if (g_power.pm1a_cnt == 0) {
        return false;
    }

    // Certains firmwares laissent ACPI desactive jusqu'a ce que l'OS ecrive la
    // commande d'activation dans SMI_CMD.
    if (g_power.smi_cmd != 0 && g_power.smi_cmd <= 0xFFFFu &&
        g_power.acpi_enable != 0) {
        HAL::IO::PortOut8(static_cast<std::uint16_t>(g_power.smi_cmd),
                          g_power.acpi_enable);
        for (std::uint32_t spin = 0; spin < 200'000u; ++spin) {
            HAL::CPU::Relax();
        }
    }

    // SLP_TYP = type S5 declare par le DSDT (5 par defaut), SLP_EN = bit 13.
    const std::uint32_t value_a =
        (static_cast<std::uint32_t>(g_power.s5a) << 10) | (1u << 13);
    const std::uint32_t value_b =
        (static_cast<std::uint32_t>(g_power.s5b) << 10) | (1u << 13);
    if (g_power.pm1_cnt_len == 4) {
        HAL::IO::PortOut32(g_power.pm1a_cnt, value_a);
        if (g_power.pm1b_cnt != 0) {
            HAL::IO::PortOut32(g_power.pm1b_cnt, value_b);
        }
    } else {
        HAL::IO::PortOut16(g_power.pm1a_cnt,
                           static_cast<std::uint16_t>(value_a));
        if (g_power.pm1b_cnt != 0) {
            HAL::IO::PortOut16(g_power.pm1b_cnt,
                               static_cast<std::uint16_t>(value_b));
        }
    }

    for (std::uint32_t spin = 0; spin < 2'000'000u; ++spin) {
        HAL::CPU::Relax();
    }
    return false;
}

bool Reset(void) {
    if (g_power.reset_valid && g_power.reset_space == 1 &&
        g_power.reset_address <= 0xFFFFu) {
        HAL::IO::PortOut8(static_cast<std::uint16_t>(g_power.reset_address),
                          g_power.reset_value);
    } else {
        // Chemin de secours du PC : CF9 avec le bit de reset systeme.
        HAL::IO::PortOut8(0xCF9, 0x06);
    }

    for (std::uint32_t spin = 0; spin < 2'000'000u; ++spin) {
        HAL::CPU::Relax();
    }
    return false;
}

} /* namespace x86_64::Acpi */