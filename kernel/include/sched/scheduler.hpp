#pragma once

/**
 * @file scheduler.hpp
 * @brief Ordonnanceur local à un cœur.
 *
 * ## Un par cœur, et pas de file globale
 * Chaque cœur a sa file et son fil courant. Deux cœurs qui élisent un fil ne se
 * gênent donc pas — là où une file unique ferait de chaque commutation un point
 * de contention entre tous.
 *
 * « Sans verrou global » ne veut pas dire « sans verrou » : une file locale est
 * touchée par un autre cœur dès qu'un fil y est réveillé ou migré. Elle a donc
 * son propre verrou, simplement jamais partagé.
 *
 * ## Où la commutation a lieu
 * Jamais dans le gestionnaire de tick. Celui-ci ne fait que lever un drapeau ;
 * la bascule attend un point sûr, où la pile d'interruption est entièrement
 * déroulée. Commuter depuis l'interruption laisserait un cadre à demi défait, et
 * l'erreur ne se verrait qu'à la centième commutation.
 */

#include <cstdint>

#include "cpu/cpu_id.hpp"
#include "cpu/statistics.hpp"
#include "hal/cpu.hpp"
#include "hal/thread.hpp"
#include "hal/timer.hpp"
#include "memory/sync/lock_guard.hpp"
#include "memory/sync/spinlock.hpp"
#include "sched/policy.hpp"
#include "sched/thread.hpp"

namespace aura::kernel::sched {

    /**
     * @brief Ordonnanceur d'un cœur.
     *
     * @tparam Policy Politique d'ordonnancement, satisfaisant SchedulerPolicy.
     *
     * Invariants : `Current()` désigne toujours un fil valide une fois
     * l'ordonnanceur démarré — le fil de repos à défaut d'autre chose. Un fil en
     * file n'est jamais le fil courant.
     *
     * Propriété : l'ordonnanceur ne possède aucun fil. Il les range et les élit ;
     * leur durée de vie appartient à qui les a créés.
     */
    template <SchedulerPolicy Policy>
    class LocalScheduler {
    public:
        constexpr LocalScheduler() = default;

        LocalScheduler(const LocalScheduler&)            = delete;
        LocalScheduler& operator=(const LocalScheduler&) = delete;

        /**
         * @brief Met l'ordonnanceur en service avec son fil de repos.
         * 
         * @param idle Fil élu quand aucun autre n'est prêt. Il ne doit **jamais**
         *             se terminer : un cœur sans fil exécutable n'aurait plus
         *             aucune pile sur laquelle revenir.
         * 
         * @post Le fil de repos devient le fil courant, sans commutation : le
         *       cœur s'exécute déjà sur sa propre pile d'amorçage, qui tient
         *       lieu de contexte initial.
         */
        void Initialise(Thread& idle) {
            const memory::LockGuard guard(m_lock);

            m_idle    = &idle;
            m_current = &idle;
            idle.SetState(ThreadState::Ready);
            idle.SetState(ThreadState::Running);
            m_ready   = true;
        }

        // Range un fil devenu exécutable dans la file de ce cœur.
        void Admit(Thread& thread) {
            const memory::LockGuard guard(m_lock);
            m_policy.Enqueue(thread);
        }

        /**
         * @brief Rend la main : le fil courant repart en file, un autre est élu.
         * 
         * @returns `true` si une commutation a réellement eu lieu.
         * 
         * C'est le point de bascule unique. Les interruptions sont masquées
         * pendant la commutation elle-même : un tick survenant entre le choix du
         * fil et le changement de pile trouverait un ordonnanceur incohérent.
         */
        bool Yield() {
            if (!m_ready) {
                return false;
            }

            const HAL::CPU::InterruptGuard critique;

            Thread* previous = m_current;
            Thread* next     = Elect(previous);

            if (next == nullptr) {
                m_need_resched = false;
                return false;
            }

            // L'élu redevient `Running` **même s'il s'agit du fil sortant**.
            // L'élection l'a fait passer par la file, donc par l'état `Ready` ;
            // le laisser ainsi ferait croire à la prochaine élection qu'il n'est
            // pas en cours d'exécution, et elle cesserait de le remettre en
            // file. Le fil ne serait alors plus jamais réélu, tout en continuant
            // de s'exécuter — le compteur d'un test l'a montré en s'arrêtant à
            // deux tours sur cinquante.
            if (previous != next && previous->State() == ThreadState::Running) {
                previous->SetState(ThreadState::Ready);
            }

            next->SetState(ThreadState::Running);
            next->NoteRun();
            next->ResetQuantum();

            m_current      = next;
            m_need_resched = false;

            if (next == previous) {
                return false;
 // Seul candidat : rien à commuter
            }

            ++m_switches;
            cpu::NoteContextSwitch();
            HAL::Thread::SwitchContext(&previous->Context(), &next->Context());
            return true;
        }

