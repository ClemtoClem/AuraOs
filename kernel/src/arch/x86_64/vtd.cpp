/**
 * @file vtd.cpp
 * @brief Intel VT-d : registres, tables racine et de contexte, invalidations.
 */
#include "vtd.hpp"

#include "acpi.hpp"
#include "arch/current_cache.hpp"
#include "hal/timer.hpp"
#include "kernel/memory.hpp"
#include "memory/mmio/mmio_mapping.hpp"
#include "memory/sync/lock_guard.hpp"
#include "memory/sync/spinlock.hpp"
#include "memory/vmm/page_table_walker.hpp"

namespace x86_64::Vtd {

using aura::kernel::memory::DeviceAddress;
using aura::kernel::memory::DeviceRange;
using aura::kernel::memory::DmaPermissions;
using aura::kernel::memory::IommuCapabilities;
using aura::kernel::memory::IommuDevice;
using aura::kernel::memory::IommuDomain;
using aura::kernel::memory::MemoryError;
using aura::kernel::memory::MemoryResult;
using aura::kernel::memory::MemoryStatus;
using aura::kernel::memory::MmioRegion;
using aura::kernel::memory::PageTableRoot;
using aura::kernel::memory::PhysicalAddress;
using aura::kernel::memory::PhysicalPage;
namespace Page = aura::kernel::memory::Page;
namespace lib  = aura::kernel::lib;

namespace {

    // ========================================================================
    // Registres
    // ========================================================================
    constexpr std::uint64_t REG_VERSION         = 0x000;
    constexpr std::uint64_t REG_CAP             = 0x008;
    constexpr std::uint64_t REG_ECAP            = 0x010;
    constexpr std::uint64_t REG_GCMD            = 0x018; ///< 32 bits, écriture seule
    constexpr std::uint64_t REG_GSTS            = 0x01C; ///< 32 bits, lecture seule
    constexpr std::uint64_t REG_ROOT_TABLE      = 0x020;
    constexpr std::uint64_t REG_CONTEXT_COMMAND = 0x028;
    constexpr std::uint64_t REG_FAULT_STATUS    = 0x034;

    /**
     * @brief Taille projetée.
     *
     * La spécification garantit une page pour les registres de base ; les
     * registres de faute et d'IOTLB vivent à des décalages annoncés par CAP et
     * ECAP, toujours dans cette page sur le matériel réel.
     */
    constexpr std::uint64_t REGISTER_WINDOW = 0x1000;

    // --- GCMD / GSTS ---
    constexpr std::uint32_t GCMD_TRANSLATION_ENABLE = 1u << 31;
    constexpr std::uint32_t GCMD_SET_ROOT_POINTER   = 1u << 30;
    constexpr std::uint32_t GCMD_WRITE_BUFFER_FLUSH = 1u << 27;

    constexpr std::uint32_t GSTS_TRANSLATION_ENABLED = 1u << 31;
    constexpr std::uint32_t GSTS_ROOT_POINTER_SET    = 1u << 30;
    constexpr std::uint32_t GSTS_WRITE_BUFFER_FLUSHED = 1u << 27;

    // --- Commande d'invalidation du cache de contexte ---
    constexpr std::uint64_t CCMD_INVALIDATE = 1ull << 63;
    constexpr std::uint64_t CCMD_GLOBAL     = 1ull << 61;
    constexpr std::uint64_t CCMD_DOMAIN     = 2ull << 61;

    // --- Commande d'invalidation de l'IOTLB ---
    constexpr std::uint64_t IOTLB_INVALIDATE  = 1ull << 63;
    constexpr std::uint64_t IOTLB_GLOBAL      = 1ull << 60;
    constexpr std::uint64_t IOTLB_DOMAIN      = 2ull << 60;
    constexpr std::uint64_t IOTLB_PAGE        = 3ull << 60;
    constexpr std::uint64_t IOTLB_WRITE_DRAIN = 1ull << 48;

    // --- État des fautes ---
    constexpr std::uint32_t FSTS_PENDING_FAULT = 1u << 1;
    constexpr std::uint32_t FRCD_FAULT         = 1u << 31;

    /**
     * @brief Délai accordé au matériel pour acquitter.
     *
     * Généreux : une unité qui ne répond pas en une milliseconde est en panne, pas lente.
     */
    constexpr std::uint64_t ACKNOWLEDGE_TIMEOUT_NS = 1'000'000;

    // --- Capacités ---
    [[nodiscard]] constexpr unsigned CapMaxAddressWidth(std::uint64_t cap) {
        return static_cast<unsigned>(((cap >> 16) & 0x3Fu) + 1);
    }

