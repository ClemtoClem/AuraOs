/**
 * @file amdvi.cpp
 * @brief AMD-Vi : Device Table, anneau de commandes, invalidations.
 */
#include "amdvi.hpp"

#include "acpi.hpp"
#include "arch/current_cache.hpp"
#include "hal/timer.hpp"
#include "kernel/memory.hpp"
#include "memory/mmio/mmio_mapping.hpp"
#include "memory/sync/lock_guard.hpp"
#include "memory/sync/spinlock.hpp"
#include "memory/vmm/page_table_walker.hpp"

namespace x86_64::AmdVi {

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
using aura::kernel::memory::Order;
using aura::kernel::memory::PageTableRoot;
using aura::kernel::memory::PhysicalAddress;
namespace Page = aura::kernel::memory::Page;
namespace lib  = aura::kernel::lib;

namespace {

    // ========================================================================
    // Registres
    // ========================================================================
    constexpr std::uint64_t REG_DEVICE_TABLE   = 0x0000;
    constexpr std::uint64_t REG_COMMAND_BUFFER = 0x0008;
    constexpr std::uint64_t REG_EVENT_BUFFER   = 0x0010;
    constexpr std::uint64_t REG_CONTROL        = 0x0018;
    constexpr std::uint64_t REG_EXTENDED       = 0x0030;
    constexpr std::uint64_t REG_COMMAND_HEAD   = 0x2000;
    constexpr std::uint64_t REG_COMMAND_TAIL   = 0x2008;
    constexpr std::uint64_t REG_EVENT_HEAD     = 0x2010;
    constexpr std::uint64_t REG_EVENT_TAIL     = 0x2018;

    /// Les registres d'anneau vivent à 0x2000 : la fenêtre doit les couvrir.
    constexpr std::uint64_t REGISTER_WINDOW = 0x4000;

    // --- Bits du registre de contrôle ---
    constexpr std::uint64_t CONTROL_IOMMU_ENABLE   = 1ull << 0;
    constexpr std::uint64_t CONTROL_EVENT_LOG      = 1ull << 2;
    constexpr std::uint64_t CONTROL_COHERENT       = 1ull << 10;
    constexpr std::uint64_t CONTROL_COMMAND_BUFFER = 1ull << 12;

    // --- Commandes ---
    constexpr std::uint32_t COMMAND_COMPLETION_WAIT = 0x01;
    constexpr std::uint32_t COMMAND_INVALIDATE_DTE  = 0x02;
    constexpr std::uint32_t COMMAND_INVALIDATE_PAGES = 0x03;

    /// Bit 0 du premier mot d'une attente : « écrire la valeur en mémoire ».
    constexpr std::uint32_t COMPLETION_STORE = 0x01;

    /// Anneau de 512 commandes de seize octets.
    constexpr std::uint64_t RING_BYTES   = 8192;
    constexpr std::uint64_t RING_ENTRIES = RING_BYTES / 16;

    /// Encodage de la taille d'anneau, dans les bits 59:56 du registre.
    constexpr std::uint64_t RING_SIZE_ENCODING = 9ull << 56;

    /// Un BDF tient sur seize bits : la Device Table en compte autant d'entrées.
    constexpr std::uint64_t DEVICE_TABLE_ENTRIES = 65536;
    constexpr std::uint64_t DEVICE_ENTRY_BYTES   = 32;
    constexpr std::uint64_t DEVICE_TABLE_BYTES   =
        DEVICE_TABLE_ENTRIES * DEVICE_ENTRY_BYTES;

    /// Délai accordé à une commande d'attente.
    constexpr std::uint64_t COMPLETION_TIMEOUT_NS = 1'000'000;

    // --- Device Table Entry ---
    constexpr std::uint64_t DTE_VALID            = 1ull << 0;
    constexpr std::uint64_t DTE_TRANSLATION_VALID = 1ull << 1;
    constexpr std::uint64_t DTE_READ             = 1ull << 61;
    constexpr std::uint64_t DTE_WRITE            = 1ull << 62;
    constexpr std::uint64_t DTE_ADDRESS_MASK     = 0x000F'FFFF'FFFF'F000ull;

