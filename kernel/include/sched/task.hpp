#pragma once

/**
 * @file task.hpp
 * @brief Ce qu'un fil exécute, séparé du fil qui l'exécute.
 *
 * ## Deux notions, deux durées de vie
 * Un `Thread` est une **ressource d'exécution** : une pile, un contexte, un
 * état, une place dans une file. Une `Task` est le **travail** : un nom, une
 * classe, un corps à exécuter. Les confondre marche tant qu'il n'existe qu'un
 * seul type de travail — et cesse de marcher dès qu'on veut un service, un
 * pilote, un travailleur différé ou une tâche utilisateur.
 *
 * `Task` est donc l'abstraction, `Thread` l'implémentation : c'est un pont, au
 * sens des patterns, entre ce que le noyau veut faire et la façon dont il le
 * fait. Un `Task` peut être confié à un fil du noyau aujourd'hui, à un fil
 * utilisateur demain, sans que son code change.
 *
 * ## Propriété
 * La tâche appartient à son créateur. Le fil ne la détruit jamais : il faut
 * qu'elle survive tant qu'il peut appeler `Run`. Les tâches intégrées au noyau
 * sont donc statiques ou possédées par le service qui les a créées.
 *
 * ## Ce que la classe n'est pas
 * Ce n'est pas une unité d'ordonnancement. La priorité, le quantum et
 * l'affinité appartiennent au `Thread`. Une tâche ne décide pas quand elle
 * s'exécute ; elle décide seulement ce qu'elle fait quand elle a la main.
 */

#include <cstdint>

namespace aura::kernel::sched {

    /**
     * @brief Rôle d'une tâche dans le système.
     *
     * La classe sert au diagnostic, au classement et aux politiques futures —
     * un travailleur différé n'a pas la même priorité qu'un service interactif.
     * Elle ne change rien à l'élection tant que la politique ne la consulte pas.
     */
    enum class TaskClass : std::uint8_t {
        Kernel,   ///< Fil interne du noyau : tests, amorçage, entretien.
        User,     ///< Fil d'un espace utilisateur.
        Service,  ///< Service du userland : compositeur, shell, session.
        Driver,   ///< Pilote, ou travail pour le compte d'un pilote.
        Worker,   ///< Travail différé : bas de gestionnaire, file d'achèvement.
        Idle,     ///< Fil de repos d'un cœur.
        Other,    ///< Rôle non classé.
    };

    const char* Describe(TaskClass task_class);

    /**
     * @brief Un travail exécutable par un fil.
     *
     * Invariants : `Name()` rend une chaîne stable pendant toute la vie de la
     * tâche ; `Run()` peut être appelé une seule fois par fil auquel la tâche
     * est confiée.
     */
    class Task {
    public:
        Task()                         = default;
        Task(const Task&)              = delete;
        Task& operator=(const Task&)   = delete;

        virtual ~Task() = default;

        [[nodiscard]] virtual const char* Name() const = 0;

        /// Rôle de la tâche. `Kernel` par défaut : une tâche ne se déclare pas
        /// service sans le dire.
        [[nodiscard]] virtual TaskClass Class() const { return TaskClass::Kernel; }

        /// Corps de la tâche. Ne rend pas la main au fil : c'est le fil qui
        /// termine après elle.
        virtual void Run() = 0;

        /**
         * @brief Demande un arrêt coopératif.
         *
         * Comme pour un processus, l'arrêt n'est pas une destruction : la
         * tâche consulte le drapeau et rend la main proprement. Une tâche qui
         * ne le consulte jamais ne s'arrête pas — c'est visible, et préférable
         * à une pile libérée sous ses pieds.
         */
        virtual void RequestStop() {}

        /// `true` quand le corps a fini son travail. Sert au diagnostic.
        [[nodiscard]] virtual bool IsFinished() const { return false; }
    };

} // namespace aura::kernel::sched