        /**
         * @brief Endort le fil courant jusqu'à l'échéance `wake_ms`.
         *
         * Le fil quitte la file : il ne consomme plus rien jusqu'à ce que le
         * battement de ce cœur constate l'échéance et le remette en file. Une
         * attente active (`HLT` en boucle) garderait au contraire le cœur
         * pendant tout son quantum — quarante millisecondes —, et chaque
         * service « endormi » retarderait d'autant ceux qui ont du travail.
         *
         * @returns `false` si le fil ne peut pas dormir ainsi (fil de repos,
         *          liste pleine) : l'appelant attend alors autrement.
         */
        bool SleepUntil(std::uint64_t wake_ms) {
            if (!m_ready) {
                return false;
            }
            const HAL::CPU::InterruptGuard critique;
            Thread* previous = m_current;
            if (previous == nullptr || previous == m_idle) {
                return false;
            }
            {
                const memory::LockGuard guard(m_lock);
                if (m_sleeper_count == MAX_SLEEPERS) {
                    return false;
                }
                previous->wake_ms = wake_ms;
                previous->SetState(ThreadState::Sleeping);
                m_sleepers[m_sleeper_count++] = previous;
            }
            // Le fil n'est plus `Running` : l'élection ne le remet pas en file.
            Thread* next = Elect(previous);
            if (next == nullptr) {
                next = m_idle;
            }
            next->SetState(ThreadState::Running);
            next->NoteRun();
            next->ResetQuantum();
            m_current      = next;
            m_need_resched = false;
            ++m_switches;
            cpu::NoteContextSwitch();
            HAL::Thread::SwitchContext(&previous->Context(), &next->Context());
            return true;
        }

        /**
         * @brief Termine le fil courant et bascule définitivement ailleurs.
         * 
         * Ne revient jamais. Le fil terminé n'est pas remis en file, et sa pile
         * reste allouée : la rendre ici reviendrait à la libérer alors qu'on s'y
         * exécute encore. C'est à l'appelant de la reprendre plus tard.
         */
        [[noreturn]] void Exit() {
            for (;;) {
                {
                    const HAL::CPU::InterruptGuard critique;

                    Thread* previous = m_current;
                    Thread* next     = Elect(nullptr);

                    if (next != nullptr && next != previous) {
                        previous->SetState(ThreadState::Terminated);
                        next->SetState(ThreadState::Running);
                        next->NoteRun();
                        next->ResetQuantum();

                        m_current = next;
                        ++m_switches;
                        cpu::NoteContextSwitch();

                        HAL::Thread::SwitchContext(&previous->Context(),
                                                   &next->Context());
                    }
                }

                // Aucun autre fil : on ne peut pas partir, mais on ne consomme
                // rien non plus.
                HAL::CPU::Halt();
            }
        }

        /**
         * @brief Compte un tick et note s'il faut réordonnancer.
         * 
         * Appelée depuis le gestionnaire d'interruption. Elle ne commute pas —
         * elle lève un drapeau que `Reschedule()` consultera en un point sûr.
         */
        void OnTick() {
            if (!m_ready || m_current == nullptr) {
                return;
            }

            ++m_ticks;
            if (m_sleeper_count != 0 && WakeSleepers()) {
                // Un fil réveillé (souvent interactif : entrée, affichage) ne
                // doit pas attendre la fin du quantum d'un fil de calcul.
                m_need_resched = true;
            }

            // Le fil de repos ne consomme pas de quantum : il ne rend la main
            // que lorsqu'un vrai fil redevient prêt. Le soumettre à la politique
            // comme un fil ordinaire ferait osciller le drapeau de
            // réordonnancement sur un cœur pourtant inoccupé — un cœur au repos
            // se réélirait sans fin lui-même.
            if (m_current == m_idle) {
                cpu::NoteIdleTick();
                if (m_policy.ReadyCount() != 0) {
                    m_need_resched = true;
                }
                return;
            }

            if (m_policy.OnTick(*m_current) == RescheduleHint::Yield) {
                m_need_resched = true;
            }
        }

