#include "sched/runtime.hpp"
#include "hal/timer.hpp"

#include "cpu/ipi.hpp"
#include "cpu/per_cpu.hpp"
#include "cpu/smp.hpp"
#include "cpu/topology.hpp"
#include "hal/cpu.hpp"
#include "memory/pma/zone.hpp"
#include "memory/sync/atomic.hpp"
#include "memory/sync/lock_guard.hpp"
#include "sched/preempt.hpp"

namespace aura::kernel::sched {

namespace {

    /// Un ordonnanceur par cœur, aligné pour éviter le faux partage.
    PerCpu<Scheduler> g_schedulers;

    /**
     * @brief Réserve statique de fils.
     *
     * Ni tas ni allocation : un fil doit pouvoir naître alors que le noyau est
     * déjà sous pression, et l'échec d'une allocation ne doit pas empêcher un
     * cœur d'avoir son fil de repos. La borne est franche et rapportée.
     */
    Thread g_threads[MAX_THREADS];
    bool   g_used[MAX_THREADS];

    /**
     * @brief Verrou de la réserve de fils.
     *
     * Un `IrqSpinlock` et non un `Spinlock` ordinaire : il est pris par du code
     * de fil ordinaire (`Spawn`, `Reap`), et la préemption ajoutée avec la
     * minuterie par cœur pourrait commuter vers un fil qui le reprendrait
     * aussitôt. Masquer les interruptions le temps de la section critique ferme
     * cette fenêtre — un tick ne peut plus y déclencher de bascule.
     */
    memory::IrqSpinlock           g_pool_lock;
    memory::Atomic<std::uint64_t> g_next_id{1};

    /// Fils de repos, un par cœur, pris hors de la réserve commune.
    Thread g_idle[MAX_CPUS];

    [[nodiscard]] Thread* Allocate() {
        const memory::LockGuard guard(g_pool_lock);

        for (std::size_t index = 0; index < MAX_THREADS; ++index) {
            if (!g_used[index]) {
                g_used[index] = true;
                return &g_threads[index];
            }
        }
        return nullptr;
    }

    void Free(Thread& thread) {
        const memory::LockGuard guard(g_pool_lock);

        for (std::size_t index = 0; index < MAX_THREADS; ++index) {
            if (&g_threads[index] == &thread) {
                g_used[index] = false;
                return;
            }
        }
    }

    /**
     * @brief Corps du fil de repos.
     *
     * Il ne se termine jamais : un cœur dont le fil de repos rendrait la main
     * n'aurait plus aucune pile sur laquelle revenir.
     *
     * Il ne se contente pas d'attendre : il sert les demandes des autres cœurs
     * — invalidation de TLB, travail confié — puis rend la main dès qu'un fil
     * redevient prêt. Un cœur au repos reste utile.
     */
    [[noreturn]] void IdleBody(void*) {
        for (;;) {
            ServiceIpi();

            // Le travail confié par `RunOnSecondaries` : un cœur au repos reste
            // utile, et cette voie sert avant qu'il y ait des fils à exécuter.
            if (ServiceSecondaryWork()) {
                continue;
            }

            if (CurrentScheduler().ReadyCount() != 0) {
                (void)Yield();
                continue;
            }

            // Rien à faire : on rend la main au matériel plutôt que de brûler du
            // courant. Une interruption — tick, IPI — réveillera le cœur.
            HAL::CPU::Halt();
        }
    }

} /* namespace */

namespace {

    /**
     * @brief Action de la raison `Reschedule`.
     *
     * Elle ne commute rien : elle lève le drapeau du cœur destinataire, comme le
     * fait le tick. La bascule aura lieu au prochain point sûr — c'est la même
     * discipline, pour la même raison.
     */
    void OnRescheduleRequest() {
        if (CurrentScheduler().IsReady()) {
            CurrentScheduler().RequestReschedule();
        }
    }

} /* namespace */

bool InitialiseLocalScheduler(memory::PhysicalMemoryManager& frames) {
    const std::size_t index = Topology().Current().Id().Index();
    if (index >= MAX_CPUS) {
        return false;
    }

    Thread& idle = g_idle[index];
    if (!idle.Initialise(ThreadId{g_next_id.FetchAdd(1)}, &IdleBody, nullptr,
                         "repos", PRIORITY_IDLE, frames,
                         HAL::Thread::DEFAULT_STACK_SIZE, TaskClass::Idle)) {
        return false;
    }

    g_schedulers.Local().Initialise(idle);

    // Une seule fois suffirait — l'action est commune à tous les cœurs — mais la
    // réinstaller est sans effet, et cela évite d'avoir à distinguer le cœur
    // d'amorçage de ceux qui le rejoignent.
    SetIpiAction(IpiReason::Reschedule, &OnRescheduleRequest);
    Topology().Current().SetIdleThread(&idle);
    return true;
}

void RequestReschedule(CpuId cpu) {
    // Le drapeau est levé sur place si l'on se désigne soi-même, et par IPI
    // sinon : un cœur au repos ignore qu'on lui a confié du travail tant que
    // rien ne l'interrompt.
    if (cpu == Topology().Current().Id()) {
        CurrentScheduler().RequestReschedule();
        return;
    }

    SchedulerOf(cpu).RequestReschedule();
    SendIpi(cpu, IpiReason::Reschedule);
}

void EnterIdle() {
    IdleBody(nullptr);
}

void OnInterruptReturn() {
    // Avant que la topologie n'existe, aucun ordonnanceur : rien à faire.
    if (!Topology().IsInitialised()) {
        return;
    }

    // Une section critique en cours interdit la bascule : elle pourrait tenir un
    // verrou ordinaire qu'un autre fil reprendrait sans que celui-ci puisse le
    // rendre.
    if (!Topology().Current().IsPreemptible()) {
        return;
    }

    Scheduler& scheduler = CurrentScheduler();
    if (!scheduler.IsReady() || !scheduler.NeedsReschedule()) {
        return;
    }

    // `Reschedule` consomme le drapeau et commute si un autre fil est prêt. On
    // est ici en un point sûr : la pile d'interruption est prête à être
    // déroulée, et la commutation se fait les interruptions masquées.
    (void)scheduler.Reschedule();
}

Scheduler& CurrentScheduler() {
    return g_schedulers.Local();
}

Scheduler& SchedulerOf(CpuId cpu) {
    return g_schedulers.For(cpu);
}

namespace {

