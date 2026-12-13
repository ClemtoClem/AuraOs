#include "gdt.hpp"

#include "arch/x86_64/arch_descriptors.hpp"
#include "arch/x86_64/arch_registers.hpp"
#include "cpu/topology.hpp"
#include "hal/cpu.hpp"
#include "kernel/memory.hpp"

namespace x86_64::GDT {

namespace {

    /// 0=nul, 1=code noyau, 2=données noyau, 3=données user, 4=code user,
    /// 5+6=TSS (un descripteur système occupe deux entrées en mode long).
    constexpr std::size_t ENTRY_COUNT = 7;

    /// Taille de la pile de secours des doubles fautes, par cœur.
    constexpr std::size_t DOUBLE_FAULT_STACK_SIZE = 4096;

    /**
     * @brief Une GDT, une TSS et une pile de secours **par cœur**.
     *
     * ## Pourquoi ce n'est pas négociable
     *
     * La GDT et la TSS ne sont pas des registres bancarisés : ce sont des
     * structures en mémoire, et rien n'empêche deux cœurs de désigner la même.
     * C'est pourtant faux pour deux raisons distinctes, et la seconde est fatale.
     *
     * **1. La TSS ne peut appartenir qu'à un cœur.** `ltr` marque le descripteur
     * *occupé* ; un second `ltr` sur un descripteur déjà occupé lève une faute de
     * protection générale. Et la TSS porte `rsp[0]` — la pile sur laquelle le
     * processeur bascule en entrant dans le noyau — qui n'a évidemment pas la
     * même valeur d'un cœur à l'autre.
     *
     * **2. La reconstruire efface celle des autres.** Un cœur secondaire
     * remettait la table commune à zéro avant de la remplir. Pendant les
     * quelques centaines de cycles de cette fenêtre, la GDT que le cœur
     * d'amorçage désignait par son GDTR ne contenait que des descripteurs nuls :
     * la moindre interruption y rechargeait un sélecteur invalide, levait une
     * faute de protection, échouait à la traiter, et la machine redémarrait sans
     * un mot. Un démarrage sur trois s'arrêtait là.
     *
     * La pile de secours des doubles fautes est dupliquée pour la même raison :
     * deux cœurs qui doublent leur faute au même instant se marcheraient dessus
     * précisément là où le diagnostic doit rester lisible.
     *
     * ## Coût
     *
     * Tout cela vit en `.bss` — donc rien dans l'image, seulement à l'exécution.
     */
    alignas(16) GDTEntry         g_entries[aura::kernel::MAX_CPUS][ENTRY_COUNT];
    alignas(16) TaskStateSegment g_tss[aura::kernel::MAX_CPUS];
    alignas(16) std::uint8_t     g_double_fault_stack[aura::kernel::MAX_CPUS]
                                                     [DOUBLE_FAULT_STACK_SIZE];

    DescriptorPtr g_pointer[aura::kernel::MAX_CPUS];

    /**
     * @brief Case du cœur courant.
     *
     * Elle vaut son identifiant logique, ce qui garde la correspondance
     * évidente : la case `n` appartient au cœur `CpuId(n)`.
     *
     * Le cœur d'amorçage passe ici **avant** que la topologie n'existe — c'est
     * l'ordre de `kmain`, et il est délibéré : sans descripteurs valides, la
     * lecture des tables du firmware n'irait pas loin. Un seul cœur s'exécute
     * alors, et c'est celui qui recevra `CpuId(0)` : la case 0 est la bonne.
     */
    [[nodiscard]] std::size_t CurrentSlot() {
        if (!aura::kernel::Topology().IsInitialised()) {
            return 0;
        }

        const std::size_t index = aura::kernel::Topology().Current().Id().Index();
        return (index < aura::kernel::MAX_CPUS) ? index : 0;
    }

    void SetEntry(std::size_t slot, std::size_t index, std::uint8_t access,
                  std::uint8_t flags) {
        // En mode long, base et limite des segments de code/données sont ignorées
        // par le processeur : seuls comptent l'octet d'accès et le bit L.
        g_entries[slot][index] = GDTEntry{
            .limit_low   = 0xFFFF,
            .base_low    = 0,
            .base_mid    = 0,
            .access      = access,
            .granularity = static_cast<std::uint8_t>(flags | 0x0F),
            .base_high   = 0,
        };
    }

