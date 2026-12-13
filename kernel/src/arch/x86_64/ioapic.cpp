#include "ioapic.hpp"

#include <new>

#include "acpi.hpp"
#include "hal/io.hpp"
#include "memory/core/page.hpp"
#include "memory/mmio/mmio_mapping.hpp"
#include "memory/sync/lock_guard.hpp"
#include "memory/sync/spinlock.hpp"

namespace x86_64::IoApic {

namespace {

    namespace Page = aura::kernel::memory::Page;

    // --- Les deux seuls registres projetés ---
    constexpr std::uint64_t REG_SELECT = 0x00;
    ///< Numéro du registre visé
    constexpr std::uint64_t REG_WINDOW = 0x10;
    ///< Sa valeur
    // --- Registres atteints par cette fenêtre ---
    constexpr std::uint32_t INDEX_VERSION     = 0x01;
    constexpr std::uint32_t INDEX_REDIRECTION = 0x10;
    ///< Deux mots par ligne
    /// Bits 16..23 du registre de version : numéro de la dernière ligne.
    constexpr std::uint32_t VERSION_MAX_ENTRY_SHIFT = 16;
    constexpr std::uint32_t VERSION_MAX_ENTRY_MASK  = 0xFF;

    // --- Champs de la moitié basse d'une entrée de redirection ---
    constexpr std::uint32_t ENTRY_ACTIVE_LOW = 1u << 13;
    constexpr std::uint32_t ENTRY_LEVEL      = 1u << 15;
    constexpr std::uint32_t ENTRY_MASKED     = 1u << 16;

    /// Un IO-APIC projeté.
    struct Controller {
        std::uint64_t base     = 0;
        ///< Base virtuelle du couple sélecteur/fenêtre
        std::uint32_t gsi_base = 0;
        ///< Premier numéro global couvert
        std::uint32_t lines    = 0;
        ///< Nombre de lignes couvertes
        std::uint8_t  id       = 0;
    };

    Controller  g_controllers[Acpi::MAX_IO_APICS];
    std::size_t g_count = 0;

    /**
     * @brief Projections des IO-APIC, jamais détruites.
     *
     * Comme celle du Local APIC : un objet global à destructeur exigerait
     * `__cxa_atexit`, que le noyau ne fournit pas, et il n'y a rien à détruire.
     */
    alignas(aura::kernel::memory::MmioRegion)
        std::uint8_t g_storage[Acpi::MAX_IO_APICS][sizeof(aura::kernel::memory::MmioRegion)];

    /**
     * @brief Verrou de l'accès indirect.
     *
     * Le couple « écrire le sélecteur, lire ou écrire la fenêtre » n'est pas
     * atomique : deux cœurs qui s'y prendraient en même temps liraient chacun le
     * registre que l'autre vient de sélectionner. Un `IrqSpinlock`, parce que le
     * masquage d'une ligne peut être demandé depuis un gestionnaire
     * d'interruption — un verrou ordinaire s'y bloquerait lui-même.
     */
    aura::kernel::memory::IrqSpinlock g_lock;
    [[nodiscard]] std::uint32_t ReadLocked(const Controller& controller,
                                           std::uint32_t index) {
        HAL::IO::MmioWrite32(controller.base + REG_SELECT, index);
        return HAL::IO::MmioRead32(controller.base + REG_WINDOW);
    }

    void WriteLocked(const Controller& controller, std::uint32_t index,
                     std::uint32_t value) {
        HAL::IO::MmioWrite32(controller.base + REG_SELECT, index);
        HAL::IO::MmioWrite32(controller.base + REG_WINDOW, value);
    }

    /// L'IO-APIC couvrant @p gsi, ou nullptr si aucun ne le fait.
    [[nodiscard]] Controller* Find(std::uint32_t gsi) {
        for (std::size_t index = 0; index < g_count; ++index) {
            Controller& controller = g_controllers[index];
            if (gsi >= controller.gsi_base &&
                gsi < controller.gsi_base + controller.lines) {
                return &controller;
            }
        }
        return nullptr;
    }

