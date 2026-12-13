#pragma once

/**
 * @brief Fil travailleur qui draine une `WorkQueue`.
 *
 * Un travailleur ne crée pas de fils par tâche : il exécute ce qu'on a déposé
 * dans sa file, puis se termine. C'est le motif d'un lot de travaux différés —
 * achèvements DMA, reprises de sondage, bas de gestionnaire — sans allocation
 * et sans horloge.
 *
 * ## Pourquoi il ne boucle pas à vide
 * Un fil qui appellerait `Yield` sur une file vide serait immédiatement réélu
 * par l'ordonnanceur : il consommerait le cœur sans rien faire. Le travailleur
 * s'arrête donc dès que la file est vide ; le service qui veut un travailleur
 * permanent en recrée un, ou attend une primitive de réveil qui n'existe pas
 * encore.
 *
 * ## Propriété
 * La file et les tâches doivent survivre au travailleur. Le travailleur
 * lui-même appartient à son créateur ; `IsFinished` dit quand il a rendu la
 * main.
 */

#include "memory/sync/atomic.hpp"
#include "sched/task.hpp"
#include "sched/work_queue.hpp"

namespace aura::kernel::sched {

    class Worker final : public Task {
    public:
        explicit Worker(WorkQueue& queue) : m_queue(&queue) {}

        [[nodiscard]] const char* Name() const override { return "worker"; }
        [[nodiscard]] TaskClass   Class() const override { return TaskClass::Worker; }

        void Run() override {
            while (m_queue->RunOne()) {
                // Une tâche peut en soumettre une autre : la boucle la verra.
            }
            m_finished.Store(true, memory::MemoryOrder::Release);
        }

        [[nodiscard]] bool IsFinished() const override {
            return m_finished.Load(memory::MemoryOrder::Acquire);
        }

    private:
        WorkQueue*           m_queue = nullptr;
        memory::Atomic<bool> m_finished{false};
    };

} // namespace aura::kernel::sched
