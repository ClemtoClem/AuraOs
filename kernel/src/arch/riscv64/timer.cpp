#include "hal/timer.hpp"

#include "arch/riscv64/arch_registers.hpp"
#include "cpu/topology.hpp"
#include "hal/cpu.hpp"
#include "hal/interrupt.hpp"
#include "memory/sync/atomic.hpp"
#include "platform.hpp"
#include "sbi.hpp"

namespace HAL::Timer {

namespace {

    /**
     * @brief Compteur de battements de l'horloge murale.
     *
     * **Atomique, et non `volatile`.** Il est écrit par le cœur d'amorçage et lu
     * par les autres — la calibration du timer par cœur s'en sert comme étalon,
     * depuis un cœur secondaire. C'est donc un partage entre cœurs, et le noyau
     * a une règle pour cela : `memory::Atomic`.
     *
     * `volatile` ne dit rien de la cohérence entre processeurs. Il interdit au
     * compilateur de garder la valeur en registre, ce qui suffit à faire
     * terminer les boucles d'attente — c'est pourquoi cela fonctionnait — mais
     * c'est formellement une course, et surtout une exception silencieuse à la
     * discipline suivie partout ailleurs.
     *
     * L'ordre relâché suffit : rien ne dépend de ce compteur pour publier
     * d'autres écritures, et il se compile vers la même instruction qu'une
     * lecture ordinaire.
     */
    aura::kernel::memory::Atomic<std::uint64_t> g_ticks{0};
    std::uint32_t g_frequency = 0;
    TickHandler   g_handler   = nullptr;

    /// Rappel de préemption, commun à tous les harts (voir la note du .hpp).
    LocalTickHandler g_local_handler = nullptr;

    /// Nombre de battements du compteur `time` entre deux ticks. Le compteur bat
    /// à la même cadence sur tous les harts : cette valeur est partagée.
    std::uint64_t g_interval = 0;

    /**
     * @brief Échéance visée par le prochain tick, **par hart**.
     *
     * Le comparateur `mtimecmp` n'est pas lisible depuis le mode superviseur :
     * impossible de le relire pour en déduire l'échéance suivante comme sur ARM.
     * On tient donc la valeur nous-mêmes, une case par hart pour qu'un cœur n'en
     * écrase pas un autre. L'index est l'identifiant logique dense, jamais le
     * `hartid` brut, qui peut être épars.
     */
    std::uint64_t g_deadline[aura::kernel::MAX_CPUS] = {};

    /**
     * @brief Retourne l'index logique dense du hart courant.
     * @return L'index du hart courant.
     */
    [[nodiscard]] std::size_t CurrentIndex() {
        return aura::kernel::Topology().Current().Id().Index();
    }

    /**
     * @brief Vérifie si le hart courant est celui qui a exécuté `Init`.
     * @return `true` si le hart courant est le cœur d'amorçage, `false` sinon.
     */
    [[nodiscard]] bool IsBootHart() {
        return aura::kernel::Topology().Current().IsBootCpu();
    }

    /**
     * @brief Réarmer la minuterie de **ce** hart pour le battement suivant.
     *
     * Le comparateur n'est accessible qu'en mode machine : le mode superviseur
     * passe par le firmware (`SBI SetTimer`). L'échéance se déduit de la
     * précédente et non de l'instant courant, sans quoi le temps passé dans le
     * gestionnaire ferait dériver la cadence.
     */
    void ScheduleNextTick() {
        const std::size_t index = CurrentIndex();
        g_deadline[index] += g_interval;
        riscv64::SBI::SetTimer(g_deadline[index]);
    }

    /**
     * @brief Armer la minuterie du hart courant.
     *
     * L'autorisation `sie.STIE` est déjà posée par l'initialisation locale des
     * interruptions ; il reste à fixer la première échéance et à démasquer la
     * ligne au niveau du cœur.
     */
    void ArmLocalTimer() {
        const std::size_t index = CurrentIndex();
        g_deadline[index] = RISCV_READ_CSR("time") + g_interval;
        riscv64::SBI::SetTimer(g_deadline[index]);
        Interrupt::Unmask(Interrupt::IRQ_TIMER);
    }