    // ========================================================================
    // Format des tables hôtes
    // ========================================================================
    /**
     * @brief Encodage d'une entrée de table hôte AMD.
     *
     * Il diffère de celui d'Intel autant que de celui du processeur. Le point
     * qui n'a aucun équivalent ailleurs : **les bits 11:9 portent le numéro du
     * niveau désigné**. Une entrée de page les met à zéro ; une entrée de
     * répertoire y inscrit le niveau de la table qu'elle désigne. Se tromper
     * fait descendre le matériel d'un cran de trop ou de trop peu, et la
     * traduction tombe alors sur de la mémoire quelconque.
     */
    template <unsigned LevelCount>
    struct HostFormat {
        using Entry      = std::uint64_t;
        using Address    = DeviceAddress;
        using Attributes = DmaPermissions;

        static constexpr unsigned LEVELS = LevelCount;

        static constexpr Entry PRESENT = 1ull << 0;
        static constexpr Entry READ    = 1ull << 61;
        static constexpr Entry WRITE   = 1ull << 62;

        static constexpr Entry ADDRESS_MASK = 0x000F'FFFF'FFFF'F000ull;
        static constexpr unsigned NEXT_LEVEL_SHIFT = 9;
        static constexpr Entry NEXT_LEVEL_MASK = 0x7ull << NEXT_LEVEL_SHIFT;

        static constexpr Entry EmptyEntry() { return 0; }

        static constexpr bool IsValid(Entry entry) { return (entry & PRESENT) != 0; }

        /// Le niveau désigné vaut zéro : l'entrée décrit une page, non une table.
        static constexpr bool IsLeaf(Entry entry, unsigned) {
            return ((entry >> NEXT_LEVEL_SHIFT) & 0x7ull) == 0;
        }

        static constexpr PhysicalAddress AddressOf(Entry entry, unsigned) {
            return PhysicalAddress{entry & ADDRESS_MASK};
        }

        /**
         * @brief Entrée désignant la table du niveau inférieur.
         *
         * Le matériel numérote ses niveaux à l'envers du parcoureur : celui-ci
         * appelle zéro la racine, AMD l'appelle `LEVELS`. La table désignée par
         * une entrée du niveau `level` est donc de niveau `LEVELS - 1 - level`.
         */
        static constexpr Entry MakeTable(PhysicalAddress physical, unsigned level) {
            const std::uint64_t next = LEVELS - 1 - level;
            return (physical.Value() & ADDRESS_MASK) |
                   ((next & 0x7ull) << NEXT_LEVEL_SHIFT) | PRESENT | READ | WRITE;
        }

        static constexpr Entry MakeLeaf(PhysicalAddress physical,
                                        Attributes permissions, unsigned) {
            Entry entry = (physical.Value() & ADDRESS_MASK) | PRESENT;

            if (aura::kernel::memory::IsReadable(permissions)) {
                entry |= READ;
            }
            if (aura::kernel::memory::IsWritable(permissions)) {
                entry |= WRITE;
            }
            return entry; // Niveau désigné nul : c'est une page.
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

        static constexpr bool Accepts(Attributes permissions) {
            return permissions != DmaPermissions::None;
        }

        /// Les grandes pages d'AMD s'encodent par une suite d'entrées identiques
        /// et non par un bit : le parcoureur ne sait pas les produire.
        static constexpr bool SupportsLeafAt(unsigned) { return false; }
        static constexpr bool IsAddressValid(Address) { return true; }

        /// Voir la note du format VT-d : l'invalidation est faite en bloc par le
        /// domaine, une commande d'anneau par plage et non par page.
        static void InvalidatePage(Address) {}
        static void Barrier() { arch::Cache::Barrier(); }
    };

