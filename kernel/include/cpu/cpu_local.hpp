#pragma once

/**
 * @file cpu_local.hpp
 * @brief État logiciel propre à un processeur.
 *
 * Chaque cœur possède un CpuLocal et un seul[cite: 57]. La structure rassemble tout ce
 * qui n'a de sens que pour un cœur donné : son identité, son état d'avancement
 * dans la séquence de démarrage, sa pile noyau, le fil qu'il exécute, son
 * ordonnanceur local et ses compteurs[cite: 57].
 *
 * ## Propriété et durée de vie
 *
 * Les CpuLocal sont des objets statiques du noyau, propriété de CpuTopology :
 * ils existent d'un bout à l'autre de la vie du système et ne sont jamais ni
 * alloués, ni libérés, ni déplacés[cite: 57]. Une référence obtenue de CpuTopology reste
 * donc valide indéfiniment — ce qui est indispensable, un cœur secondaire ayant
 * besoin de la sienne avant que le tas n'existe de son point de vue[cite: 57].
 *
 * ## Garanties SMP
 *
 * Seul `status` est écrit par un cœur autre que son propriétaire : le cœur
 * d'amorçage l'observe pour savoir où en est un cœur secondaire[cite: 57]. Il est donc
 * atomique[cite: 57]. Les autres champs sont écrits par le cœur propriétaire uniquement[cite: 57].
 *
 * Chaque CpuLocal est aligné sur une ligne de cache : deux cœurs qui mettent à
 * jour leurs statistiques respectives ne doivent pas se disputer la même ligne[cite: 57].
 */

#include <cstddef>
#include <cstdint>

#include "cpu/cpu_id.hpp"
#include "lib/contract.hpp"
#include "memory/core/address.hpp"
#include "memory/sync/atomic.hpp"

namespace kernel {

    namespace sched {
        class Thread;
    }

    /**
     * @brief Avancement d'un cœur dans la séquence de démarrage.
     *
     * Nommé CpuStatus et non CpuState : ce dernier désignerait tout aussi bien
     * l'ensemble de l'état logiciel du cœur, qui est CpuLocal[cite: 57].
     */
    enum class CpuStatus : std::uint32_t {
        Offline = 0,  ///< Déclaré par le firmware, jamais démarré.
        Starting,     ///< Réveillé, n'a pas encore signalé son arrivée.
        Online,       ///< Opérationnel : il exécute du code du noyau.
        Stopping,     ///< On lui a demandé de s'arrêter.
        Halted,       ///< Arrêté ; il ne répondra plus qu'à un nouveau démarrage.
    };

    /// Nom lisible d'un état, pour les journaux et les tests[cite: 57].
    const char* CpuStatusName(CpuStatus status);

    /// Compteurs tenus par chaque cœur pour lui-même[cite: 57].
    struct CpuStatistics {
        std::uint64_t interrupts     = 0;  ///< Interruptions traitées.
        std::uint64_t context_switch = 0;  ///< Commutations de contexte.
        std::uint64_t ipi_received   = 0;  ///< Interruptions inter-processeurs reçues.
        std::uint64_t idle_ticks     = 0;  ///< Ticks passés dans le fil de repos.
    };

    /// Taille d'une ligne de cache supposée, pour éviter le faux partage[cite: 57].
    inline constexpr std::size_t CACHE_LINE_SIZE = 64;

    class alignas(CACHE_LINE_SIZE) CpuLocal {
    public:
        CpuLocal() = default;

        // Un CpuLocal est l'unique représentant d'un cœur physique : le copier
        // créerait un second état pour le même matériel[cite: 57].
        CpuLocal(const CpuLocal&)            = delete;
        CpuLocal& operator=(const CpuLocal&) = delete;

        // --- Identité, fixée une fois pour toutes à l'amorçage ---

        [[nodiscard]] CpuId         Id() const { return m_id; }
        [[nodiscard]] HardwareCpuId HardwareId() const { return m_hardware_id; }
        [[nodiscard]] bool          IsUsable() const { return m_usable; }
        [[nodiscard]] bool          IsBootCpu() const { return m_id == BOOT_CPU; }

