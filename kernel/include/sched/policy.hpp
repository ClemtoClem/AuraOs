#pragma once

/**
 * @file policy.hpp
 * @brief Politique d'ordonnancement : qui prend la main, et pour combien de temps.
 *
 * ## Un Concept, et non une classe virtuelle
 *
 * La règle du projet est écrite au §3.6.2 : table virtuelle là où l'ensemble se
 * constitue à l'exécution, Concept là où le choix est connu à la compilation. Une
 * politique d'ordonnancement se choisit à la construction du noyau, et `OnTick`
 * est le chemin le plus chaud du système — une indirection y serait payée à
 * chaque tick, sur chaque cœur.
 *
 * La politique est donc un paramètre de type de `LocalScheduler`, comme le
 * backend de pagination l'est d'`AddressSpace`.
 */

#include <concepts>

#include "lib/option.hpp"
#include "lib/ref.hpp"
#include "sched/thread.hpp"
#include "sched/types.hpp"

namespace kernel::sched {

    /**
     * @brief Ce qu'une politique d'ordonnancement doit savoir faire.
     *
     * Elle ne commute rien et ne connaît aucun cœur : elle range des fils et dit
     * lequel prendre. Tout le reste — sauvegarde du contexte, changement de pile,
     * point de bascule — appartient à l'ordonnanceur.
     */
    template <typename T>
    concept SchedulerPolicy = requires(T& policy, Thread& thread) {
        /// Range un fil devenu exécutable.
        { policy.Enqueue(thread) } -> std::same_as<void>;

        /// Retire le prochain fil à exécuter, s'il y en a un.
        { policy.Dequeue() } -> std::same_as<lib::Option<lib::RefMut<Thread>>>;

        /// Le fil courant rend la main sans être terminé.
        { policy.Yield(thread) } -> std::same_as<void>;

        /// Un tick vient de passer. @returns si une commutation s'impose.
        { policy.OnTick(thread) } -> std::same_as<RescheduleHint>;

        /// Nombre de fils en attente, tous niveaux confondus.
        { policy.ReadyCount() } -> std::same_as<std::size_t>;
    };

    /**
     * @brief Priorités fixes, tourniquet à l'intérieur de chaque niveau.
     *
     * Le fil le plus urgent passe toujours devant ; à égalité, les fils
     * s'alternent dans leur ordre d'arrivée. C'est la politique la plus simple
     * qui soit à la fois utile et honnête.
     *
     * ## Ce qu'elle ne fait pas, délibérément
     *
     * Aucun vieillissement : un fil de priorité basse peut ne jamais s'exécuter
     * si un fil urgent reste prêt en permanence. Ce n'est pas un oubli — c'est le
     * comportement attendu d'une politique à priorités fixes, et le corriger
     * demande de mesurer, pas de deviner. La note vaut d'être écrite plutôt que
     * découverte à l'usage.
     *
     * ## Files intrusives
     *
     * Le chaînage vit dans le fil lui-même (`Thread::next`). La politique
     * n'alloue donc rien, ce qui la rend utilisable depuis un contexte
     * d'interruption — et ce qui évite qu'un manque de mémoire empêche de
     * remettre en file un fil qui vient de rendre la main.
     */
    class PriorityRoundRobin {
    public:
        constexpr PriorityRoundRobin() = default;

        /// @copydoc SchedulerPolicy
        void Enqueue(Thread& thread);

        /// @copydoc SchedulerPolicy
        [[nodiscard]] lib::Option<lib::RefMut<Thread>> Dequeue();

        /// @copydoc SchedulerPolicy
        void Yield(Thread& thread);

        /// @copydoc SchedulerPolicy
        [[nodiscard]] RescheduleHint OnTick(Thread& current);

        /// @copydoc SchedulerPolicy
        [[nodiscard]] std::size_t ReadyCount() const { return m_count; }

        /// Nombre de fils en attente à un niveau de priorité donné.
        [[nodiscard]] std::size_t ReadyCount(Priority priority) const;

    private:
        /// Une file par niveau : la tête est prise, la queue reçoit.
        struct Queue {
            Thread* head = nullptr;
            Thread* tail = nullptr;
            std::size_t count = 0;
        };

        void Push(Queue& queue, Thread& thread);
        [[nodiscard]] Thread* Pop(Queue& queue);

        Queue       m_levels[Priority::LEVELS]{};
        std::size_t m_count = 0;
    };

    static_assert(SchedulerPolicy<PriorityRoundRobin>,
                  "PriorityRoundRobin doit satisfaire le contrat qu'elle incarne.");

} /* namespace kernel::sched */