    using Walker4 = aura::kernel::memory::PageTableWalker<HostFormat<4>>;

    // ========================================================================
    // État d'une unité
    // ========================================================================
    struct [[gnu::packed]] Command {
        std::uint32_t word[4];
    };

    struct Unit {
        MmioRegion* registers = nullptr;
        alignas(MmioRegion) std::uint8_t storage[sizeof(MmioRegion)]{};

        std::uint64_t extended = 0;
        std::uint16_t segment  = 0;

        PhysicalAddress device_table{};
        PhysicalAddress commands{};
        PhysicalAddress events{};

        /// Sémaphore d'achèvement : le matériel y écrit la valeur demandée quand
        /// toutes les commandes précédentes ont pris effet.
        PhysicalAddress semaphore{};
        std::uint64_t   sequence = 0;

        std::uint64_t tail = 0; ///< Décalage d'écriture dans l'anneau
        bool          live = false;
    };

    Unit g_units[x86_64::Acpi::MAX_REMAPPING_UNITS]{};
    std::size_t g_unit_count = 0;

    unsigned g_levels = 0;
    unsigned g_width  = 0;

    aura::kernel::memory::IrqSpinlock g_lock;

    // ========================================================================
    // Accès
    // ========================================================================
    [[nodiscard]] std::uint64_t Read64(const Unit& unit, std::uint64_t offset) {
        return unit.registers->At<std::uint64_t>(offset).Read();
    }

    void Write64(const Unit& unit, std::uint64_t offset, std::uint64_t value) {
        unit.registers->At<std::uint64_t>(offset).Write(value);
    }

    [[nodiscard]] MemoryResult<PhysicalAddress> AllocateZeroed(Order order) {
        auto& frames = aura::kernel::memory::PhysicalMemory();

        const auto block = frames.AllocateOrder(order);
        if (block.IsError()) {
            return lib::Err(block.Error());
        }

        memset(aura::kernel::memory::DirectPointer<void>(block.Value().Address()), 0,
               static_cast<std::size_t>(Page::SIZE << order));

        return lib::Ok(block.Value().Address());
    }

    // ========================================================================
    // Anneau de commandes
    // ========================================================================
    /**
     * @brief Publie une commande et avance la queue.
     *
     * L'anneau est plein quand la queue rejoindrait la tête. Écrire quand même
     * écraserait une commande que le matériel n'a pas encore lue : on attend
     * plutôt qu'il avance.
     */
    [[nodiscard]] bool Publish(Unit& unit, const Command& command) {
        const std::uint64_t next = (unit.tail + 16) % RING_BYTES;

        // Attente bornée d'une place libre.
        constexpr unsigned MAXIMUM_SPINS = 1'000'000;
        for (unsigned spin = 0; next == (Read64(unit, REG_COMMAND_HEAD) % RING_BYTES);
             ++spin) {
            if (spin >= MAXIMUM_SPINS) {
                return false;
            }
        }

        auto* ring = aura::kernel::memory::DirectPointer<std::uint8_t>(unit.commands);
        auto* slot = reinterpret_cast<Command*>(ring + unit.tail);
        *slot = command;
        // La commande doit avoir atteint la mémoire avant que la queue ne
        // l'annonce : le matériel lit l'une après l'autre.
        arch::Cache::Barrier();
        unit.tail = next;
        Write64(unit, REG_COMMAND_TAIL, unit.tail);
        return true;
    }