    /// Change le bit de masque d'une ligne sans toucher au reste de son entrée.
    void SetMask(std::uint32_t gsi, bool masked) {
        const aura::kernel::memory::LockGuard guard(g_lock);

        Controller* controller = Find(gsi);
        if (controller == nullptr) {
            return;
        }

        const std::uint32_t entry =
            INDEX_REDIRECTION + 2u * (gsi - controller->gsi_base);

        // Lecture-modification-écriture : le vecteur et le destinataire posés par
        // `Route` doivent survivre à un simple masquage.
        std::uint32_t low = ReadLocked(*controller, entry);
        low = masked ? (low | ENTRY_MASKED) : (low & ~ENTRY_MASKED);
        WriteLocked(*controller, entry, low);
    }

} /* namespace */

bool Init(void) {
    if (g_count != 0) {
        return true;
    }

    const std::size_t declared = Acpi::IoApicCount();

    for (std::size_t index = 0; index < declared && index < Acpi::MAX_IO_APICS;
         ++index) {
        const Acpi::IoApicDescription description = Acpi::IoApicAt(index);
        if (description.address == 0) {
            continue;
        }

        // MemoryType::Device obligatoire : l'accès indirect exige que les deux
        // écritures parviennent au contrôleur dans l'ordre, et non fusionnées.
        auto region = aura::kernel::memory::MapDevice(
            aura::kernel::memory::PhysicalAddress{description.address}, Page::SIZE,
            "io apic");
        if (region.IsError()) {
            continue;
        }

        auto* mapped = new (static_cast<void*>(g_storage[g_count]))
            aura::kernel::memory::MmioRegion(
                static_cast<aura::kernel::memory::MmioRegion&&>(region.Value()));

        // Le verrou est pris ici aussi. Aucun autre cœur ne tourne encore — la
        // bascule du PIC vers l'IO-APIC précède leur réveil — mais les fonctions
        // s'appellent `...Locked` et promettent donc une précondition. La
        // respecter coûte une prise de verrou non contendue, une fois par
        // contrôleur, et évite qu'un lecteur ait à redécouvrir que l'exception
        // était sans conséquence.
        const aura::kernel::memory::LockGuard guard(g_lock);
        Controller controller{};
        controller.base     = mapped->Base().Value();
        controller.gsi_base = description.gsi_base;
        controller.id       = description.id;

        // Le registre de version porte le numéro de la **dernière** ligne : le
        // nombre de lignes vaut donc un de plus.
        const std::uint32_t version = ReadLocked(controller, INDEX_VERSION);
        controller.lines =
            ((version >> VERSION_MAX_ENTRY_SHIFT) & VERSION_MAX_ENTRY_MASK) + 1;

        // Un contrôleur qui n'annonce aucune ligne exploitable est ignoré plutôt
        // que gardé : une entrée absurde ferait router dans le vide.
        if (controller.lines == 0 || controller.lines > 256) {
            continue;
        }

        // Tout au repos : c'est à chaque pilote de réclamer sa ligne. Une entrée
        // laissée dans l'état où le firmware l'a abandonnée pourrait délivrer un
        // vecteur sans gestionnaire dès la première interruption.
        for (std::uint32_t line = 0; line < controller.lines; ++line) {
            WriteLocked(controller, INDEX_REDIRECTION + 2u * line, ENTRY_MASKED);
            WriteLocked(controller, INDEX_REDIRECTION + 2u * line + 1u, 0);
        }

        g_controllers[g_count] = controller;
        ++g_count;
    }

    return g_count != 0;
}

bool IsAvailable(void) {
    return g_count != 0;
}

bool Route(std::uint32_t gsi, std::uint8_t vector, std::uint32_t destination,
           bool level, bool active_low) {
    const aura::kernel::memory::LockGuard guard(g_lock);

    Controller* controller = Find(gsi);
    if (controller == nullptr) {
        return false;
    }

    const std::uint32_t entry =
        INDEX_REDIRECTION + 2u * (gsi - controller->gsi_base);

    std::uint32_t low = vector;
    // mode de livraison « fixe », destination physique : les deux valent zéro.
    if (active_low) {
        low |= ENTRY_ACTIVE_LOW;
    }
    if (level) {
        low |= ENTRY_LEVEL;
    }
    low |= ENTRY_MASKED;
    // Router n'est pas autorisé.
    // Le destinataire d'abord, la moitié basse ensuite : c'est elle qui porte le
    // masque, et l'ordre inverse ouvrirait brièvement la ligne vers l'ancien.
    WriteLocked(*controller, entry + 1u, destination << 24);
    WriteLocked(*controller, entry, low);
    return true;
}

void Mask(std::uint32_t gsi) {
    SetMask(gsi, true);
}

void Unmask(std::uint32_t gsi) {
    SetMask(gsi, false);
}

std::uint32_t LineCount(void) {
    std::uint32_t total = 0;
    for (std::size_t index = 0; index < g_count; ++index) {
        total += g_controllers[index].lines;
    }
    return total;
}

std::uint32_t ControllerCount(void) {
    return static_cast<std::uint32_t>(g_count);
}

} /* namespace x86_64::IoApic */