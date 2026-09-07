#include "acpi.hpp"

#include "hal/boot_info.hpp"

namespace x86_64::Acpi {

namespace {

    /// Adresse des registres du Local APIC en l'absence de redefinition.
    constexpr std::uint64_t DEFAULT_LOCAL_APIC = 0xFEE0'0000;

    std::uint64_t g_local_apic = DEFAULT_LOCAL_APIC;

    /**
     * @brief Pointeur racine, tel que le chargeur Multiboot2 le recopie.
     *
     * Les vingt premiers octets sont ceux de l'ACPI 1.0 ; la revision 2 et
     * au-dela ajoutent la seconde moitie, dont le XSDT sur 64 bits.
     */
    struct [[gnu::packed]] Rsdp {
        char          signature[8];   ///< "RSD PTR "
        std::uint8_t  checksum;       ///< Somme des 20 premiers octets, nulle
        char          oem_id[6];
        std::uint8_t  revision;       ///< 0 pour l'ACPI 1.0, 2 au-dela
        std::uint32_t rsdt_address;

        // --- ACPI 2.0 et suivantes ---
        std::uint32_t length;
        std::uint64_t xsdt_address;
        std::uint8_t  extended_checksum;  ///< Somme des `length` octets, nulle
        std::uint8_t  reserved[3];
    };

    /// En-tete commun a toutes les tables ACPI.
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

    /// MADT : en-tete commun, puis une suite d'enregistrements de types varies.
    struct [[gnu::packed]] Madt {
        TableHeader   header;
        std::uint32_t local_apic_address;
        std::uint32_t flags;
    };

    /// En-tete de chaque enregistrement de la MADT.
    struct [[gnu::packed]] MadtEntry {
        std::uint8_t type;
        std::uint8_t length;
    };

    /**
     * @brief SRAT : « System Resource Affinity Table ».
     *
     * Elle dit quel processeur et quelle plage de RAM appartiennent a quel
     * domaine de proximite. C'est la seule source de topologie NUMA sur x86_64.
     */
    struct [[gnu::packed]] Srat {
        TableHeader   header;
        std::uint32_t reserved1;
        std::uint64_t reserved2;
    };

    constexpr std::uint8_t SRAT_PROCESSOR_APIC = 0;
    constexpr std::uint8_t SRAT_MEMORY         = 1;
    constexpr std::uint8_t SRAT_PROCESSOR_X2APIC = 2;

    /// Le domaine d'un processeur est decoupe en quatre octets non contigus,
    /// heritage d'une revision ou il n'en comptait qu'un.
    struct [[gnu::packed]] SratProcessorApic {
        MadtEntry     entry;
        std::uint8_t  domain_low;      ///< Bits 0..7 du domaine
        std::uint8_t  apic_id;
        std::uint32_t flags;           ///< Bit 0 : entree valide
        std::uint8_t  sapic_eid;
        std::uint8_t  domain_high[3];  ///< Bits 8..31 du domaine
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
        std::uint32_t flags;           ///< Bit 0 : plage activee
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

    /// Bit 0 des drapeaux SRAT : l'entree est prise en compte.
    constexpr std::uint32_t SRAT_ENABLED = 1u << 0;

    constexpr std::uint8_t MADT_LOCAL_APIC          = 0;
    constexpr std::uint8_t MADT_IO_APIC             = 1;
    constexpr std::uint8_t MADT_SOURCE_OVERRIDE     = 2;
    constexpr std::uint8_t MADT_LOCAL_APIC_OVERRIDE = 5;
    constexpr std::uint8_t MADT_LOCAL_X2APIC        = 9;

    /// Routeur d'interruptions de peripheriques : adresse et tranche couverte.
    struct [[gnu::packed]] IoApicEntry {
        MadtEntry     entry;
        std::uint8_t  id;
        std::uint8_t  reserved;
        std::uint32_t address;
        std::uint32_t gsi_base;
    };

    /**
     * @brief Redirection d'une ligne heritee du PC/AT.
     *
     * Le firmware s'en sert pour dire qu'une IRQ ISA n'arrive pas la ou son
     * numero le laisserait croire, et sous quelle electricite. Le cas le plus
     * frequent est l'IRQ 0 de l'horloge, deplacee sur la ligne globale 2.
     */
    struct [[gnu::packed]] SourceOverrideEntry {
        MadtEntry     entry;
        std::uint8_t  bus;      ///< Toujours 0 : le bus ISA
        std::uint8_t  source;   ///< Numero de l'IRQ heritee
        std::uint32_t gsi;      ///< Numero global effectif
        std::uint16_t flags;    ///< Polarite (bits 0..1) et declenchement (bits 2..3)
    };

    /// Bits 0..1 des drapeaux : polarite. 0 = conforme au bus, 3 = actif bas.
    constexpr std::uint16_t FLAG_POLARITY_MASK = 0x3;
    constexpr std::uint16_t FLAG_ACTIVE_LOW    = 0x3;
    /// Bits 2..3 : declenchement. 0 = conforme au bus, 3 = par niveau.
    constexpr std::uint16_t FLAG_TRIGGER_MASK  = 0xC;
    constexpr std::uint16_t FLAG_LEVEL         = 0xC;

    /// Table HPET : son unique interet ici est l'adresse du bloc de registres.
    struct [[gnu::packed]] Hpet {
        TableHeader   header;
        std::uint32_t event_timer_block_id;
        std::uint8_t  address_space_id;   ///< 0 = memoire projetee, 1 = espace d'E/S
        std::uint8_t  register_bit_width;
        std::uint8_t  register_bit_offset;
        std::uint8_t  reserved;
        std::uint64_t address;
        std::uint8_t  hpet_number;
        std::uint16_t minimum_tick;
        std::uint8_t  page_protection;
    };