    /**
     * @brief Publie une commande d'attente et guette son effet **en mémoire**.
     *
     * C'est le point où AMD diffère le plus d'Intel. Chez Intel, on attend qu'un
     * bit de registre s'efface ; ici, le matériel écrit une valeur convenue à
     * une adresse convenue quand toutes les commandes précédentes ont pris
     * effet. Considérer l'invalidation faite sans cette attente laisserait le
     * périphérique traduire d'après des tables qu'on vient de défaire.
     */
    [[nodiscard]] bool WaitForCompletion(Unit& unit) {
        ++unit.sequence;
        const std::uint64_t expected = unit.sequence;

        auto* cell = aura::kernel::memory::DirectPointer<volatile std::uint64_t>(
            unit.semaphore);
        *cell = 0;
        arch::Cache::Barrier();
        Command command{};
        command.word[0] = static_cast<std::uint32_t>(unit.semaphore.Value()) |
                          COMPLETION_STORE;
        command.word[1] = static_cast<std::uint32_t>(unit.semaphore.Value() >> 32) |
                          (COMMAND_COMPLETION_WAIT << 28);
        command.word[2] = static_cast<std::uint32_t>(expected);
        command.word[3] = static_cast<std::uint32_t>(expected >> 32);

        if (!Publish(unit, command)) {
            return false;
        }

        const std::uint64_t frequency = HAL::Timer::CounterFrequency();
        const std::uint64_t start     = HAL::Timer::Counter();
        constexpr std::uint64_t NANOSECONDS_PER_SECOND = 1'000'000'000ull;
        constexpr unsigned MAXIMUM_SPINS = 10'000'000;

        for (unsigned spin = 0;; ++spin) {
            if (*cell == expected) {
                return true;
            }

            if (frequency == 0) {
                if (spin >= MAXIMUM_SPINS) {
                    return false;
                }
                continue;
            }

            const std::uint64_t elapsed = HAL::Timer::Counter() - start;
            const std::uint64_t nanoseconds =
                (elapsed / frequency) * NANOSECONDS_PER_SECOND +
                ((elapsed % frequency) * NANOSECONDS_PER_SECOND) / frequency;

            if (nanoseconds > COMPLETION_TIMEOUT_NS) {
                return false;
            }
        }
    }

    [[nodiscard]] bool InvalidateDeviceEntry(Unit& unit, std::uint16_t bdf) {
        Command command{};
        command.word[0] = bdf;
        command.word[1] = COMMAND_INVALIDATE_DTE << 28;

        return Publish(unit, command) && WaitForCompletion(unit);
    }

    /**
     * @brief Invalide toutes les traductions d'un domaine.
     *
     * L'adresse porte à la fois la plage et son étendue : bit 0 posé signifie
     * « toute l'étendue que les bits hauts décrivent ». La valeur employée ici
     * couvre l'espace entier, ce qui est le grain le plus grossier — et le seul
     * qui soit sûr sans connaître les tailles de page que l'unité accepte.
     */
    [[nodiscard]] bool InvalidatePages(Unit& unit, std::uint16_t domain) {
        constexpr std::uint64_t WHOLE_SPACE = 0x7FFF'FFFF'FFFF'F000ull | 0x1ull;

        Command command{};
        command.word[1] = domain | (COMMAND_INVALIDATE_PAGES << 28);
        command.word[2] = static_cast<std::uint32_t>(WHOLE_SPACE);
        command.word[3] = static_cast<std::uint32_t>(WHOLE_SPACE >> 32);

        return Publish(unit, command) && WaitForCompletion(unit);
    }

    [[nodiscard]] MemoryStatus InvalidateDomain(std::uint16_t domain) {
        aura::kernel::memory::LockGuard<aura::kernel::memory::IrqSpinlock> guard(g_lock);

        for (std::size_t index = 0; index < g_unit_count; ++index) {
            Unit& unit = g_units[index];
            if (unit.live && !InvalidatePages(unit, domain)) {
                return lib::Err(MemoryError::Timeout);
            }
        }
        return {};
    }

    [[nodiscard]] std::uint64_t* DeviceEntry(Unit& unit, std::uint16_t bdf) {
        auto* table = aura::kernel::memory::DirectPointer<std::uint64_t>(unit.device_table);
        return table + static_cast<std::size_t>(bdf) * 4;
    }

    [[nodiscard]] PageTableRoot RootOf(const IommuDomain& domain) {
        return PageTableRoot{domain.TableRoot(), domain.Id()};
    }

