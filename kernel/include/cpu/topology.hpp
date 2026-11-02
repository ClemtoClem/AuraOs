#pragma once

/**
 * @file topology.hpp
 * @brief Registre des processeurs de la machine.
 *
 * CpuTopology est la table de correspondance entre le monde du firmware —
 * des identifiants matériels épars — et celui du noyau — des identifiants
 * logiques denses[cite: 62]. Elle est construite une fois, à l'amorçage, à partir de la
 * liste que HAL::BootInfo a extraite de l'ACPI ou du Device Tree, et n'est plus
 * modifiée ensuite : seul l'état de chaque cœur évolue[cite: 62].
 *
 * ## Invariants
 *
 * - Le cœur d'amorçage porte toujours CpuId(0), quel que soit son rang dans
 *   l'énumération du firmware[cite: 62]. Rien n'oblige le firmware à le citer en premier
 *   — OpenSBI, en particulier, choisit librement le hart qu'il démarre[cite: 62].
 * - Les identifiants logiques sont denses : `0..Count()-1`, sans trou[cite: 62].
 * - Un identifiant matériel n'apparaît qu'une fois[cite: 62].
 *
 * ## Propriété
 *
 * La table possède les CpuLocal ; ils sont statiques et ne sont jamais libérés[cite: 62].
 *
 * ## Garanties SMP
 *
 * La construction a lieu sur le cœur d'amorçage, avant tout démarrage de cœur
 * secondaire : elle n'a pas besoin de verrou[cite: 62]. Les lectures qui suivent portent
 * sur des champs constants, sauf `Status()` qui est atomique[cite: 62].
 */

#include <cstddef>

#include "cpu/cpu_id.hpp"
#include "cpu/cpu_local.hpp"
#include "hal/boot_info.hpp"
#include "lib/option.hpp"

namespace kernel {

    /// Nombre maximal de processeurs pris en charge par cette compilation[cite: 62].
    inline constexpr std::size_t MAX_CPUS = HAL::MAX_PROCESSORS;

    class CpuTopology {
    public:
        /**
         * @brief Construire la table à partir de la liste du firmware.
         *
         * @param info             Informations de démarrage, déjà remplies[cite: 62].
         * @param boot_hardware_id Identifiant matériel du cœur qui exécute cet
         *                         appel ; il recevra CpuId(0)[cite: 62].
         * @returns `false` si la liste est vide — ce qui ne devrait pas arriver,
         *          la HAL y inscrivant au minimum le cœur d'amorçage[cite: 62].
         *
         * @post Count() >= 1, le cœur d'amorçage est Online, les autres Offline[cite: 62].
         */
        bool Initialise(const HAL::BootInfo& info, HardwareCpuId boot_hardware_id);

        /// Nombre de processeurs déclarés par le firmware[cite: 62].
        [[nodiscard]] std::size_t Count() const { return m_count; }

        /// Nombre de processeurs actuellement en ligne[cite: 62].
        [[nodiscard]] std::size_t OnlineCount() const;

        /// Nombre de processeurs que le firmware déclare démarrables[cite: 62].
        [[nodiscard]] std::size_t UsableCount() const;

        /// L'état du cœur d'amorçage. Précondition : Initialise() a réussi[cite: 62].
        [[nodiscard]] CpuLocal& BootCpu() { return m_cpus[BOOT_CPU.Index()]; }

        /**
         * @brief Accès à un processeur par son identifiant logique.
         * @returns NONE si l'identifiant sort des bornes[cite: 62].
         */
        [[nodiscard]] lib::Option<CpuLocal*> GetCpu(CpuId id);

        /// Traduire un identifiant matériel en identifiant logique[cite: 62].
        [[nodiscard]] lib::Option<CpuId> Lookup(HardwareCpuId hardware_id) const;

        /**
         * @brief Le processeur qui exécute cet appel.
         *
         * La résolution passe par le registre per-CPU — GS_BASE, TPIDR_EL1 ou
         * tp selon l'architecture — soit une seule lecture, quel que soit le
         * nombre de cœurs[cite: 62]. Le parcours de la table ne subsiste qu'en repli,
         * pour l'intervalle où le registre n'est pas encore armé[cite: 62].
         */
        [[nodiscard]] CpuLocal& Current();

        [[nodiscard]] bool IsInitialised() const { return m_count != 0; }

    private:
        CpuLocal    m_cpus[MAX_CPUS];
        std::size_t m_count = 0;
    };

    /// Instance unique du registre, en mémoire statique[cite: 62].
    CpuTopology& Topology();

} /* namespace kernel */