    /**
     * @brief Gestionnaire de l'interruption de la minuterie.
     * @param frame Contexte d'interruption.
     */
    void OnTick(const Interrupt::Frame&) {
        // Réarmer efface du même coup le bit STIP en attente : c'est la seule
        // façon d'acquitter une interruption de minuterie sur RISC-V.
        ScheduleNextTick();
        // L'horloge murale n'est tenue que par le hart d'amorçage.
        if (IsBootHart()) {
            g_ticks.FetchAdd(1, aura::kernel::memory::MemoryOrder::Relaxed);
            if (TickHandler handler = g_handler; handler != nullptr) {
                handler(g_ticks.Load(aura::kernel::memory::MemoryOrder::Relaxed));
            }
        }

        // La préemption concerne chaque hart : le tick de sa minuterie alimente
        // son ordonnanceur.
        if (LocalTickHandler local = g_local_handler; local != nullptr) {
            local();
        }
    }

} /* namespace */

bool Init(std::uint32_t frequency_hz) {
    if (frequency_hz == 0) {
        return false;
    }

    // La cadence du compteur `time` est déclarée par le Device Tree
    // (/cpus/timebase-frequency) et recueillie pendant HAL::EarlyInit.
    const std::uint64_t counter_frequency = riscv64::TimebaseFrequency();
    if (counter_frequency == 0 || frequency_hz > counter_frequency) {
        return false;
    }

    g_interval  = counter_frequency / frequency_hz;
    g_frequency = static_cast<std::uint32_t>(counter_frequency / g_interval);
    g_ticks.Store(0, aura::kernel::memory::MemoryOrder::Relaxed);

    const std::uint32_t vector = Interrupt::ToVector(Interrupt::IRQ_TIMER);
    if (!Interrupt::Register(vector, OnTick)) {
        return false;
    }

    ArmLocalTimer();
    return true;
}

bool InitLocal(void) {
    if (g_interval == 0) {
        // `Init` n'a pas encore établi la base de temps.
        return false;
    }

    ArmLocalTimer();
    return true;
}

void SetHandler(TickHandler handler) {
    const CPU::InterruptGuard guard;
    g_handler = handler;
}

void SetLocalHandler(LocalTickHandler handler) {
    const CPU::InterruptGuard guard;
    g_local_handler = handler;
}

std::uint64_t Ticks(void) {
    return g_ticks.Load(aura::kernel::memory::MemoryOrder::Relaxed);
}

std::uint32_t Frequency(void) {
    return g_frequency;
}

std::uint64_t Counter(void) {
    // Le CSR `time`, celui-là même dont l'échéance du tick est déduite. Libre,
    // monotone, propre à chaque hart mais cadencé partout pareil.
    return RISCV_READ_CSR("time");
}

std::uint64_t CounterFrequency(void) {
    // Déclarée par le Device Tree (/cpus/timebase-frequency).
    return riscv64::TimebaseFrequency();
}

std::uint64_t UptimeMs(void) {
    if (g_frequency == 0) {
        return 0;
    }
    return (g_ticks.Load(aura::kernel::memory::MemoryOrder::Relaxed) * 1000ull) / g_frequency;
}

void SleepMs(std::uint64_t milliseconds) {
    if (g_frequency == 0 || !CPU::AreInterruptsEnabled()) {
        return;
    }

    const std::uint64_t target = g_ticks.Load(aura::kernel::memory::MemoryOrder::Relaxed) + (milliseconds * g_frequency + 999) / 1000;
    while (g_ticks.Load(aura::kernel::memory::MemoryOrder::Relaxed) < target) {
        CPU::Halt();
    }
}

} /* namespace HAL::Timer */