    void SetTssDescriptor(std::size_t slot, std::size_t index,
                          const TaskStateSegment& tss) {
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

        // Le descripteur système fait 16 octets : il recouvre g_entries[slot][index]
        // et g_entries[slot][index + 1].
        memcpy(&g_entries[slot][index], &descriptor, sizeof(descriptor));
    }

} /* namespace */

bool Init(void) {
    const std::size_t slot = CurrentSlot();

    // Seule la case de ce cœur est touchée. Celles des autres — dont celle que
    // le cœur d'amorçage désigne par son GDTR à cet instant même — ne bougent
    // pas d'un octet.
    memset(g_entries[slot], 0, sizeof(g_entries[slot]));
    memset(&g_tss[slot], 0, sizeof(g_tss[slot]));

    constexpr std::uint8_t CODE_ACCESS = GDT_ACCESS_PRESENT | GDT_ACCESS_SYSTEM |
                                         GDT_ACCESS_EXECUTABLE | GDT_ACCESS_RW;
    constexpr std::uint8_t DATA_ACCESS = GDT_ACCESS_PRESENT | GDT_ACCESS_SYSTEM |
                                         GDT_ACCESS_RW;

    SetEntry(slot, 1, CODE_ACCESS, GDT_FLAG_GRANULARITY_4K | GDT_FLAG_LONG_MODE);
    SetEntry(slot, 2, DATA_ACCESS, GDT_FLAG_GRANULARITY_4K | GDT_FLAG_SIZE_32);
    SetEntry(slot, 3, static_cast<std::uint8_t>(DATA_ACCESS | GDT_ACCESS_RING3),
             GDT_FLAG_GRANULARITY_4K | GDT_FLAG_SIZE_32);
    SetEntry(slot, 4, static_cast<std::uint8_t>(CODE_ACCESS | GDT_ACCESS_RING3),
             GDT_FLAG_GRANULARITY_4K | GDT_FLAG_LONG_MODE);

    // IST1 pointe sur le *sommet* de la pile de secours (la pile croît vers le bas).
    g_tss[slot].ist[IST_DOUBLE_FAULT - 1] =
        reinterpret_cast<std::uint64_t>(g_double_fault_stack[slot]) +
        DOUBLE_FAULT_STACK_SIZE;

    // Une base de bitmap d'E/S au-delà de la taille de la TSS interdit toute
    // instruction in/out depuis le Ring 3.
    g_tss[slot].io_map_base = sizeof(TaskStateSegment);

    SetTssDescriptor(slot, 5, g_tss[slot]);

    g_pointer[slot].limit = static_cast<std::uint16_t>(sizeof(g_entries[slot]) - 1);
    g_pointer[slot].base  = reinterpret_cast<std::uint64_t>(g_entries[slot]);

    // **La base per-CPU ne survit pas au rechargement des sélecteurs.** Elle vit
    // dans le MSR IA32_GS_BASE, et tout chargement de GS — y compris celui d'un
    // descripteur plat, quelques lignes plus bas — la remet à zéro. Un cœur
    // secondaire qui vient de la poser la perdrait ici, et `Cpu::Current()`
    // retomberait pour toujours sur son repli : un parcours de table à chaque
    // appel, là où une lecture de registre était promise.
    void* const per_cpu = HAL::CPU::GetLocal();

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
        : [gdtr]           "m"(g_pointer[slot]),
          [code_selector]  "i"(static_cast<std::uint64_t>(SELECTOR_KERNEL_CODE)),
          [data_selector]  "r"(static_cast<std::uint16_t>(SELECTOR_KERNEL_DATA))
        : "rax", "memory");

    // Reposée aussitôt. Nul sur le cœur d'amorçage, qui passe ici avant que la
    // topologie ne lui en donne une : il n'y a alors rien à restaurer.
    if (per_cpu != nullptr) {
        HAL::CPU::SetLocal(per_cpu);
    }

    // `ltr` marque le descripteur occupé : c'est bien celui de **ce** cœur, dans
    // sa propre table, et aucun autre ne le réclamera.
    asm volatile("ltr %0" : : "r"(static_cast<std::uint16_t>(SELECTOR_TSS)) : "memory");

    return true;
}

void SetKernelStack(std::uint64_t stack_top) {
    g_tss[CurrentSlot()].rsp[0] = stack_top;
}

} /* namespace x86_64::GDT */