    /// Unité couvrant un périphérique. AMD ne déclare pas de portées : une seule
    /// unité par segment couvre tout ce qui s'y trouve.
    [[nodiscard]] Unit* UnitFor(const IommuDevice& device) {
        for (std::size_t index = 0; index < g_unit_count; ++index) {
            if (g_units[index].live &&
                g_units[index].segment == device.stream.Segment()) {
                return &g_units[index];
            }
        }
        return nullptr;
    }

} /* namespace */

// ============================================================================
// Contrat IommuBackend
// ============================================================================
namespace {

struct Backend {
    static const char* Name() { return "AMD-Vi"; }

    static bool Probe(IommuCapabilities& capabilities);

    static MemoryStatus CreateDomain(IommuDomain& domain) {
        auto& frames = aura::kernel::memory::PhysicalMemory();

        const auto root = Walker4::CreateRoot(frames);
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
        Walker4::DestroyRoot(RootOf(domain), aura::kernel::memory::PhysicalMemory());
        domain.SetTableRoot(PhysicalAddress{});
    }

    static MemoryStatus Map(IommuDomain& domain, DeviceAddress device,
                            PhysicalAddress physical, std::uint64_t bytes,
                            DmaPermissions permissions) {
        return Walker4::Map(RootOf(domain), device, physical, bytes, permissions,
                            aura::kernel::memory::PhysicalMemory());
    }

    static MemoryStatus Unmap(IommuDomain& domain, DeviceAddress device,
                              std::uint64_t bytes) {
        return Walker4::Unmap(RootOf(domain), device, bytes);
    }

    static MemoryStatus Protect(IommuDomain& domain, DeviceAddress device,
                                std::uint64_t bytes, DmaPermissions permissions) {
        return Walker4::Protect(RootOf(domain), device, bytes, permissions);
    }

    static lib::Option<PhysicalAddress> Translate(const IommuDomain& domain,
                                                  DeviceAddress device) {
        return Walker4::Translate(RootOf(domain), device);
    }

    static MemoryStatus Attach(IommuDomain& domain, const IommuDevice& device);
    static MemoryStatus Detach(IommuDomain& domain, const IommuDevice& device);

    static MemoryStatus Invalidate(IommuDomain& domain, DeviceRange) {
        return InvalidateDomain(domain.Id());
    }

