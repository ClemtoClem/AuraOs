#include "cpu/smp.hpp"

#include "arch/current_paging.hpp"
#include "arch/current_smp.hpp"
#include "cpu/ipi.hpp"
#include "cpu/topology.hpp"
#include "hal/cpu.hpp"
#include "hal/interrupt.hpp"
#include "kernel/console.hpp"
#include "kernel/memory.hpp"
#include "memory/pma/zone.hpp"
#include "memory/sync/atomic.hpp"
#include "memory/vmm/kernel_space.hpp"
#include "memory/vmm/page_table.hpp"

namespace kernel {

namespace {

    /**
     * @brief Le cœur en cours de réveil.
     *
     * Les cœurs demarrent un à un : ce pointeur designe sans ambiguite celui
     * qui vient d'etre reveille, et lui evite d'avoir a deviner quel CpuLocal
     * lui revient — ce qui exigerait un protocole d'attribution entre cœurs
     * qui n'ont encore aucun moyen de communiquer.
     */
    memory::Atomic<CpuLocal*> g_starting{nullptr};

    /// Nombre de cœurs ayant franchi leur initialisation complete.
    memory::Atomic<std::uint64_t> g_online{0};

    /// Tours d'attente avant d'abandonner un cœur qui ne répond pas.
    constexpr std::uint64_t START_TIMEOUT = 200'000'000;

    /**
     * @brief Reserve la pile d'un cœur secondaire.
     *
     * Prise au gestionnaire physique et non au tas : elle doit etre contigue,
     * et son adresse doit rester valide alors que le cœur reveille n'a encore
     * aucune traduction a lui. La projection directe la lui rend atteignable
     * des l'instant ou il active les tables du noyau.
     */
    [[nodiscard]] memory::VirtualAddress AllocateStack() {
        const std::uint64_t pages = SECONDARY_STACK_SIZE / memory::Page::SIZE;

        const auto frames = memory::PhysicalMemory().AllocatePages(pages);
        if (frames.IsError()) {
            return memory::VirtualAddress{};
        }

        // La pile croit vers le bas : le cœur recoit son sommet.
        const std::uint64_t base = frames.Value().Address().Value();
        memset(memory::DirectPointer<void>(frames.Value().Address()), 0,
               SECONDARY_STACK_SIZE);

        return memory::VirtualAddress{base + SECONDARY_STACK_SIZE};
    }

} /* namespace */

extern "C" [[noreturn]] void SecondaryEntry(std::uint64_t hardware_id) {
    // --- Identite ---
    // Le CpuLocal a ete publie par le cœur d'amorçage avant le réveil ; le
    // demarrage serialise garantit qu'il n'y en a qu'un candidat.
    CpuLocal* self = g_starting.Load(memory::MemoryOrder::Acquire);

    if (self != nullptr) {
        // Le registre per-CPU d'abord : tout ce qui suit peut vouloir savoir
        // sur quel cœur il s'execute, et le parcours de la table ne doit pas
        // rester la reponse.
        HAL::CPU::SetLocal(self);
        self->SetStatus(CpuStatus::Starting);
    }

    // --- Etat du processeur ---
    // GDT et TSS sur x86_64, verification du niveau d'exception sur AArch64 :
    // chaque cœur a les siens, et ceux du cœur d'amorçage ne lui servent pas.
    (void)HAL::CPU::Init();

    // --- Espace d'adressage ---
    // Les *tables* sont communes, mais les registres qui decrivent comment les
    // lire ne le sont pas : MAIR_EL1 et TCR_EL1 sur AArch64, EFER et CR4 sur
    // x86_64 sont propres à chaque cœur. Un cœur reveille les a a zero.
    //
    // Allumer la MMU sans les avoir programmes ne produit aucun message : le
    // cœur faute sur l'instruction suivante, faute a nouveau en tentant de la
    // traiter, et disparait en silence. C'est exactement ce qui est arrive au
    // premier essai sur AArch64.
    (void)arch::Paging::PrepareTranslation();
    memory::KernelSpace().Activate();

    // --- Interruptions ---
    // **Uniquement la part locale.** L'initialisation globale remet a zero la
    // table des gestionnaires, partagee par tous les cœurs : l'appeler ici
    // effacerait ceux que le cœur d'amorçage a installes, et la panne se
    // manifesterait bien plus tard, sur une faute de page devenue fatale.
    (void)HAL::Interrupt::InitLocal();

    // La reception des IPI est locale a chaque coeur : sans cet appel, celui-ci
    // serait en ligne mais sourd, et toute invalidation de TLB l'attendrait en
    // vain jusqu'a expiration du delai.
    (void)InitialiseIpi();

    if (self != nullptr) {
        self->SetStatus(CpuStatus::Online);
    }
    g_online.FetchAdd(1, memory::MemoryOrder::Release);

    // Les interruptions ne sont ouvertes qu'ici, une fois tout en place. Sans
    // cela, le coeur serait en ligne mais **sourd** : il ne repondrait a aucun
    // IPI, et le premier coeur qui l'attendrait tournerait jusqu'a expiration
    // du delai — a chaque invalidation de TLB, c'est-a-dire tout le temps.
    HAL::CPU::EnableInterrupts();

    (void)hardware_id;

    // Tant qu'il n'y a pas d'ordonnanceur, un cœur en ligne n'a rien à faire
    // de lui-meme. Il execute le travail qu'on lui confie, puis attend sans
    // consommer — c'est exactement ce que fera le fil de repos.
    SecondaryLoop();
}

namespace {

