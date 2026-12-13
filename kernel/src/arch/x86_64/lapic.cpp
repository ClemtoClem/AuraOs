#include "lapic.hpp"

#include <new>

#include "acpi.hpp"
#include "hal/io.hpp"
#include "memory/core/page.hpp"
#include "memory/mmio/mmio_mapping.hpp"

namespace x86_64::LocalApic {

namespace {

    namespace Page = aura::kernel::memory::Page;

    /// Base virtuelle des registres, nulle tant que `Map` n'a pas réussi.
    std::uint64_t g_base = 0;

    /**
     * @brief Projection des registres du Local APIC.
     *
     * Bâtie par placement new dans un tampon brut, et **jamais détruite**. Un
     * objet global à destructeur exigerait `__cxa_atexit`, que le noyau ne
     * fournit pas — et il n'y a de toute façon rien à détruire : relâcher cette
     * projection démapperait des registres dont le noyau se sert en permanence.
     */
    alignas(aura::kernel::memory::MmioRegion)
        std::uint8_t g_storage[sizeof(aura::kernel::memory::MmioRegion)];

} /* namespace */

bool Map(void) {
    if (g_base != 0) {
        return true;
    }

    const std::uint64_t physical = Acpi::LocalApicAddress();
    if (physical == 0) {
        return false;
    }

    // MapDevice impose MemoryType::Device. Projeter des registres en mémoire
    // normale autoriserait le processeur à fusionner deux écritures ou à les
    // réordonner, et une commande inter-processeurs se perdrait.
    auto region = aura::kernel::memory::MapDevice(
        aura::kernel::memory::PhysicalAddress{physical}, Page::SIZE, "local apic");
    if (region.IsError()) {
        return false;
    }

    auto* mapped = new (static_cast<void*>(g_storage)) aura::kernel::memory::MmioRegion(
        static_cast<aura::kernel::memory::MmioRegion&&>(region.Value()));
    g_base = mapped->Base().Value();

    return g_base != 0;
}

std::uint64_t Base(void) {
    return g_base;
}

std::uint32_t Read(std::uint64_t offset) {
    return HAL::IO::MmioRead32(g_base + offset);
}

void Write(std::uint64_t offset, std::uint32_t value) {
    HAL::IO::MmioWrite32(g_base + offset, value);
}

bool EnableLocal(void) {
    if (g_base == 0) {
        return false;
    }

    // **Le Local APIC appartient à chaque cœur.** Ses registres sont bancarisés :
    // tous les cœurs les voient à la même adresse, mais chacun voit les siens.
    // Celui d'un cœur fraîchement réveillé est au repos et ne délivrera aucune
    // interruption tant que son bit d'activation n'est pas posé.
    Write(REG_SPURIOUS, Read(REG_SPURIOUS) | SPURIOUS_ENABLE | SPURIOUS_VECTOR);
    return true;
}

void EndOfInterrupt(void) {
    if (g_base != 0) {
        HAL::IO::MmioWrite32(g_base + REG_EOI, 0);
    }
}

std::uint32_t CurrentId(void) {
    // Les huit bits de poids fort portent l'identifiant : le champ occupe le
    // haut du registre pour des raisons purement historiques.
    return (g_base != 0) ? (Read(REG_ID) >> 24) : 0;
}

} /* namespace x86_64::LocalApic */