    [[nodiscard]] constexpr std::uint32_t CapSupportedAgaw(std::uint64_t cap) {
        return static_cast<std::uint32_t>((cap >> 8) & 0x1Fu);
    }

    [[nodiscard]] constexpr bool CapCachingMode(std::uint64_t cap) {
        return ((cap >> 7) & 1u) != 0;
    }

    [[nodiscard]] constexpr bool CapWriteDrain(std::uint64_t cap) {
        return ((cap >> 54) & 1u) != 0;
    }

    [[nodiscard]] constexpr bool CapRequiresWriteBufferFlush(std::uint64_t cap) {
        return ((cap >> 4) & 1u) != 0;
    }

    [[nodiscard]] constexpr std::uint64_t CapFaultRegisterOffset(std::uint64_t cap) {
        return ((cap >> 24) & 0x3FFu) * 16;
    }

    [[nodiscard]] constexpr std::uint64_t CapFaultRegisterCount(std::uint64_t cap) {
        return ((cap >> 40) & 0xFFu) + 1;
    }

    [[nodiscard]] constexpr std::uint64_t EcapIotlbOffset(std::uint64_t ecap) {
        return ((ecap >> 8) & 0x3FFu) * 16;
    }

    [[nodiscard]] constexpr bool EcapCoherent(std::uint64_t ecap) {
        return (ecap & 1u) != 0;
    }

    /**
     * @brief Niveaux de traduction correspondant à un AGAW.
     *
     * La spécification pose `niveaux = agaw + 2`, l'AGAW zéro valant trente bits.
     */
    [[nodiscard]] constexpr unsigned LevelsForAgaw(unsigned agaw) { return agaw + 2; }

    /// Largeur d'adresse couverte par un AGAW, en bits.
    [[nodiscard]] constexpr unsigned WidthForAgaw(unsigned agaw) {
        return 30 + agaw * 9;
    }

    // ========================================================================
    // Format des tables de second niveau
    // ========================================================================
    /**
     * @brief Encodage d'une entrée de second niveau.
     *
     * Volontairement écrit à part, et non dérivé de celui du processeur : voir
     * le tableau de comparaison en tête de `vtd.hpp`. Les deux se ressemblent
     * assez pour que l'un passe pour l'autre, et diffèrent assez pour que la
     * confusion accorde des droits que personne n'a demandés.
     */
    template <unsigned LevelCount>
    struct SecondLevel {
        using Entry      = std::uint64_t;
        using Address    = DeviceAddress;
        using Attributes = DmaPermissions;

        static constexpr unsigned LEVELS = LevelCount;

        static constexpr Entry READ       = 1ull << 0;
        static constexpr Entry WRITE      = 1ull << 1;
        static constexpr Entry LARGE_PAGE = 1ull << 7;

        /**
         * @brief Bits 12..51 portent l'adresse. Les bits hauts sont réservés,
         * et les poser ferait rapporter au matériel une entrée malformée.
         */
        static constexpr Entry ADDRESS_MASK = 0x000F'FFFF'FFFF'F000ull;
        static constexpr Entry EmptyEntry() { return 0; }

        /**
         * @brief Une entrée existe-t-elle ?
         *
         * Il n'y a pas de bit de présence : une entrée vaut par les droits
         * qu'elle accorde. Nulle, elle n'en accorde aucun — et c'est ainsi
         * qu'elle est absente.
         */
        static constexpr bool IsValid(Entry entry) {
            return (entry & (READ | WRITE)) != 0;
        }

        static constexpr bool IsLeaf(Entry entry, unsigned level) {
            return level == LEVELS - 1 || (entry & LARGE_PAGE) != 0;
        }

        static constexpr PhysicalAddress AddressOf(Entry entry, unsigned) {
            return PhysicalAddress{entry & ADDRESS_MASK};
        }

        /**
         * @brief Entrée désignant la table du niveau inférieur.
         *
         * Elle porte les deux droits : ce sont les feuilles qui décident, et un
         * niveau intermédiaire restrictif interdirait des pages que la feuille
         * autorise.
         */
        static constexpr Entry MakeTable(PhysicalAddress physical) {
            return (physical.Value() & ADDRESS_MASK) | READ | WRITE;
        }

        static constexpr Entry MakeLeaf(PhysicalAddress physical,
                                        Attributes permissions, unsigned level) {
            Entry entry = physical.Value() & ADDRESS_MASK;

            if (aura::kernel::memory::IsReadable(permissions)) {
                entry |= READ;
            }
            if (aura::kernel::memory::IsWritable(permissions)) {
                entry |= WRITE;
            }
            if (level != LEVELS - 1) {
                entry |= LARGE_PAGE;
            }
            return entry;
        }