    /// Corps commun d'une `Task` : elle s'exécute, puis le fil se termine.
    void RunTaskBody(void* argument) {
        static_cast<Task*>(argument)->Run();
        Exit();
    }

} /* namespace */

lib::Option<lib::RefMut<Thread>> Spawn(Thread::Entry entry, void* argument,
                                       const char* name, Priority priority,
                                       TaskClass task_class) {
    return SpawnOn(Topology().Current().Id(), entry, argument, name, priority,
                   task_class);
}

lib::Option<lib::RefMut<Thread>> SpawnOn(CpuId cpu, Thread::Entry entry,
                                         void* argument, const char* name,
                                         Priority priority, TaskClass task_class) {
    auto destination = Topology().GetCpu(cpu);
    if (destination.IsNone() || !destination.Unwrap()->IsOnline()) {
        // Un fil confié à un cœur éteint resterait en file sans que personne ne
        // l'élise : mieux vaut refuser que de le perdre en silence.
        return lib::NONE;
    }

    Thread* thread = Allocate();
    if (thread == nullptr) {
        return lib::NONE;
    }

    if (!thread->Initialise(ThreadId{g_next_id.FetchAdd(1)}, entry, argument, name,
                            priority, memory::PhysicalMemory(),
                            HAL::Thread::DEFAULT_STACK_SIZE, task_class)) {
        Free(*thread);
        return lib::NONE;
    }

    thread->SetAffinity(cpu);
    SchedulerOf(cpu).Admit(*thread);

    // Le cœur destinataire est prévenu : au repos, il dort jusqu'à ce qu'une
    // interruption le réveille, et ignorerait sans cela qu'on lui a donné du
    // travail.
    RequestReschedule(cpu);

    return lib::Some{lib::RefMut<Thread>{*thread}};
}

lib::Option<lib::RefMut<Thread>> Spawn(Task& task, Priority priority) {
    return SpawnOn(Topology().Current().Id(), task, priority);
}

lib::Option<lib::RefMut<Thread>> SpawnOn(CpuId cpu, Task& task, Priority priority) {
    return SpawnOn(cpu, &RunTaskBody, &task, task.Name(), priority, task.Class());
}

bool Yield() {
    return CurrentScheduler().Yield();
}

void SleepMs(std::uint64_t milliseconds) {
    if (milliseconds == 0) {
        (void)Yield();
        return;
    }
    const std::uint64_t target = HAL::Timer::UptimeMs() + milliseconds;
    // Une section non préemptible tient peut-être un verrou : y dormir le
    // garderait pendant toute l'attente.
    if (!Topology().IsInitialised() || !CurrentScheduler().IsReady() ||
        !HAL::CPU::AreInterruptsEnabled() || !Topology().Current().IsPreemptible()) {
        HAL::Timer::SleepMs(milliseconds);
        return;
    }
    while (HAL::Timer::UptimeMs() < target) {
        if (!CurrentScheduler().SleepUntil(target)) {
            const std::uint64_t now = HAL::Timer::UptimeMs();
            if (now < target) HAL::Timer::SleepMs(target - now);
            return;
        }
    }
}

void Exit() {
    CurrentScheduler().Exit();
}

std::size_t Reap() {
    const memory::LockGuard guard(g_pool_lock);

    std::size_t repris = 0;
    for (std::size_t index = 0; index < MAX_THREADS; ++index) {
        if (!g_used[index] || g_threads[index].State() != ThreadState::Terminated) {
            continue;
        }

        // La pile n'est rendue qu'ici : le fil ne s'y exécute plus depuis que
        // l'ordonnanceur a basculé ailleurs.
        g_threads[index].Release();
        g_used[index] = false;
        ++repris;
    }
    return repris;
}

bool IsThreadFinished(ThreadId id) {
    if (!id.IsValid()) {
        return true;
    }

    const memory::LockGuard guard(g_pool_lock);
    for (std::size_t index = 0; index < MAX_THREADS; ++index) {
        if (!g_used[index] || g_threads[index].Id() != id) {
            continue;
        }
        return g_threads[index].State() == ThreadState::Terminated;
    }
    // L'emplacement a déjà été repris : son fil s'était donc arrêté.
    return true;
}

std::size_t ThreadCount() {
    const memory::LockGuard guard(g_pool_lock);

    std::size_t vivants = 0;
    for (bool used : g_used) {
        vivants += used ? 1 : 0;
    }
    return vivants;
}

Thread* CurrentThread() {
    return CurrentScheduler().Current();
}

} /* namespace aura::kernel::sched */
