#pragma once

/**
 * @brief Registre des processeurs de la machine.
 *
 * CpuTopology est la table de correspondance entre le monde du firmware —
 * des identifiants materiels epars — et celui du noyau — des identifiants
 * logiques denses. Elle est construite une fois, a l'amorcage, a partir de la
 * liste que HAL::BootInfo a extraite de l'ACPI ou du Device Tree, et n'est plus
 * modifiee ensuite : seul l'etat de chaque coeur evolue.
 *
 * ## Invariants
 *
 * - Le coeur d'amorcage porte toujours CpuId(0), quel que soit son rang dans
 *   l'enumeration du firmware. Rien n'oblige le firmware a le citer en premier
 *   — OpenSBI, en particulier, choisit librement le hart qu'il demarre.
 * - Les identifiants logiques sont denses : `0..Count()-1`, sans trou.
 * - Un identifiant materiel n'apparait qu'une fois.
 *
 * ## Propriete
 *
 * La table possede les CpuLocal ; ils sont statiques et ne sont jamais liberes.
 *
 * ## Garanties SMP
 *
 * La construction a lieu sur le coeur d'amorcage, avant tout demarrage de coeur
 * secondaire : elle n'a pas besoin de verrou. Les lectures qui suivent portent
 * sur des champs constants, sauf `Status()` qui est atomique.
 */

#include <cstddef>

#include "cpu/cpu_id.hpp"
#include "cpu/cpu_local.hpp"
#include "hal/boot_info.hpp"
#include "lib/option.hpp"

namespace kernel {

    /// Nombre maximal de processeurs pris en charge par cette compilation.
    inline constexpr std::size_t MAX_CPUS = HAL::MAX_PROCESSORS;

    class CpuTopology {
    public:
        /**
         * @brief Construire la table a partir de la liste du firmware.
         *
         * @param info            Informations de demarrage, deja remplies.
         * @param boot_hardware_id Identifiant materiel du coeur qui execute cet
         *                         appel ; il recevra CpuId(0).
         * @returns `false` si la liste est vide — ce qui ne devrait pas arriver,
         *          la HAL y inscrivant au minimum le coeur d'amorcage.
         *
         * @post Count() >= 1, le coeur d'amorcage est Online, les autres Offline.
         */
        bool Initialise(const HAL::BootInfo& info, HardwareCpuId boot_hardware_id);

        /// Nombre de processeurs declares par le firmware.
        [[nodiscard]] std::size_t Count() const { return m_count; }

        /// Nombre de processeurs actuellement en ligne.
        [[nodiscard]] std::size_t OnlineCount() const;

        /// Nombre de processeurs que le firmware declare demarrables.
        [[nodiscard]] std::size_t UsableCount() const;

        /// L'etat du coeur d'amorcage. Precondition : Initialise() a reussi.
        [[nodiscard]] CpuLocal& BootCpu() { return m_cpus[BOOT_CPU.Index()]; }

        /**
         * @brief Acces a un processeur par son identifiant logique.
         * @returns NONE si l'identifiant sort des bornes.
         */
        [[nodiscard]] lib::Option<CpuLocal*> GetCpu(CpuId id);

        /// Traduire un identifiant materiel en identifiant logique.
        [[nodiscard]] lib::Option<CpuId> Lookup(HardwareCpuId hardware_id) const;

        /**
         * @brief Le processeur qui execute cet appel.
         *
         * La resolution se fait aujourd'hui par recherche sur l'identifiant
         * materiel, ce qui coute un parcours de la table. Le registre per-CPU
         * (GS_BASE, TPIDR_EL1, tp) la remplacera par une simple lecture des que
         * les donnees per-CPU seront en place ; l'interface, elle, ne bougera pas.
         */
        [[nodiscard]] CpuLocal& Current();

        [[nodiscard]] bool IsInitialised() const { return m_count != 0; }

    private:
        CpuLocal    m_cpus[MAX_CPUS];
        std::size_t m_count = 0;
    };

    /// Instance unique du registre, en memoire statique.
    CpuTopology& Topology();

} /* namespace kernel */