        static constexpr Attributes AttributesOf(Entry entry, unsigned) {
            Attributes permissions = DmaPermissions::None;
            if ((entry & READ) != 0) {
                permissions = permissions | DmaPermissions::Read;
            }
            if ((entry & WRITE) != 0) {
                permissions = permissions | DmaPermissions::Write;
            }
            return permissions;
        }

        /**
         * @brief Des droits vides ne sont pas représentables : l'entrée serait
         * lue comme absente, ce qui n'est pas la même chose qu'un accès refusé.
         */
        static constexpr bool Accepts(Attributes permissions) {
            return permissions != DmaPermissions::None;
        }

        /**
         * @brief Tailles de bloc posables en une seule entrée.
         *
         * Les superpages de VT-d sont facultatives et annoncées par CAP. Les
         * refuser toutes est le choix sûr : une entrée de grande taille posée
         * sur une unité qui ne les gère pas est rapportée comme malformée, et
         * la traduction échoue pour la plage entière.
         */
        static constexpr bool SupportsLeafAt(unsigned) { return false; }

        /**
         * @brief L'adresse est-elle représentable ?
         *
         * Aucune exigence de forme canonique ici : l'espace d'un périphérique
         * commence à zéro et finit à la largeur annoncée. Le contrôle du
         * processeur rejetterait toutes les adresses hautes, qui sont pourtant
         * les seules que l'allocateur distribue.
         */
        static constexpr bool IsAddressValid(Address) { return true; }

        /**
         * @brief Invalidation par page : volontairement vide.
         *
         * Le parcoureur l'appelle une fois par entrée modifiée. Sur VT-d, une
         * invalidation coûte une écriture de registre **et l'attente d'un
         * acquittement matériel** : la faire par page rendrait un démappage de
         * quelques mébioctets interminable. Le domaine invalide la plage entière
         * une seule fois, juste après — voir `IommuDomain::UnmapLocked`.
         */
        static void InvalidatePage(Address) {}
        static void Barrier() { arch::Cache::Barrier(); }
    };

    using Walker3 = aura::kernel::memory::PageTableWalker<SecondLevel<3>>;
    using Walker4 = aura::kernel::memory::PageTableWalker<SecondLevel<4>>;

    // ========================================================================
    // État d'une unité
    // ========================================================================
    /// Entrée de table racine ou de contexte : deux mots de soixante-quatre bits.
    struct [[gnu::packed]] TableEntry {
        std::uint64_t low;
        std::uint64_t high;
    };

    constexpr std::uint64_t ROOT_PRESENT    = 1ull << 0;
    constexpr std::uint64_t CONTEXT_PRESENT = 1ull << 0;

    /// Type de traduction « multi-niveaux » : les deux bits 3:2 à zéro.
    constexpr std::uint64_t CONTEXT_TRANSLATION_MULTILEVEL = 0ull << 2;
    constexpr std::size_t ENTRIES_PER_TABLE = 256;

    struct Unit {
        MmioRegion*   registers = nullptr;
        alignas(MmioRegion) std::uint8_t storage[sizeof(MmioRegion)]{};

        std::uint64_t capabilities = 0;
        std::uint64_t extended     = 0;
        std::uint16_t segment      = 0;

        PhysicalAddress root_table{};

        /**
         * @brief Une table de contexte par bus, créée à la demande. Les allouer
         * toutes coûterait un mébioctet pour une machine qui n'a qu'un bus.
         */
        PhysicalAddress context_tables[ENTRIES_PER_TABLE]{};

        /**
         * @brief État courant du registre de commande. Celui-ci s'écrit en entier à
         * chaque fois : y poser un bit sans rappeler les autres les effacerait.
         */
        std::uint32_t command = 0;
        bool live = false;
    };

    Unit g_units[x86_64::Acpi::MAX_REMAPPING_UNITS]{};
    std::size_t g_unit_count = 0;

    unsigned g_levels = 0;
    unsigned g_width  = 0;
    bool     g_coherent = true;

    /**
     * @brief Protège les tables racine et de contexte, partagées par tous les
     * domaines. Les tables de traduction d'un domaine sont protégées par le
     * verrou de ce domaine ; l'ordre est toujours domaine puis unité.
     */
    aura::kernel::memory::IrqSpinlock g_lock;

    // ========================================================================
    // Accès aux registres
    // ========================================================================
    [[nodiscard]] std::uint32_t Read32(const Unit& unit, std::uint64_t offset) {
        return unit.registers->At<std::uint32_t>(offset).Read();
    }

    [[nodiscard]] std::uint64_t Read64(const Unit& unit, std::uint64_t offset) {
        return unit.registers->At<std::uint64_t>(offset).Read();
    }