        /**
         * @brief Effectue la commutation si le drapeau a été levé.
         * 
         * À appeler en **sortie** d'interruption ou de trappe, jamais au milieu.
         */
        bool Reschedule() {
            if (!m_need_resched) {
                return false;
            }
            return Yield();
        }

        // --- Interrogation ---
        [[nodiscard]] Thread*
       Current() const { return m_current; }
        [[nodiscard]] Thread*
       Idle() const { return m_idle; }
        [[nodiscard]] bool
          IsReady() const { return m_ready; }
        [[nodiscard]] std::size_t   ReadyCount() const { return m_policy.ReadyCount(); }
        [[nodiscard]] std::size_t   SleeperCount() const { return m_sleeper_count; }
        [[nodiscard]] std::uint64_t SwitchCount() const { return m_switches; }
        [[nodiscard]] std::uint64_t TickCount() const { return m_ticks; }
        [[nodiscard]] bool
          NeedsReschedule() const { return m_need_resched; }

        void RequestReschedule() { m_need_resched = true; }

    private:
        /// Remet en file les fils dont l'échéance est passée. @returns `true`
        /// si au moins un fil a été réveillé.
        bool WakeSleepers() {
            const std::uint64_t now = HAL::Timer::UptimeMs();
            const memory::LockGuard guard(m_lock);
            bool woken = false;
            std::size_t index = 0;
            while (index < m_sleeper_count) {
                Thread* sleeper = m_sleepers[index];
                if (sleeper->wake_ms > now) {
                    ++index;
                    continue;
                }
                m_policy.Enqueue(*sleeper);  // Sleeping -> Ready
                m_sleepers[index] = m_sleepers[--m_sleeper_count];
                m_sleepers[m_sleeper_count] = nullptr;
                woken = true;
            }
            return woken;
        }

        /**
         * @brief Choisit le prochain fil, en remettant @p previous en file.
         * 
         * Le fil de repos n'est jamais mis en file : il n'y a qu'un cœur pour
         * l'exécuter, et l'y ranger le ferait concourir avec de vrais fils.
         */
        Thread* Elect(Thread* previous) {
            const memory::LockGuard guard(m_lock);

            if (previous != nullptr && previous != m_idle &&
                previous->State() == ThreadState::Running) {
                m_policy.Yield(*previous);
            }

            const auto elected = m_policy.Dequeue();
            if (elected.IsSome()) {
                Thread* chosen = &(*elected.Unwrap());
                // Un seul fil prêt, et c'est celui qui vient de rendre la main :
                // le réélire immédiatement affamerait le fil d'amorçage, qui
                // exécute encore des tests et des initialisations avant le
                // démarrage des services. On lui rend la main une fois, puis on
                // le remet en file pour qu'il poursuive son tour.
                if (chosen == previous && previous != nullptr && previous != m_idle &&
                    m_policy.ReadyCount() == 0) {
                    m_policy.Enqueue(*chosen);
                    return m_idle;
                }
                return chosen;
            }

            // Plus rien à faire : le fil de repos, qui ne se termine jamais.
            return m_idle;
        }

        Policy   m_policy{};
        Thread*  m_current = nullptr;
        Thread*  m_idle    = nullptr;

        bool m_ready        = false;
        bool m_need_resched = false;

        std::uint64_t m_switches = 0;
        std::uint64_t m_ticks    = 0;

        /// Fils endormis sur ce cœur, sans ordre : ils sont peu nombreux.
        static constexpr std::size_t MAX_SLEEPERS = 64;
        Thread*     m_sleepers[MAX_SLEEPERS]{};
        std::size_t m_sleeper_count = 0;

        mutable memory::IrqSpinlock m_lock;
    };

    // L'ordonnanceur retenu par le noyau, politique comprise.
    using Scheduler = LocalScheduler<PriorityRoundRobin>;

}
 // namespace aura::kernel::sched