    /// Nombre maximal de redirections retenues : il y a seize IRQ heritees.
    constexpr std::size_t MAX_OVERRIDES = 16;

    IoApicDescription   g_io_apics[MAX_IO_APICS];
    std::size_t         g_io_apic_count = 0;

    SourceOverrideEntry g_overrides[MAX_OVERRIDES];
    std::size_t         g_override_count = 0;

    std::uint64_t g_hpet_address = 0;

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

    /// Bit 0 : le cœur est utilisable en l'etat.
    constexpr std::uint32_t LOCAL_APIC_ENABLED = 1u << 0;
    /// Bit 1 : le cœur est absent mais pourra etre branche a chaud.
    constexpr std::uint32_t LOCAL_APIC_ONLINE_CAPABLE = 1u << 1;

    /**
     * @brief Verifier une somme de controle ACPI : le total des octets, tronque
     *        a huit bits, doit etre nul.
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
     * Le tableau qui suit l'en-tete n'est aligne sur rien : la lecture se fait
     * donc octet par octet, comme pour le Device Tree — mais en petit-boutiste.
     */
    std::uint64_t ReadPointer(const std::uint8_t* source, bool extended) {
        std::uint64_t value = 0;

        for (int index = 0; index < (extended ? 8 : 4); ++index) {
            value |= static_cast<std::uint64_t>(source[index]) << (index * 8);
        }

        return value;
    }

    /// Parcourir les enregistrements de la MADT et publier chaque cœur trouve.
    void ParseMadt(const Madt* madt) {
        g_local_apic = madt->local_apic_address;

        const auto* cursor = reinterpret_cast<const std::uint8_t*>(madt) + sizeof(Madt);
        const auto* end    = reinterpret_cast<const std::uint8_t*>(madt) + madt->header.length;

        while (cursor + sizeof(MadtEntry) <= end) {
            const auto* entry = reinterpret_cast<const MadtEntry*>(cursor);

            // Une longueur nulle ferait tourner la boucle indéfiniment : c'est le
            // signe d'une table corrompue, et il n'y a rien a en tirer de plus.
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
                // Au-dela de 255 cœurs, l'APIC ID ne tient plus sur un octet et
                // le firmware decrit le cœur par cet enregistrement à la place.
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

    /// Parcourir la SRAT et publier les affinites qu'elle declare.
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

        // La matrice doit tenir dans la table : une SLIT tronquee ferait lire
        // au-dela, et les distances sont trop peu critiques pour ce risque.
        const std::uint64_t needed = sizeof(TableHeader) + sizeof(std::uint64_t) +
                                     count * count;
        if (slit->header.length < needed) {
            return;
        }

        HAL::detail::SetNumaDistances(slit->distances, static_cast<std::size_t>(count));
    }

    /// Chercher une table par sa signature parmi celles listees par le RSDT/XSDT.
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
     * @brief Lire la topologie de proximite, si le firmware la decrit.
     *
     * Son absence n'est pas une erreur : une machine à un seul noeud n'a rien a
     * declarer, et c'est le cas le plus courant.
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
     * @brief Retenir l'adresse du HPET, si le firmware en declare un.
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

        // Le bloc peut en theorie etre decrit dans l'espace d'E/S ; aucune
        // machine reelle ne le fait, et le pilote ne sait lire que du MMIO.
        if (hpet->address_space_id != 0) {
            return;
        }

        g_hpet_address = hpet->address;
    }

    /// Chercher la MADT parmi les tables listees par le RSDT ou le XSDT.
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

    // La somme de controle des vingt premiers octets vaut pour toutes les
    // revisions ; la seconde ne couvre que les champs ajoutes par l'ACPI 2.0.
    if (!ChecksumValid(rsdp, 20)) {
        return false;
    }

    // Le XSDT est preferable quand il existe : lui seul peut designer une table
    // au-dela des quatre premiers Gio.
    if (rsdp->revision >= 2 && rsdp->length >= sizeof(Rsdp) &&
        ChecksumValid(rsdp, rsdp->length) && rsdp->xsdt_address != 0) {
        if (FindAndParseMadt(rsdp->xsdt_address, true)) {
            // La SRAT vient apres, et non avant : elle rattache a des nœuds des
            // processeurs que seule la MADT a pu declarer.
            ParseAffinity(rsdp->xsdt_address, true);
            ParseHpet(rsdp->xsdt_address, true);
            return true;
        }
    }

    if (!FindAndParseMadt(rsdp->rsdt_address, false)) {
        return false;
    }

    ParseAffinity(rsdp->rsdt_address, false);
    ParseHpet(rsdp->rsdt_address, false);
    return true;
}

std::size_t IoApicCount(void) {
    return g_io_apic_count;
}

IoApicDescription IoApicAt(std::size_t index) {
    return (index < g_io_apic_count) ? g_io_apics[index] : IoApicDescription{};
}

IrqRouting TranslateIrq(std::uint32_t irq) {
    // Regle par defaut de l'ACPI : identite du numero, front montant, actif a
    // l'etat haut. C'est le cablage historique de l'ISA, et il vaut pour toute
    // ligne que le firmware ne redirige pas explicitement.
    IrqRouting routing{.gsi = irq, .level = false, .active_low = false};

    for (std::size_t index = 0; index < g_override_count; ++index) {
        const SourceOverrideEntry& entry = g_overrides[index];
        if (entry.source != irq) {
            continue;
        }

        routing.gsi = entry.gsi;

        // « Conforme au bus » veut dire ISA, donc front montant et actif haut :
        // la valeur par defaut deja posee. Seules les valeurs explicites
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

} /* namespace x86_64::Acpi */