    /// Travail confie aux cœurs secondaires, et compteur de ceux qui l'ont pris.
    memory::Atomic<SecondaryWork> g_work{nullptr};
    memory::Atomic<std::uint64_t> g_generation{0};
    memory::Atomic<std::uint64_t> g_completed{0};

} /* namespace */

void SecondaryLoop() {
    std::uint64_t seen = g_generation.Load(memory::MemoryOrder::Acquire);

    for (;;) {
        const std::uint64_t current = g_generation.Load(memory::MemoryOrder::Acquire);

        // Les demandes des autres coeurs sont traitees ici aussi, et pas
        // seulement par interruption : un coeur qui attend doit rester utile.
        ServiceIpi();

        if (current == seen) {
            // Rien de neuf : on rend la main au processeur plutot que de
            // marteler la ligne de cache partagee.
            HAL::CPU::Relax();
            continue;
        }

        seen = current;

        const SecondaryWork work = g_work.Load(memory::MemoryOrder::Acquire);
        if (work != nullptr) {
            work();
        }

        // Signale l'l’achèvement *apres* le travail : l'ordre Release garantit que
        // le cœur d'amorçage verra tout ce que celui-ci a ecrit.
        g_completed.FetchAdd(1, memory::MemoryOrder::Release);
    }
}

std::size_t RunOnSecondaries(SecondaryWork work) {
    CpuTopology& topology = Topology();

    const std::size_t attendus = topology.OnlineCount() - 1;
    if (attendus == 0 || work == nullptr) {
        return 0;
    }

    const std::uint64_t before = g_completed.Load(memory::MemoryOrder::Acquire);

    // Le travail est publie avant la generation qui l'annonce : un cœur qui
    // voit la nouvelle generation voit forcement le pointeur.
    g_work.Store(work, memory::MemoryOrder::Release);
    g_generation.FetchAdd(1, memory::MemoryOrder::Release);

    std::uint64_t spins = 0;
    while (g_completed.Load(memory::MemoryOrder::Acquire) - before < attendus &&
           spins < START_TIMEOUT) {
        HAL::CPU::Relax();
        ++spins;
    }

    return static_cast<std::size_t>(
        g_completed.Load(memory::MemoryOrder::Acquire) - before);
}

std::size_t StartSecondaryCpus() {
    CpuTopology& topology = Topology();

    if (!arch::Smp::Prepare()) {
        Console::Printf("[SMP] demarrage multi-cœur indisponible sur cette machine\n");
        return topology.OnlineCount();
    }

    const memory::PhysicalAddress entry = arch::Smp::Trampoline();

    for (std::size_t index = 1; index < topology.Count(); ++index) {
        const CpuId id{static_cast<CpuId::ValueType>(index)};

        auto found = topology.GetCpu(id);
        if (found.IsNone()) {
            continue;
        }

        CpuLocal* cpu = found.Unwrap();
        if (!cpu->IsUsable()) {
            // Le firmware l'a declare inutilisable : le reveiller serait au
            // mieux sans effet, au pire une faute.
            continue;
        }

        const memory::VirtualAddress stack = AllocateStack();
        if (stack.Value() == 0) {
            Console::Printf("[SMP] CPU %lu : pas de pile disponible\n",
                            static_cast<unsigned long>(index));
            continue;
        }

        cpu->SetKernelStackTop(stack);
        cpu->SetStatus(CpuStatus::Starting);

        // Publie avant le réveil : le cœur reveille lira ce pointeur, et il
        // doit voir la pile et l'etat que nous venons d'ecrire.
        g_starting.Store(cpu, memory::MemoryOrder::Release);

        const std::uint64_t before = g_online.Load();

        if (!arch::Smp::Start(cpu->HardwareId(), entry, stack)) {
            Console::Printf("[SMP] CPU %lu : le firmware a refuse le réveil\n",
                            static_cast<unsigned long>(index));
            cpu->SetStatus(CpuStatus::Offline);
            continue;
        }

        // Attente active bornee. Un cœur qui ne répond pas est abandonne
        // plutot qu'attendu : une machine amputee d'un cœur vaut mieux qu'une
        // machine bloquee au demarrage.
        std::uint64_t spins = 0;
        while (g_online.Load(memory::MemoryOrder::Acquire) == before &&
               spins < START_TIMEOUT) {
            HAL::CPU::Relax();
            ++spins;
        }

        if (!cpu->IsOnline()) {
            Console::Printf("[SMP] CPU %lu : aucune reponse, abandonne\n",
                            static_cast<unsigned long>(index));
            cpu->SetStatus(CpuStatus::Offline);
        }
    }

    g_starting.Store(nullptr, memory::MemoryOrder::Release);
    return topology.OnlineCount();
}

} /* namespace kernel */
