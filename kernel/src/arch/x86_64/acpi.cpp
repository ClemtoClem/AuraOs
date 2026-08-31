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

    constexpr std::uint8_t MADT_LOCAL_APIC          = 0;
    constexpr std::uint8_t MADT_LOCAL_APIC_OVERRIDE = 5;
    constexpr std::uint8_t MADT_LOCAL_X2APIC        = 9;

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

    /// Bit 0 : le coeur est utilisable en l'etat.
    constexpr std::uint32_t LOCAL_APIC_ENABLED = 1u << 0;
    /// Bit 1 : le coeur est absent mais pourra etre branche a chaud.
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

    /// Parcourir les enregistrements de la MADT et publier chaque coeur trouve.
    void ParseMadt(const Madt* madt) {
        g_local_apic = madt->local_apic_address;

        const auto* cursor = reinterpret_cast<const std::uint8_t*>(madt) + sizeof(Madt);
        const auto* end    = reinterpret_cast<const std::uint8_t*>(madt) + madt->header.length;

        while (cursor + sizeof(MadtEntry) <= end) {
            const auto* entry = reinterpret_cast<const MadtEntry*>(cursor);

            // Une longueur nulle ferait tourner la boucle indefiniment : c'est le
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
                // Au-dela de 255 coeurs, l'APIC ID ne tient plus sur un octet et
                // le firmware decrit le coeur par cet enregistrement a la place.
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

            default:
                // Sources d'interruption, NMI, IO-APIC : sans objet ici.
                break;
            }

            cursor += entry->length;
        }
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
            return true;
        }
    }

    return FindAndParseMadt(rsdp->rsdt_address, false);
}

} /* namespace x86_64::Acpi */
