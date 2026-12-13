#include "hpet.hpp"

#include <new>

#include "acpi.hpp"
#include "hal/io.hpp"
#include "memory/core/page.hpp"
#include "memory/mmio/mmio_mapping.hpp"

namespace x86_64::Hpet {

namespace {

    namespace Page = aura::kernel::memory::Page;

    // --- Registres, en décalage depuis la base du bloc ---
    constexpr std::uint64_t REG_CAPABILITIES  = 0x000; ///< Identité et période
    constexpr std::uint64_t REG_CONFIGURATION = 0x010;
    constexpr std::uint64_t REG_MAIN_COUNTER  = 0x0F0;

    /// Bit 0 de la configuration : le compteur principal avance.
    constexpr std::uint64_t CONFIG_ENABLE = 1ull << 0;

    /**
     * @brief Bit 1 : « legacy replacement routing ».
     *
     * Il détourne l'IRQ 0 et l'IRQ 8 vers les comparateurs du HPET. C'est
     * précisément ce qu'il ne faut pas ici : l'IRQ 0 porte le tick du PIT, dont
     * l'horloge murale dépend. On l'efface explicitement plutôt que d'espérer
     * que le firmware l'ait laissé à zéro.
     */
    constexpr std::uint64_t CONFIG_LEGACY_ROUTING = 1ull << 1;

    /// Période d'un battement, en femtosecondes : bits 63..32 des capacités.
    constexpr std::uint32_t CAPABILITIES_PERIOD_SHIFT = 32;

    /**
     * @brief Bornes de la période, imposées par la spécification.
     *
     * Une période nulle ferait diviser par zéro ; une période supérieure à cent
     * nanosecondes signifierait un compteur plus grossier que le PIT, ce qui
     * n'aurait aucun intérêt et trahirait surtout une lecture erronée.
     */
    constexpr std::uint64_t MAX_PERIOD_FS = 100'000'000; // 100 ns
    constexpr std::uint64_t FEMTOSECONDS_PER_SECOND = 1'000'000'000'000'000ull;

    std::uint64_t g_base      = 0;
    std::uint64_t g_frequency = 0;

    /// Projection du bloc de registres, jamais détruite — voir `lapic.cpp`.
    alignas(aura::kernel::memory::MmioRegion)
        std::uint8_t g_storage[sizeof(aura::kernel::memory::MmioRegion)];

} /* namespace */

bool Init(void) {
    if (g_base != 0) {
        return true;
    }

    const std::uint64_t physical = Acpi::HpetAddress();
    if (physical == 0) {
        // Le firmware ne déclare pas de HPET : la machine n'en a pas.
        return false;
    }

    auto region = aura::kernel::memory::MapDevice(
        aura::kernel::memory::PhysicalAddress{physical}, Page::SIZE, "hpet");
    if (region.IsError()) {
        return false;
    }

    auto* mapped = new (static_cast<void*>(g_storage)) aura::kernel::memory::MmioRegion(
        static_cast<aura::kernel::memory::MmioRegion&&>(region.Value()));
    const std::uint64_t base = mapped->Base().Value();

    // La période est le seul champ des capacités dont on ait l'usage : elle donne
    // la cadence, et donc la conversion en nanosecondes.
    const std::uint64_t capabilities = HAL::IO::MmioRead64(base + REG_CAPABILITIES);
    const std::uint64_t period_fs    = capabilities >> CAPABILITIES_PERIOD_SHIFT;

    if (period_fs == 0 || period_fs > MAX_PERIOD_FS) {
        // Matériel absent, mal décrit, ou lecture qui n'a rien donné. Mieux vaut
        // renoncer que publier une horloge fausse.
        return false;
    }

    g_frequency = FEMTOSECONDS_PER_SECOND / period_fs;

    // Compteur en marche, routage hérité explicitement coupé.
    std::uint64_t configuration = HAL::IO::MmioRead64(base + REG_CONFIGURATION);
    configuration &= ~CONFIG_LEGACY_ROUTING;
    configuration |= CONFIG_ENABLE;
    HAL::IO::MmioWrite64(base + REG_CONFIGURATION, configuration);

    g_base = base;
    return true;
}

bool IsAvailable(void) {
    return g_base != 0;
}

std::uint64_t Counter(void) {
    // Une seule lecture de soixante-quatre bits : le compteur est atomique de ce
    // point de vue sur x86_64, et il n'y a donc pas à se prémunir de la
    // demi-lecture qui guette les compteurs 32 bits.
    return (g_base != 0) ? HAL::IO::MmioRead64(g_base + REG_MAIN_COUNTER) : 0;
}

std::uint64_t Frequency(void) {
    return g_frequency;
}

} /* namespace x86_64::Hpet */