        // --- État, seul champ lu et écrit par d'autres cœurs ---

        [[nodiscard]] CpuStatus Status() const {
            return static_cast<CpuStatus>(m_status.Load());
        }

        void SetStatus(CpuStatus status) {
            // Ordre par défaut (séquentiel) : le passage à Online doit être
            // observé après tout ce que le cœur a écrit avant de l'annoncer[cite: 57].
            m_status.Store(static_cast<std::uint32_t>(status));
        }

        [[nodiscard]] bool IsOnline() const { return Status() == CpuStatus::Online; }

        // --- Pile noyau du cœur ---

        [[nodiscard]] memory::VirtualAddress KernelStackTop() const {
            return m_kernel_stack_top;
        }
        void SetKernelStackTop(memory::VirtualAddress top) { m_kernel_stack_top = top; }

        // --- Ordonnancement ---
        //
        // L'ordonnanceur lui-même ne figure pas ici : il vit dans un
        // `PerCpu<Scheduler>`, indexé par le même identifiant logique[cite: 57]. Un
        // pointeur de plus n'apporterait qu'une occasion de désaccord entre deux
        // façons d'atteindre le même objet[cite: 57].

        [[nodiscard]] sched::Thread* CurrentThread() const { return m_current_thread; }
        [[nodiscard]] sched::Thread* IdleThread() const { return m_idle_thread; }

        void SetCurrentThread(sched::Thread* thread) { m_current_thread = thread; }
        void SetIdleThread(sched::Thread* thread) { m_idle_thread = thread; }

        // --- Préemption ---
        //
        // Un compteur, et non un booléen : les sections critiques s'imbriquent,
        // et un booléen rendrait la main dès la première sortie alors qu'une
        // section englobante l'interdit encore[cite: 57].

        /// Interdit la préemption sur ce cœur. Réentrant[cite: 57].
        void DisablePreemption() { ++m_preempt_depth; }

        /// Autorise à nouveau la préemption. @returns `true` si elle redevient permise[cite: 57].
        bool EnablePreemption() {
            KERNEL_REQUIRE(m_preempt_depth != 0,
                           "CpuLocal : sortie d'une section critique jamais entrée");
            return --m_preempt_depth == 0;
        }

        [[nodiscard]] bool          IsPreemptible() const { return m_preempt_depth == 0; }
        [[nodiscard]] std::uint32_t PreemptionDepth() const { return m_preempt_depth; }

        /// Profondeur d'imbrication des interruptions en cours de traitement[cite: 57].
        [[nodiscard]] std::uint32_t InterruptDepth() const { return m_interrupt_depth; }
        void EnterInterrupt() { ++m_interrupt_depth; }
        void LeaveInterrupt() {
            KERNEL_REQUIRE(m_interrupt_depth != 0,
                           "CpuLocal : sortie d'une interruption jamais entrée");
            --m_interrupt_depth;
        }

        // --- Statistiques, tenues par le cœur pour lui-même ---

        [[nodiscard]] CpuStatistics&       Statistics() { return m_statistics; }
        [[nodiscard]] const CpuStatistics& Statistics() const { return m_statistics; }

    private:
        friend class CpuTopology;

        /// Réservé à CpuTopology : l'identité ne se fixe qu'à la construction
        /// de la table, et ne change plus jamais ensuite[cite: 57].
        void Describe(CpuId id, HardwareCpuId hardware_id, bool usable) {
            m_id          = id;
            m_hardware_id = hardware_id;
            m_usable      = usable;
        }

        CpuId         m_id{};
        HardwareCpuId m_hardware_id{};
        bool          m_usable = false;

        memory::Atomic<std::uint32_t> m_status{
            static_cast<std::uint32_t>(CpuStatus::Offline)};

        memory::VirtualAddress m_kernel_stack_top{};

        sched::Thread* m_current_thread = nullptr;
        sched::Thread* m_idle_thread    = nullptr;

        std::uint32_t  m_preempt_depth   = 0;
        std::uint32_t  m_interrupt_depth = 0;

        CpuStatistics m_statistics{};
    };

} /* namespace kernel */