#pragma once

/**
 * @brief File de tâches différées, sans allocation.
 *
 * ## Le maillon manquant entre `Task` et `Thread`
 * `Task` décrit un travail, `Thread` une ressource d'exécution. Il manquait
 * l'endroit où déposer un travail quand on ne veut pas créer un fil pour
 * chaque événement : le bas d'un gestionnaire d'interruption, un probe de
 * pilote reporté, un achèvement de DMA.
 *
 * `WorkQueue` est cet endroit. Elle ne crée rien et ne possède rien : elle
 * range des `Task*` dans une table circulaire, et rend la tâche suivante à qui
 * veut l'exécuter. Un fil `Worker` la draine ; un test peut aussi la drainer
 * sur place.
 *
 * ## Exécution hors verrou
 * `RunOne` retire la tâche sous verrou, puis appelle `Run` **après** l'avoir
 * rendu. Une tâche peut donc prendre un autre verrou, rendre la main ou
 * soumettre une autre tâche sans interbloquer la file.
 *
 * ## Propriété
 * La file ne détruit jamais une tâche. Elle doit survivre à son exécution ;
 * c'est la même règle que pour `Spawn(Task&)`.
 *
 * ## Ce qu'elle n'est pas
 * Pas de priorité, pas d'échéance, pas de vol de travail. Une file par
 * travailleur suffit tant qu'il n'y a qu'un travailleur ; ajouter une politique
 * demandera de mesurer, pas de deviner.
 */

#include <cstddef>

#include "memory/sync/lock_guard.hpp"
#include "memory/sync/spinlock.hpp"
#include "sched/task.hpp"

namespace aura::kernel::sched {

    class WorkQueue {
    public:
        static constexpr std::size_t CAPACITY = 32;

        constexpr WorkQueue() = default;

        WorkQueue(const WorkQueue&)            = delete;
        WorkQueue& operator=(const WorkQueue&) = delete;

        /**
         * @brief Dépose une tâche.
         * @returns `false` si la file est pleine. L'appelant doit alors décider
         *          de réessayer, de fusionner ou de refuser — jamais de bloquer
         *          un gestionnaire d'interruption.
         */
        [[nodiscard]] bool Submit(Task& task) {
            const memory::LockGuard guard(m_lock);
            if (m_count == CAPACITY) {
                return false;
            }
            m_tasks[m_tail] = &task;
            m_tail          = (m_tail + 1) % CAPACITY;
            ++m_count;
            return true;
        }

        /**
         * @brief Exécute une tâche, s'il y en a une.
         *
         * @returns `true` si une tâche a été exécutée.
         *
         * @note `Run` est appelé sans verrou. Une tâche qui soumet à nouveau
         *       dans la même file est donc sûre.
         * @note À appeler depuis un fil, pas depuis un gestionnaire
         *       d'interruption : une tâche peut rendre la main ou prendre un
         *       verrou qui attend un autre fil.
         */
        bool RunOne() {
            Task* task = nullptr;
            {
                const memory::LockGuard guard(m_lock);
                if (m_count == 0) {
                    return false;
                }
                task            = m_tasks[m_head];
                m_tasks[m_head] = nullptr;
                m_head          = (m_head + 1) % CAPACITY;
                --m_count;
            }

            task->Run();
            return true;
        }

        /**
         * @brief Exécute au plus `budget` tâches.
         * @returns Le nombre de tâches exécutées.
         */
        std::size_t Drain(std::size_t budget = CAPACITY) {
            std::size_t ran = 0;
            while (ran < budget && RunOne()) {
                ++ran;
            }
            return ran;
        }

        [[nodiscard]] std::size_t Count() const {
            const memory::LockGuard guard(m_lock);
            return m_count;
        }

        [[nodiscard]] bool IsEmpty() const { return Count() == 0; }
        [[nodiscard]] bool IsFull() const { return Count() == CAPACITY; }

    private:
        Task*       m_tasks[CAPACITY]{};
        std::size_t m_head  = 0;
        std::size_t m_tail  = 0;
        std::size_t m_count = 0;

        mutable memory::IrqSpinlock m_lock;
    };

} // namespace aura::kernel::sched
