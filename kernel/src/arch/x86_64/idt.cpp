#include "idt.hpp"

#include "arch/x86_64/arch_descriptors.hpp"
#include "arch/x86_64/arch_registers.hpp"
#include "kernel/memory.hpp"

namespace x86_64::IDT {

namespace {

    constexpr std::size_t ENTRY_COUNT = 256;

    alignas(16) IDTEntry g_entries[ENTRY_COUNT];
    DescriptorPtr        g_pointer;

    void SetGate(std::size_t vector, std::uint64_t handler, std::uint8_t attributes,
                 std::uint8_t ist) {
        g_entries[vector] = IDTEntry{
            .offset_low  = static_cast<std::uint16_t>(handler & 0xFFFF),
            .selector    = SELECTOR_KERNEL_CODE,
            .ist         = static_cast<std::uint8_t>(ist & 0x07),
            .type_attr   = attributes,
            .offset_mid  = static_cast<std::uint16_t>((handler >> 16) & 0xFFFF),
            .offset_high = static_cast<std::uint32_t>(handler >> 32),
            .zero        = 0,
        };
    }

} /* namespace */

bool Init(void) {
    memset(g_entries, 0, sizeof(g_entries));

    for (std::size_t vector = 0; vector < ENTRY_COUNT; ++vector) {
        // Porte d'interruption : le processeur masque IF pendant le traitement,
        // ce qui évite qu'une seconde interruption ne réentre le gestionnaire
        // avant que la pile n'ait été mise en place.
        const std::uint8_t attributes = IDT_ATTR_PRESENT | IDT_ATTR_RING0 |
                                        IDT_ATTR_INTERRUPT_32;

        // La double faute est le seul vecteur à basculer sur sa propre pile :
        // c'est précisément l'exception levée quand la pile courante est
        // inutilisable.
        const std::uint8_t ist = (vector == 8) ? IST_DOUBLE_FAULT : 0;

        SetGate(vector, isr_stub_table[vector], attributes, ist);
    }

    g_pointer.limit = static_cast<std::uint16_t>(sizeof(g_entries) - 1);
    g_pointer.base  = reinterpret_cast<std::uint64_t>(g_entries);

    Load();
    return true;
}

void Load(void) {
    // La table est unique ; le registre qui la designe est propre à chaque
    // cœur, et celui d'un cœur fraichement reveille ne designe rien.
    asm volatile("lidt %0" : : "m"(g_pointer) : "memory");
}

} /* namespace x86_64::IDT */
