#include "gdt.hpp"

#include "arch/x86_64/arch_descriptors.hpp"
#include "arch/x86_64/arch_registers.hpp"
#include "kernel/memory.hpp"

namespace x86_64::GDT {

namespace {

    /// 0=nul, 1=code noyau, 2=données noyau, 3=données user, 4=code user,
    /// 5+6=TSS (un descripteur système occupe deux entrées en mode long).
    constexpr std::size_t ENTRY_COUNT = 7;

    alignas(16) GDTEntry g_entries[ENTRY_COUNT];
    alignas(16) TaskStateSegment g_tss;

    /// Pile dédiée aux doubles fautes : si la pile courante est corrompue, c'est
    /// la seule façon d'afficher un diagnostic au lieu de tripler la faute.
    alignas(16) std::uint8_t g_double_fault_stack[4096];

    DescriptorPtr g_pointer;

    void SetEntry(std::size_t index, std::uint8_t access, std::uint8_t flags) {
        // En mode long, base et limite des segments de code/données sont ignorées
        // par le processeur : seuls comptent l'octet d'accès et le bit L.
        g_entries[index] = GDTEntry{
            .limit_low   = 0xFFFF,
            .base_low    = 0,
            .base_mid    = 0,
            .access      = access,
            .granularity = static_cast<std::uint8_t>(flags | 0x0F),
            .base_high   = 0,
        };
    }

    void SetTssDescriptor(std::size_t index, const TaskStateSegment& tss) {
        const auto base  = reinterpret_cast<std::uint64_t>(&tss);
        const auto limit = static_cast<std::uint32_t>(sizeof(TaskStateSegment) - 1);

        SystemDescriptor descriptor{
            .limit_low   = static_cast<std::uint16_t>(limit & 0xFFFF),
            .base_low    = static_cast<std::uint16_t>(base & 0xFFFF),
            .base_mid    = static_cast<std::uint8_t>((base >> 16) & 0xFF),
            .access      = static_cast<std::uint8_t>(GDT_ACCESS_PRESENT |
                                                     GDT_ACCESS_TSS_AVAILABLE),
            .granularity = static_cast<std::uint8_t>((limit >> 16) & 0x0F),
            .base_high   = static_cast<std::uint8_t>((base >> 24) & 0xFF),
            .base_upper  = static_cast<std::uint32_t>(base >> 32),
            .reserved    = 0,
        };

        // Le descripteur système fait 16 octets : il recouvre g_entries[index]
        // et g_entries[index + 1].
        memcpy(&g_entries[index], &descriptor, sizeof(descriptor));
    }

} /* namespace */

bool Init(void) {
    memset(g_entries, 0, sizeof(g_entries));
    memset(&g_tss, 0, sizeof(g_tss));

    constexpr std::uint8_t CODE_ACCESS = GDT_ACCESS_PRESENT | GDT_ACCESS_SYSTEM |
                                         GDT_ACCESS_EXECUTABLE | GDT_ACCESS_RW;
    constexpr std::uint8_t DATA_ACCESS = GDT_ACCESS_PRESENT | GDT_ACCESS_SYSTEM |
                                         GDT_ACCESS_RW;

    SetEntry(1, CODE_ACCESS, GDT_FLAG_GRANULARITY_4K | GDT_FLAG_LONG_MODE);
    SetEntry(2, DATA_ACCESS, GDT_FLAG_GRANULARITY_4K | GDT_FLAG_SIZE_32);
    SetEntry(3, static_cast<std::uint8_t>(DATA_ACCESS | GDT_ACCESS_RING3),
             GDT_FLAG_GRANULARITY_4K | GDT_FLAG_SIZE_32);
    SetEntry(4, static_cast<std::uint8_t>(CODE_ACCESS | GDT_ACCESS_RING3),
             GDT_FLAG_GRANULARITY_4K | GDT_FLAG_LONG_MODE);

    // IST1 pointe sur le *sommet* de la pile de secours (la pile croît vers le bas).
    g_tss.ist[IST_DOUBLE_FAULT - 1] =
        reinterpret_cast<std::uint64_t>(g_double_fault_stack) + sizeof(g_double_fault_stack);
    // Une base de bitmap d'E/S au-delà de la taille de la TSS interdit toute
    // instruction in/out depuis le Ring 3.
    g_tss.io_map_base = sizeof(TaskStateSegment);

    SetTssDescriptor(5, g_tss);

    g_pointer.limit = static_cast<std::uint16_t>(sizeof(g_entries) - 1);
    g_pointer.base  = reinterpret_cast<std::uint64_t>(g_entries);

    // Le rechargement de CS ne peut pas se faire par un simple `mov` : on utilise
    // un `retfq` (far return) dont on fabrique la cible sur la pile.
    asm volatile(
        "lgdt %[gdtr]                  \n"
        "pushq %[code_selector]        \n"
        "leaq 1f(%%rip), %%rax         \n"
        "pushq %%rax                   \n"
        "lretq                         \n"
        "1:                            \n"
        "mov %[data_selector], %%ax    \n"
        "mov %%ax, %%ds                \n"
        "mov %%ax, %%es                \n"
        "mov %%ax, %%fs                \n"
        "mov %%ax, %%gs                \n"
        "mov %%ax, %%ss                \n"
        :
        : [gdtr]           "m"(g_pointer),
          [code_selector]  "i"(static_cast<std::uint64_t>(SELECTOR_KERNEL_CODE)),
          [data_selector]  "r"(static_cast<std::uint16_t>(SELECTOR_KERNEL_DATA))
        : "rax", "memory");

    asm volatile("ltr %0" : : "r"(static_cast<std::uint16_t>(SELECTOR_TSS)) : "memory");

    return true;
}

void SetKernelStack(std::uint64_t stack_top) {
    g_tss.rsp[0] = stack_top;
}

} /* namespace x86_64::GDT */