    void Write32(const Unit& unit, std::uint64_t offset, std::uint32_t value) {
        unit.registers->At<std::uint32_t>(offset).Write(value);
    }

    void Write64(const Unit& unit, std::uint64_t offset, std::uint64_t value) {
        unit.registers->At<std::uint64_t>(offset).Write(value);
    }

    /**
     * @brief Attend qu'une condition devienne vraie, sans jamais boucler sans fin.
     *
     * Tout le protocole d'invalidation de VT-d repose sur cette attente : on
     * écrit une commande, puis on **attend que le matériel efface le bit**
     * qu'on vient de poser. Considérer l'opération faite avant cet effacement
     * est l'erreur classique — le matériel continue alors de servir l'ancienne
     * traduction depuis son cache, et le périphérique écrit dans une trame qui
     * ne lui appartient plus.
     *
     * Sans borne de temps, une unité en panne figerait l'amorçage sans le
     * moindre message. Avec elle, l'échec remonte comme `Timeout`.
     */
    template <typename Predicate>
    [[nodiscard]] bool WaitFor(Predicate&& satisfied) {
        if (satisfied()) {
            return true;
        }

        const std::uint64_t frequency = HAL::Timer::CounterFrequency();
        if (frequency == 0) {
            // Aucune horloge monotone : on ne sait pas mesurer, donc on borne
            // par un nombre de tours plutôt que de risquer l'attente sans fin.
            constexpr unsigned MAXIMUM_SPINS = 1'000'000;
            for (unsigned spin = 0; spin < MAXIMUM_SPINS; ++spin) {
                if (satisfied()) {
                    return true;
                }
            }
            return false;
        }

        const std::uint64_t start = HAL::Timer::Counter();
        constexpr std::uint64_t NANOSECONDS_PER_SECOND = 1'000'000'000ull;

        for (;;) {
            if (satisfied()) {
                return true;
            }

            const std::uint64_t elapsed = HAL::Timer::Counter() - start;
            // Division en deux temps : le produit déborderait soixante-quatre
            // bits sur un compteur de quelques dizaines de mégahertz.
            const std::uint64_t nanoseconds =
                (elapsed / frequency) * NANOSECONDS_PER_SECOND +
                ((elapsed % frequency) * NANOSECONDS_PER_SECOND) / frequency;

            if (nanoseconds > ACKNOWLEDGE_TIMEOUT_NS) {
                return false;
            }
        }
    }

    [[nodiscard]] bool WaitStatus(const Unit& unit, std::uint32_t mask, bool set) {
        return WaitFor([&] { return ((Read32(unit, REG_GSTS) & mask) != 0) == set; });
    }

    /// Pose des bits dans le registre de commande et attend l'acquittement.
    [[nodiscard]] bool Command(Unit& unit, std::uint32_t bit, std::uint32_t status) {
        unit.command |= bit;
        Write32(unit, REG_GCMD, unit.command);

        if (!WaitStatus(unit, status, true)) {
            return false;
        }

        // Les commandes « à coup unique » — poser la racine, vidanger le tampon
        // d'écriture — ne se retiennent pas : les rappeler à la commande
        // suivante les rejouerait.
        if (bit != GCMD_TRANSLATION_ENABLE) {
            unit.command &= ~bit;
        }
        return true;
    }

    // ========================================================================
    // Invalidation
    // ========================================================================
    /**
     * @brief Invalide le cache de contexte.
     *
     * Le protocole est : écrire la commande avec son bit d'invalidation, puis
     * **attendre que le matériel efface ce bit**. Considérer l'opération faite
     * avant cet effacement est l'erreur classique : le matériel continue alors
     * de servir l'ancienne association, et un périphérique qu'on croit rattaché
     * à un domaine écrit encore dans l'ancien.
     */
    [[nodiscard]] bool InvalidateContext(Unit& unit, std::uint64_t granularity,
                                         std::uint16_t domain) {
        const std::uint64_t command =
            CCMD_INVALIDATE | granularity |
            ((granularity == CCMD_DOMAIN) ? static_cast<std::uint64_t>(domain) : 0);

        Write64(unit, REG_CONTEXT_COMMAND, command);

        return WaitFor([&] {
            return (Read64(unit, REG_CONTEXT_COMMAND) & CCMD_INVALIDATE) == 0;
        });
    }

