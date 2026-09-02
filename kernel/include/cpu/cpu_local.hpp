#pragma once

/**
 * @brief Etat logiciel propre à un processeur.
 *
 * Chaque cœur possede un CpuLocal et un seul. La structure rassemble tout ce
 * qui n'à de sens que pour un cœur donne : son identite, son etat d'avancement
 * dans la sequence de demarrage, sa pile noyau, le fil qu'il execute, son
 * ordonnanceur local et ses compteurs.
 *
 * ## Propriete et duree de vie
 *
 * Les CpuLocal sont des objets statiques du noyau, propriete de CpuTopology :
 * ils existent d'un bout a l'autre de la vie du système et ne sont jamais ni
 * alloues, ni liberes, ni deplaces. Une reference obtenue de CpuTopology reste
 * donc valide indéfiniment — ce qui est indispensable, un cœur secondaire ayant
 * besoin de la sienne avant que le tas n'existe de son point de vue.
 *
 * ## Garanties SMP
 *
 * Seul `status` est ecrit par un cœur autre que son proprietaire : le cœur
 * d'amorçage l'observe pour savoir ou en est un cœur secondaire. Il est donc
 * atomique. Les autres champs sont ecrits par le cœur proprietaire uniquement.
 *
 * Chaque CpuLocal est aligne sur une ligne de cache : deux cœurs qui mettent a
 * jour leurs statistiques respectives ne doivent pas se disputer la meme ligne.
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
     * @brief Avancement d'un cœur dans la sequence de demarrage.
     *
     * Nomme CpuStatus et non CpuState : ce dernier designerait tout aussi bien
     * l'ensemble de l'etat logiciel du cœur, qui est CpuLocal.
     */
    enum class CpuStatus : std::uint32_t {
        Offline = 0,  ///< Declare par le firmware, jamais demarre.
        Starting,     ///< Reveille, n'a pas encore signale son arrivee.
        Online,       ///< Operationnel : il execute du code du noyau.
        Stopping,     ///< On lui a demande de s'arreter.
        Halted,       ///< Arrete ; il ne repondra plus qu'à un nouveau demarrage.
    };

    /// Nom lisible d'un etat, pour les journaux et les tests.
    const char* CpuStatusName(CpuStatus status);

    /// Compteurs tenus par chaque cœur pour lui-meme.
    struct CpuStatistics {
        std::uint64_t interrupts     = 0;  ///< Interruptions traitees.
        std::uint64_t context_switch = 0;  ///< Commutations de contexte.
        std::uint64_t ipi_received   = 0;  ///< Interruptions inter-processeurs recues.
        std::uint64_t idle_ticks     = 0;  ///< Ticks passes dans le fil de repos.
    };

    /// Taille d'une ligne de cache supposee, pour eviter le faux partage.
    inline constexpr std::size_t CACHE_LINE_SIZE = 64;

    class alignas(CACHE_LINE_SIZE) CpuLocal {
    public:
        CpuLocal() = default;

        // Un CpuLocal est l'unique representant d'un cœur physique : le copier
        // creerait un second etat pour le meme materiel.
        CpuLocal(const CpuLocal&)            = delete;
        CpuLocal& operator=(const CpuLocal&) = delete;

        // --- Identite, fixee une fois pour toutes a l'amorçage ---

        [[nodiscard]] CpuId         Id() const { return m_id; }
        [[nodiscard]] HardwareCpuId HardwareId() const { return m_hardware_id; }
        [[nodiscard]] bool          IsUsable() const { return m_usable; }
        [[nodiscard]] bool          IsBootCpu() const { return m_id == BOOT_CPU; }

        // --- Etat, seul champ lu et ecrit par d'autres cœurs ---

        [[nodiscard]] CpuStatus Status() const {
            return static_cast<CpuStatus>(m_status.Load());
        }

        void SetStatus(CpuStatus status) {
            // Ordre par defaut (sequentiel) : le passage a Online doit etre
            // observe apres tout ce que le cœur a ecrit avant de l'annoncer.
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
        // `PerCpu<Scheduler>`, indexé par le même identifiant logique. Un
        // pointeur de plus n'apporterait qu'une occasion de désaccord entre deux
        // façons d'atteindre le même objet.

        [[nodiscard]] sched::Thread* CurrentThread() const { return m_current_thread; }
        [[nodiscard]] sched::Thread* IdleThread() const { return m_idle_thread; }

        void SetCurrentThread(sched::Thread* thread) { m_current_thread = thread; }
        void SetIdleThread(sched::Thread* thread) { m_idle_thread = thread; }

        // --- Préemption ---
        //
        // Un compteur, et non un booléen : les sections critiques s'imbriquent,
        // et un booléen rendrait la main dès la première sortie alors qu'une
        // section englobante l'interdit encore.

        /// Interdit la préemption sur ce cœur. Réentrant.
        void DisablePreemption() { ++m_preempt_depth; }

        /// Autorise à nouveau la préemption. @returns `true` si elle redevient permise.
        bool EnablePreemption() {
            KERNEL_REQUIRE(m_preempt_depth != 0,
                           "CpuLocal : sortie d'une section critique jamais entrée");
            return --m_preempt_depth == 0;
        }

        [[nodiscard]] bool          IsPreemptible() const { return m_preempt_depth == 0; }
        [[nodiscard]] std::uint32_t PreemptionDepth() const { return m_preempt_depth; }

        /// Profondeur d'imbrication des interruptions en cours de traitement.
        [[nodiscard]] std::uint32_t InterruptDepth() const { return m_interrupt_depth; }
        void EnterInterrupt() { ++m_interrupt_depth; }
        void LeaveInterrupt() {
            KERNEL_REQUIRE(m_interrupt_depth != 0,
                           "CpuLocal : sortie d'une interruption jamais entrée");
            --m_interrupt_depth;
        }

        // --- Statistiques, tenues par le cœur pour lui-meme ---

        [[nodiscard]] CpuStatistics&       Statistics() { return m_statistics; }
        [[nodiscard]] const CpuStatistics& Statistics() const { return m_statistics; }

    private:
        friend class CpuTopology;

        /// Reserve a CpuTopology : l'identite ne se fixe qu'à la construction
        /// de la table, et ne change plus jamais ensuite.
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
