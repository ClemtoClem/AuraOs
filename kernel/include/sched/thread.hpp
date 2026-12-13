#pragma once

/**
 * @file thread.hpp
 * @brief Fil d'exécution du noyau.
 *
 * ## Ce qu'un fil est, et ce qu'il n'est pas
 * Un `Thread` réunit ce qu'il faut pour reprendre une exécution interrompue :
 * un contexte matériel, une pile, un état, une priorité. Il ne contient **aucun**
 * registre en clair — ceux-ci vivent dans `HAL::Thread::Context`, que seul
 * l'assembleur de commutation manipule. C'est la séparation exigée par le
 * §3.4.11 : l'ordonnanceur décide *qui* s'exécute, jamais *comment* on y bascule.
 *
 * ## Propriété
 * Un fil possède sa pile, prise au gestionnaire de mémoire physique. Elle lui est
 * rendue à sa destruction — jamais avant : une pile libérée pendant que le fil
 * s'y exécute encore est une corruption dont on ne retrouve pas la cause.
 */

#include <cstdint>

#include "cpu/cpu_id.hpp"
#include "hal/thread.hpp"
#include "lib/string.hpp"
#include "memory/core/address.hpp"
#include "memory/pma/zone.hpp"
#include "sched/task.hpp"
#include "sched/types.hpp"

namespace aura::kernel::sched {

    // Identifiant d'un fil, unique et jamais réattribué.
    class ThreadId {
    public:
        using ValueType = std::uint64_t;

        constexpr ThreadId() = default;
        constexpr explicit ThreadId(ValueType value) : m_value(value) {}

        [[nodiscard]] constexpr ValueType Value() const { return m_value; }
        [[nodiscard]] constexpr bool
      IsValid() const { return m_value != 0; }

        friend constexpr bool operator==(ThreadId left, ThreadId right) {
            return left.m_value == right.m_value;
        }
        friend constexpr bool operator!=(ThreadId left, ThreadId right) {
            return left.m_value != right.m_value;
        }

    private:
        ValueType m_value = 0;
    };

    /**
     * @brief Un fil d'exécution.
     *
     * Invariants : un fil `Running` est le fil courant d'exactement un cœur ; un
     * fil `Ready` figure dans exactement une file d'attente ; un fil `Created`
     * n'est nulle part.
     *
     * Garanties SMP : aucune en propre. C'est l'ordonnanceur qui sérialise les
     * changements d'état, lui seul sachant lesquels doivent être atomiques
     * ensemble.
     */
    class Thread {
    public:
        // Signature du point d'entrée d'un fil.
        using Entry = HAL::Thread::Entry;

        Thread()                         = default;
        Thread(const Thread&)            = delete;
        Thread& operator=(const Thread&) = delete;

        /**
         * @brief Prépare le fil : pile, contexte, état.
         * 
         * @param id         Identifiant, attribué par l'ordonnanceur.
         * @param entry      Fonction exécutée au premier basculement.
         * @param argument   Valeur transmise à @p entry.
         * @param name       Nom court, pour les diagnostics. Non copié.
         * @param priority   Priorité initiale.
         * @param frames     Gestionnaire physique, source de la pile.
         * @param stack_size Taille de pile, arrondie à la page supérieure.
         * 
         * @returns `false` si la pile n'a pas pu être obtenue. Le fil reste alors
         *          inutilisable, et l'appelant doit renoncer plutôt que de
         *          l'insérer dans une file.
         * 
         * @post En cas de succès, l'état est `Created` : le fil est prêt à être
         *       mis en file, mais n'y est pas encore.
         */
        [[nodiscard]] bool Initialise(
            ThreadId id,
            Entry entry,
            void* argument,
            const char* name,
            Priority priority,
            memory::PhysicalMemoryManager& frames,
            std::size_t stack_size = HAL::Thread::DEFAULT_STACK_SIZE,
            TaskClass task_class = TaskClass::Kernel);

        // Rend la pile au gestionnaire physique. Le fil devient inutilisable.
        void Release();

        // --- Identité ---
        [[nodiscard]] ThreadId
        Id() const { return m_id; }
        [[nodiscard]] lib::StringView Name() const { return lib::StringView{m_name}; }
        [[nodiscard]] TaskClass      Class() const { return m_class; }
        [[nodiscard]] Priority
        GetPriority() const { return m_priority; }
        void SetPriority(Priority priority) { m_priority = priority; }

        // --- État ---
        [[nodiscard]] ThreadState State() const { return m_state; }

        /**
         * @brief Change l'état, en vérifiant que la transition est permise.
         * 
         * Les transitions interdites ne sont pas ignorées mais fatales : un fil
         * qui passerait de `Terminated` à `Ready` serait réélu alors que sa pile
         * a été rendue, et la corruption qui s'ensuivrait n'aurait plus aucun
         * rapport visible avec sa cause.
         */
        void SetState(ThreadState state);

        // `true` si la transition serait acceptée par SetState.
        [[nodiscard]] static bool IsTransitionAllowed(ThreadState from, ThreadState to);

        [[nodiscard]] bool IsRunnable() const {
            return m_state == ThreadState::Ready || m_state == ThreadState::Running;
        }

        // --- Affinité ---
        /**
         * @brief Cœur sur lequel ce fil est censé s'exécuter.
         * 
         * Une affinité stricte à un seul cœur pour l'instant : c'est ce dont le
         * placement a besoin, et un masque de cœurs ne servirait qu'une fois la
         * migration écrite. L'élargir plus tard ne changera pas les appelants,
         * qui ne lisent que ce champ.
         */
        [[nodiscard]] CpuId Affinity() const { return m_affinity; }
        void SetAffinity(CpuId cpu) { m_affinity = cpu; }

        // --- Ordonnancement ---
        [[nodiscard]] TimeSlice& Quantum() { return m_quantum; }
        void ResetQuantum() { m_quantum = TimeSlice{DEFAULT_QUANTUM_TICKS}; }

        // Nombre de fois que ce fil a pris la main. Sert de preuve de progrès.
        [[nodiscard]] std::uint64_t RunCount() const { return m_runs; }
        void NoteRun() { ++m_runs; }

        // --- Contexte matériel ---
        [[nodiscard]] HAL::Thread::Context& Context() { return m_context; }

        // Chaînage intrusif : le fil vit dans la file, la file n'alloue rien.
        Thread* next = nullptr;

        /// Échéance d'un fil `Sleeping`, en millisecondes de `HAL::Timer::UptimeMs`.
        std::uint64_t wake_ms = 0;

    private:
        ThreadId
             m_id{};
        CpuId
                m_affinity{};
        const char*
          m_name    = "";
        ThreadState
          m_state   = ThreadState::Created;
        TaskClass
             m_class   = TaskClass::Kernel;
        Priority
             m_priority{};
        TimeSlice
            m_quantum{};
        std::uint64_t
        m_runs    = 0;

        HAL::Thread::Context m_context{};

        memory::PhysicalMemoryManager* m_frames = nullptr;
        memory::PhysicalPage
           m_stack{};
        std::uint64_t
                  m_stack_pages = 0;
    };

}
 // namespace aura::kernel::sched