    /// Invalide l'IOTLB. Même protocole d'attente que ci-dessus.
    [[nodiscard]] bool InvalidateIotlb(Unit& unit, std::uint64_t granularity,
                                       std::uint16_t domain) {
        const std::uint64_t base = EcapIotlbOffset(unit.extended);
        const std::uint64_t iotlb_register = base + 8;

        std::uint64_t command = IOTLB_INVALIDATE | granularity;

        if (granularity != IOTLB_GLOBAL) {
            command |= static_cast<std::uint64_t>(domain) << 32;
        }
        if (CapWriteDrain(unit.capabilities)) {
            // Sans vidange, les écritures déjà acceptées par l'unité peuvent
            // encore atteindre la mémoire après l'invalidation.
            command |= IOTLB_WRITE_DRAIN;
        }

        Write64(unit, iotlb_register, command);

        return WaitFor(
            [&] { return (Read64(unit, iotlb_register) & IOTLB_INVALIDATE) == 0; });
    }

    [[nodiscard]] MemoryStatus InvalidateDomain(std::uint16_t domain) {
        for (std::size_t index = 0; index < g_unit_count; ++index) {
            Unit& unit = g_units[index];
            if (!unit.live) {
                continue;
            }
            if (!InvalidateContext(unit, CCMD_DOMAIN, domain)) {
                return lib::Err(MemoryError::Timeout);
            }
            if (!InvalidateIotlb(unit, IOTLB_DOMAIN, domain)) {
                return lib::Err(MemoryError::Timeout);
            }
        }
        return {};
    }

    // ========================================================================
    // Tables racine et de contexte
    // ========================================================================
    [[nodiscard]] MemoryResult<PhysicalAddress> AllocateTable() {
        auto& frames = aura::kernel::memory::PhysicalMemory();

        const auto page = frames.AllocatePage();
        if (page.IsError()) {
            return lib::Err(page.Error());
        }

        // Une table dont les entrées ne seraient pas nulles désignerait des
        // tables inexistantes dès la première traduction.
        memset(aura::kernel::memory::DirectPointer<void>(page.Value().Address()), 0,
               Page::SIZE);

        return lib::Ok(page.Value().Address());
    }

    [[nodiscard]] TableEntry* EntriesAt(PhysicalAddress physical) {
        return aura::kernel::memory::DirectPointer<TableEntry>(physical);
    }

    /// Table de contexte d'un bus, créée si elle manque.
    [[nodiscard]] MemoryResult<PhysicalAddress> ContextTable(Unit& unit,
                                                             std::uint8_t bus) {
        if (!unit.context_tables[bus].IsNull()) {
            return lib::Ok(unit.context_tables[bus]);
        }

        const auto table = AllocateTable();
        if (table.IsError()) {
            return lib::Err(table.Error());
        }

        unit.context_tables[bus] = table.Value();

        TableEntry& root = EntriesAt(unit.root_table)[bus];
        root.high = 0;
        root.low  = (table.Value().Value() & SecondLevel<4>::ADDRESS_MASK) | ROOT_PRESENT;

        return lib::Ok(table.Value());
    }

    // ========================================================================
    // Dispatch vers le parcoureur du bon nombre de niveaux
    // ========================================================================
    [[nodiscard]] PageTableRoot RootOf(const IommuDomain& domain) {
        return PageTableRoot{domain.TableRoot(), domain.Id()};
    }

} /* namespace */

// ============================================================================
// Contrat IommuBackend
// ============================================================================
namespace {

struct Backend {
    static const char* Name() { return "Intel VT-d"; }

    static bool Probe(IommuCapabilities& capabilities);

    static MemoryStatus CreateDomain(IommuDomain& domain) {
        auto& frames = aura::kernel::memory::PhysicalMemory();

        const auto root = (g_levels == 3) ? Walker3::CreateRoot(frames)
                                          : Walker4::CreateRoot(frames);
        if (root.IsError()) {
            return lib::Err(root.Error());
        }

        domain.SetTableRoot(root.Value().physical);
        return {};
    }

    static void DestroyDomain(IommuDomain& domain) {
        if (domain.TableRoot().IsNull()) {
            return;
        }

        auto& frames = aura::kernel::memory::PhysicalMemory();
        if (g_levels == 3) {
            Walker3::DestroyRoot(RootOf(domain), frames);
        } else {
            Walker4::DestroyRoot(RootOf(domain), frames);
        }
        domain.SetTableRoot(PhysicalAddress{});
    }

    static MemoryStatus Map(IommuDomain& domain, DeviceAddress device,
                            PhysicalAddress physical, std::uint64_t bytes,
                            DmaPermissions permissions) {
        auto& frames = aura::kernel::memory::PhysicalMemory();

        return (g_levels == 3)
                   ? Walker3::Map(RootOf(domain), device, physical, bytes, permissions,
                                  frames)
                   : Walker4::Map(RootOf(domain), device, physical, bytes, permissions,
                                  frames);
    }

    static MemoryStatus Unmap(IommuDomain& domain, DeviceAddress device,
                              std::uint64_t bytes) {
        return (g_levels == 3) ? Walker3::Unmap(RootOf(domain), device, bytes)
                               : Walker4::Unmap(RootOf(domain), device, bytes);
    }