    static MemoryStatus InvalidateAll(IommuDomain& domain) {
        return InvalidateDomain(domain.Id());
    }
};

[[nodiscard]] bool StartUnit(Unit& unit, const x86_64::Acpi::AmdRemappingUnit& declared) {
    auto window = aura::kernel::memory::MapDevice(PhysicalAddress{declared.address},
                                            REGISTER_WINDOW, "amd-vi");
    if (window.IsError()) {
        return false;
    }

    unit.registers = new (static_cast<void*>(unit.storage))
        MmioRegion(static_cast<MmioRegion&&>(window.Value()));

    unit.extended = Read64(unit, REG_EXTENDED);
    unit.segment  = declared.segment;

    // --- Device Table : deux mébioctets d'un seul tenant ---
    //
    // Nulle, elle interdit tout : une entrée dont le bit de validité est à zéro
    // fait refuser le périphérique. C'est la fermeture par défaut, obtenue sans
    // rien écrire.
    const auto table = AllocateZeroed(9); // 512 trames = 2 Mio
    if (table.IsError()) {
        return false;
    }
    unit.device_table = table.Value();

    const auto commands = AllocateZeroed(1); // 2 trames = 8 Kio
    if (commands.IsError()) {
        return false;
    }
    unit.commands = commands.Value();

    const auto events = AllocateZeroed(1);
    if (events.IsError()) {
        return false;
    }
    unit.events = events.Value();

    const auto semaphore = AllocateZeroed(0);
    if (semaphore.IsError()) {
        return false;
    }
    unit.semaphore = semaphore.Value();

    // --- Programmation ---
    //
    // Le registre de Device Table porte l'adresse et, dans ses bits bas, la
    // taille exprimée en pages moins une.
    Write64(unit, REG_DEVICE_TABLE,
            (unit.device_table.Value() & DTE_ADDRESS_MASK) |
                ((DEVICE_TABLE_BYTES >> 12) - 1));

    Write64(unit, REG_COMMAND_BUFFER,
            (unit.commands.Value() & DTE_ADDRESS_MASK) | RING_SIZE_ENCODING);
    Write64(unit, REG_EVENT_BUFFER,
            (unit.events.Value() & DTE_ADDRESS_MASK) | RING_SIZE_ENCODING);

    Write64(unit, REG_COMMAND_HEAD, 0);
    Write64(unit, REG_COMMAND_TAIL, 0);
    Write64(unit, REG_EVENT_HEAD, 0);
    Write64(unit, REG_EVENT_TAIL, 0);
    unit.tail = 0;

    // L'anneau doit être actif **avant** l'unité : sinon la première commande
    // publiée ne serait jamais lue, et l'attente d'achèvement expirerait.
    std::uint64_t control = Read64(unit, REG_CONTROL);
    control |= CONTROL_COMMAND_BUFFER | CONTROL_EVENT_LOG | CONTROL_COHERENT;
    Write64(unit, REG_CONTROL, control);

    control |= CONTROL_IOMMU_ENABLE;
    Write64(unit, REG_CONTROL, control);

    // Vérification : l'unité doit relire ce qu'on lui a écrit. Une unité absente
    // rend des uns partout, ou des zéros.
    if ((Read64(unit, REG_CONTROL) & CONTROL_IOMMU_ENABLE) == 0) {
        return false;
    }

    unit.live = true;

    // Les caches peuvent contenir des entrées d'un firmware qui aurait déjà
    // activé l'unité.
    if (!InvalidatePages(unit, 0)) {
        unit.live = false;
        return false;
    }

    return true;
}

bool Backend::Probe(IommuCapabilities& capabilities) {
    if (g_unit_count != 0) {
        return true;
    }

    const std::size_t declared = x86_64::Acpi::AmdUnitCount();
    if (declared == 0) {
        return false; // Pas d'AMD-Vi : ce n'est pas une erreur.
    }

    for (std::size_t index = 0; index < declared; ++index) {
        const auto* description = x86_64::Acpi::AmdUnitAt(index);
        if (description == nullptr || description->address == 0) {
            continue;
        }

        Unit& unit = g_units[g_unit_count];
        if (StartUnit(unit, *description)) {
            if (g_width == 0) {
                // L'IVRS annonce la largeur ; quatre niveaux couvrent 48 bits,
                // qui est ce que le format instancié sait traduire.
                g_levels = 4;
                g_width  = (description->physical_bits >= 48)
                               ? 48u
                               : description->physical_bits;
            }
            ++g_unit_count;
        }
    }

    if (g_unit_count == 0) {
        return false;
    }

    capabilities = IommuCapabilities{};
    capabilities.device_address_bits = static_cast<std::uint8_t>(g_width);
    capabilities.page_sizes          = std::uint64_t{1} << Page::SHIFT;
    capabilities.max_domains         = 0xFFFF;
    capabilities.coherent_tables     = true;

    return true;
}

MemoryStatus Backend::Attach(IommuDomain& domain, const IommuDevice& device) {
    aura::kernel::memory::LockGuard<aura::kernel::memory::IrqSpinlock> guard(g_lock);

    Unit* unit = UnitFor(device);
    if (unit == nullptr || !unit->live) {
        return lib::Err(MemoryError::InvalidDevice);
    }

    const auto bdf = static_cast<std::uint16_t>(device.stream.Value() & 0xFFFFu);
    std::uint64_t* entry = DeviceEntry(*unit, bdf);

    // Le domaine et la racine sont posés avant le bit de validité : le matériel
    // peut lire l'entrée à tout moment, et une entrée valide à moitié écrite lui
    // ferait consulter des tables qui n'existent pas.
    entry[1] = domain.Id();
    entry[2] = 0;
    entry[3] = 0;
    arch::Cache::Barrier();

    entry[0] = (domain.TableRoot().Value() & DTE_ADDRESS_MASK) |
               (static_cast<std::uint64_t>(g_levels) << 9) | DTE_TRANSLATION_VALID |
               DTE_READ | DTE_WRITE | DTE_VALID;
    arch::Cache::Barrier();

    if (!InvalidateDeviceEntry(*unit, bdf)) {
        return lib::Err(MemoryError::Timeout);
    }
    if (!InvalidatePages(*unit, domain.Id())) {
        return lib::Err(MemoryError::Timeout);
    }

    return {};
}

MemoryStatus Backend::Detach(IommuDomain& domain, const IommuDevice& device) {
    aura::kernel::memory::LockGuard<aura::kernel::memory::IrqSpinlock> guard(g_lock);

    Unit* unit = UnitFor(device);
    if (unit == nullptr || !unit->live) {
        return lib::Err(MemoryError::InvalidDevice);
    }

    const auto bdf = static_cast<std::uint16_t>(device.stream.Value() & 0xFFFFu);
    std::uint64_t* entry = DeviceEntry(*unit, bdf);

    // Entrée nulle : le bit de validité tombe, et le matériel refuse tout accès
    // de ce périphérique. C'est l'état voulu pour un périphérique que plus aucun
    // pilote ne réclame.
    entry[0] = 0;
    entry[1] = 0;
    entry[2] = 0;
    entry[3] = 0;
    arch::Cache::Barrier();

    if (!InvalidateDeviceEntry(*unit, bdf)) {
        return lib::Err(MemoryError::Timeout);
    }
    if (!InvalidatePages(*unit, domain.Id())) {
        return lib::Err(MemoryError::Timeout);
    }

    return {};
}

} /* namespace */

const aura::kernel::memory::IommuOps OPS = aura::kernel::memory::MakeOps<Backend>();

static_assert(aura::kernel::memory::IommuBackend<Backend>,
              "Le backend AMD-Vi doit satisfaire le contrat IommuBackend");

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

std::size_t PollEvents(void) {
    aura::kernel::memory::LockGuard<aura::kernel::memory::IrqSpinlock> guard(g_lock);

    std::size_t relevees = 0;

    for (std::size_t index = 0; index < g_unit_count; ++index) {
        Unit& unit = g_units[index];
        if (!unit.live) {
            continue;
        }

        const std::uint64_t tail = Read64(unit, REG_EVENT_TAIL) % RING_BYTES;
        std::uint64_t       head = Read64(unit, REG_EVENT_HEAD) % RING_BYTES;

        const auto* ring = aura::kernel::memory::DirectPointer<const std::uint8_t>(
            unit.events);

        while (head != tail && relevees < RING_ENTRIES) {
            const auto* words = reinterpret_cast<const std::uint32_t*>(ring + head);

            aura::kernel::memory::DmaFault fault{};
            fault.device = aura::kernel::memory::DeviceStream{
                unit.segment, static_cast<std::uint32_t>(words[0] & 0xFFFFu)};
            fault.address = DeviceAddress{
                (static_cast<std::uint64_t>(words[3]) << 32) | words[2]};
            fault.access  = aura::kernel::memory::DmaAccess::Unknown;
            fault.reason  = aura::kernel::memory::DmaFaultReason::NotMapped;

            aura::kernel::memory::Iommu().ReportFault(fault);
            ++relevees;

            head = (head + 16) % RING_BYTES;
        }

        // Avancer la tête rend les emplacements au matériel ; sans cela,
        // l'anneau se remplirait et les événements suivants seraient perdus.
        Write64(unit, REG_EVENT_HEAD, head);
    }

    return relevees;
}

} /* namespace x86_64::AmdVi */