    static MemoryStatus Protect(IommuDomain& domain, DeviceAddress device,
                                std::uint64_t bytes, DmaPermissions permissions) {
        return (g_levels == 3)
                   ? Walker3::Protect(RootOf(domain), device, bytes, permissions)
                   : Walker4::Protect(RootOf(domain), device, bytes, permissions);
    }

    static lib::Option<PhysicalAddress> Translate(const IommuDomain& domain,
                                                  DeviceAddress device) {
        return (g_levels == 3) ? Walker3::Translate(RootOf(domain), device)
                               : Walker4::Translate(RootOf(domain), device);
    }

    static MemoryStatus Attach(IommuDomain& domain, const IommuDevice& device);
    static MemoryStatus Detach(IommuDomain& domain, const IommuDevice& device);

    static MemoryStatus Invalidate(IommuDomain& domain, DeviceRange) {
        // Granularité domaine plutôt que page : l'invalidation par page exige
        // que l'unité l'annonce, et une plage de plusieurs mébioctets coûterait
        // autant d'acquittements matériels que de pages.
        return InvalidateDomain(domain.Id());
    }

    static MemoryStatus InvalidateAll(IommuDomain& domain) {
        return InvalidateDomain(domain.Id());
    }
};

} /* namespace */

// ============================================================================
// Mise en service
// ============================================================================
namespace {

/// Met une unité en état de traduire : tables, racine, activation.
[[nodiscard]] bool StartUnit(Unit& unit, const x86_64::Acpi::RemappingUnit& declared) {
    auto window = aura::kernel::memory::MapDevice(PhysicalAddress{declared.address},
                                            REGISTER_WINDOW, "vt-d");
    if (window.IsError()) {
        return false;
    }

    unit.registers = new (static_cast<void*>(unit.storage))
        MmioRegion(static_cast<MmioRegion&&>(window.Value()));

    unit.capabilities = Read64(unit, REG_CAP);
    unit.extended     = Read64(unit, REG_ECAP);
    unit.segment      = declared.segment;

    // Une unité dont les capacités sont toutes à un n'a pas répondu : ses
    // registres ne sont pas là où le firmware l'a dit.
    if (unit.capabilities == ~std::uint64_t{0} || unit.capabilities == 0) {
        return false;
    }

    // --- Choix du nombre de niveaux ---
    //
    // On prend le plus petit AGAW que l'unité annonce et qui couvre la largeur
    // qu'elle sait adresser. Prendre le plus grand gaspillerait un niveau de
    // table à chaque traduction, et prendre un AGAW non annoncé ferait
    // rapporter chaque entrée comme malformée.
    const unsigned maximum = CapMaxAddressWidth(unit.capabilities);
    const std::uint32_t supported = CapSupportedAgaw(unit.capabilities);

    unsigned chosen = 0;
    bool     found  = false;

    for (unsigned agaw = 0; agaw < 5; ++agaw) {
        if ((supported & (1u << agaw)) == 0) {
            continue;
        }
        if (WidthForAgaw(agaw) > maximum) {
            continue;
        }
        chosen = agaw;
        found  = true;
    }

    if (!found) {
        return false;
    }

    const unsigned levels = LevelsForAgaw(chosen);

    // Le parcoureur n'est instancié que pour trois et quatre niveaux : ce sont
    // les seuls qu'une machine réelle emploie. Cinq niveaux existent et ne sont
    // pas gérés — mieux vaut le refuser que traduire de travers.
    if (levels != 3 && levels != 4) {
        return false;
    }

    if (g_levels == 0) {
        g_levels   = levels;
        g_width    = WidthForAgaw(chosen);
        g_coherent = EcapCoherent(unit.extended);
    } else if (g_levels != levels) {
        // Deux unités de géométries différentes exigeraient un jeu de tables
        // par unité. Refuser la seconde vaut mieux que lui donner des tables
        // qu'elle lira de travers.
        return false;
    }

    // --- Table racine ---
    const auto root = AllocateTable();
    if (root.IsError()) {
        return false;
    }
    unit.root_table = root.Value();

    Write64(unit, REG_ROOT_TABLE, unit.root_table.Value());
    if (!Command(unit, GCMD_SET_ROOT_POINTER, GSTS_ROOT_POINTER_SET)) {
        return false;
    }

    // Les caches doivent être vides avant l'activation : le matériel a pu
    // conserver des associations d'un firmware qui aurait déjà activé l'unité.
    if (!InvalidateContext(unit, CCMD_GLOBAL, 0)) {
        return false;
    }
    if (!InvalidateIotlb(unit, IOTLB_GLOBAL, 0)) {
        return false;
    }

    // Certaines unités gardent les écritures dans un tampon que le matériel ne
    // relit pas tout seul.
    if (CapRequiresWriteBufferFlush(unit.capabilities)) {
        if (!Command(unit, GCMD_WRITE_BUFFER_FLUSH, GSTS_WRITE_BUFFER_FLUSHED)) {
            return false;
        }
    }

    if (!Command(unit, GCMD_TRANSLATION_ENABLE, GSTS_TRANSLATION_ENABLED)) {
        return false;
    }

    unit.live = true;
    return true;
}

bool Backend::Probe(IommuCapabilities& capabilities) {
    if (g_unit_count != 0) {
        return true; // Déjà sondée.
    }
    const std::size_t declared = x86_64::Acpi::RemappingUnitCount();
    if (declared == 0) {
        return false; // Pas de VT-d sur cette machine : ce n'est pas une erreur.
    }
    for (std::size_t index = 0; index < declared; ++index) {
        const auto* description = x86_64::Acpi::RemappingUnitAt(index);
        if (description == nullptr || description->address == 0) {
            continue;
        }

        Unit& unit = g_units[g_unit_count];
        if (StartUnit(unit, *description)) {
            ++g_unit_count;
        }
    }

    if (g_unit_count == 0) {
        return false;
    }

    capabilities = IommuCapabilities{};
    capabilities.device_address_bits = static_cast<std::uint8_t>(g_width);
    capabilities.page_sizes          = std::uint64_t{1} << Page::SHIFT;

    // Le champ ND code le nombre de domaines par un exposant : six signifie
    // soixante-cinq mille cinq cent trente-six, qui ne tient pas sur seize bits.
    // Le tronquer donnerait zéro — et un gestionnaire convaincu de ne disposer
    // d'aucun domaine.
    const std::uint64_t domains =
        std::uint64_t{1} << (4 + 2 * (g_units[0].capabilities & 0x7u));
    capabilities.max_domains =
        (domains > 0xFFFFull) ? std::uint16_t{0xFFFF}
                              : static_cast<std::uint16_t>(domains);
    capabilities.coherent_tables = g_coherent;

    return true;
}

/// Unité couvrant un périphérique donné.
[[nodiscard]] Unit* UnitFor(const IommuDevice& device) {
    // Une portée explicite l'emporte sur une unité fourre-tout : c'est
    // précisément pour cela que le firmware la déclare.
    for (std::size_t index = 0; index < g_unit_count; ++index) {
        const auto* description = x86_64::Acpi::RemappingUnitAt(index);
        if (description == nullptr ||
            description->segment != device.stream.Segment()) {
            continue;
        }

        for (std::size_t slot = 0; slot < description->scope_count; ++slot) {
            const auto& scope = description->scopes[slot];
            if (scope.kind != x86_64::Acpi::ScopeKind::Endpoint) {
                continue;
            }
            if (scope.bus == device.stream.Bus() &&
                scope.device == device.stream.Device() &&
                scope.function == device.stream.Function()) {
                return &g_units[index];
            }
        }
    }

    for (std::size_t index = 0; index < g_unit_count; ++index) {
        const auto* description = x86_64::Acpi::RemappingUnitAt(index);
        if (description != nullptr && description->include_all &&
            description->segment == device.stream.Segment()) {
            return &g_units[index];
        }
    }

    return nullptr;
}

MemoryStatus Backend::Attach(IommuDomain& domain, const IommuDevice& device) {
    aura::kernel::memory::LockGuard<aura::kernel::memory::IrqSpinlock> guard(g_lock);

    Unit* unit = UnitFor(device);
    if (unit == nullptr || !unit->live) {
        // Aucune unité ne couvre ce périphérique : il émet ses accès sans
        // filtre, et prétendre l'avoir isolé serait un mensonge.
        return lib::Err(MemoryError::InvalidDevice);
    }

    const auto table = ContextTable(*unit, device.stream.Bus());
    if (table.IsError()) {
        return lib::Err(table.Error());
    }

    TableEntry& context =
        EntriesAt(table.Value())[(device.stream.Device() << 3) |
                                 device.stream.Function()];

    // L'ordre compte : la partie haute — largeur d'adresse et domaine — doit
    // être posée avant le bit de présence, sinon le matériel peut lire une
    // entrée à moitié écrite.
    context.high = (static_cast<std::uint64_t>(domain.Id()) << 8) |
                   static_cast<std::uint64_t>(g_levels - 2);
    arch::Cache::Barrier();

    context.low = (domain.TableRoot().Value() & SecondLevel<4>::ADDRESS_MASK) |
                  CONTEXT_TRANSLATION_MULTILEVEL | CONTEXT_PRESENT;
    arch::Cache::Barrier();

    // Le matériel met en cache les entrées **absentes** quand il annonce le
    // mode de cache : sans invalidation, il continuerait de refuser un
    // périphérique qu'on vient de rattacher.
    if (!InvalidateContext(*unit, CCMD_GLOBAL, 0)) {
        return lib::Err(MemoryError::Timeout);
    }
    if (!InvalidateIotlb(*unit, IOTLB_GLOBAL, 0)) {
        return lib::Err(MemoryError::Timeout);
    }

    return {};
}

MemoryStatus Backend::Detach(IommuDomain&, const IommuDevice& device) {
    aura::kernel::memory::LockGuard<aura::kernel::memory::IrqSpinlock> guard(g_lock);

    Unit* unit = UnitFor(device);
    if (unit == nullptr || !unit->live) {
        return lib::Err(MemoryError::InvalidDevice);
    }
    if (unit->context_tables[device.stream.Bus()].IsNull()) {
        return lib::Err(MemoryError::NotMapped);
    }

    TableEntry& context =
        EntriesAt(unit->context_tables[device.stream.Bus()])
            [(device.stream.Device() << 3) | device.stream.Function()];

    // Effacer l'entrée, et non la marquer : une entrée absente fait refuser
    // tout accès, ce qui est exactement l'état voulu pour un périphérique que
    // plus aucun pilote ne réclame.
    context.low  = 0;
    context.high = 0;
    arch::Cache::Barrier();

    if (!InvalidateContext(*unit, CCMD_GLOBAL, 0)) {
        return lib::Err(MemoryError::Timeout);
    }
    if (!InvalidateIotlb(*unit, IOTLB_GLOBAL, 0)) {
        return lib::Err(MemoryError::Timeout);
    }

    return {};
}

} /* namespace */

const aura::kernel::memory::IommuOps OPS = aura::kernel::memory::MakeOps<Backend>();

static_assert(aura::kernel::memory::IommuBackend<Backend>,
              "Le backend VT-d doit satisfaire le contrat IommuBackend");

// ============================================================================
// Diagnostic
// ============================================================================
std::size_t UnitCount(void) {
    return g_unit_count;
}

std::uint64_t UnitAddress(std::size_t index) {
    if (index >= g_unit_count || g_units[index].registers == nullptr) {
        return 0;
    }
    return g_units[index].registers->Physical().Value();
}

unsigned Levels(void) {
    return g_levels;
}

unsigned AddressWidth(void) {
    return g_width;
}

std::size_t PollFaults(void) {
    std::size_t relevees = 0;

    for (std::size_t index = 0; index < g_unit_count; ++index) {
        Unit& unit = g_units[index];
        if (!unit.live) {
            continue;
        }

        const std::uint32_t status = Read32(unit, REG_FAULT_STATUS);
        if ((status & FSTS_PENDING_FAULT) == 0) {
            continue;
        }

        const std::uint64_t base  = CapFaultRegisterOffset(unit.capabilities);
        const std::uint64_t count = CapFaultRegisterCount(unit.capabilities);

        for (std::uint64_t record = 0; record < count; ++record) {
            const std::uint64_t offset = base + record * 16;

            const std::uint64_t high = Read64(unit, offset + 8);
            if ((static_cast<std::uint32_t>(high >> 32) & FRCD_FAULT) == 0) {
                continue;
            }

            const std::uint64_t low = Read64(unit, offset);

            aura::kernel::memory::DmaFault fault{};
            fault.device = aura::kernel::memory::DeviceStream{
                unit.segment, static_cast<std::uint32_t>(high & 0xFFFFu)};
            fault.address = DeviceAddress{low & ~std::uint64_t{0xFFF}};

            // Bit 62 : le type de l'accès. Zéro pour une écriture, un pour une
            // lecture — l'inverse de ce que l'intuition suggère.
            fault.access = ((high >> 62) & 1u) != 0 ? aura::kernel::memory::DmaAccess::Read
                                                    : aura::kernel::memory::DmaAccess::Write;
            fault.reason = aura::kernel::memory::DmaFaultReason::NotMapped;

            aura::kernel::memory::Iommu().ReportFault(fault);
            ++relevees;

            // Écrire un dans le bit de faute l'efface : sans cela, le même
            // enregistrement serait relu à chaque scrutation.
            Write64(unit, offset + 8, high | (std::uint64_t{FRCD_FAULT} << 32));
        }

        // Idem pour le registre d'état, dont les bits s'effacent en y écrivant un.
        Write32(unit, REG_FAULT_STATUS, status);
    }

    return relevees;
}

} /* namespace x86_64::Vtd */