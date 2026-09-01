#pragma once

/**
 * @brief Allocateur lineaire d'amorçage.
 *
 * ## Le probleme de la poule et de l'oeuf
 *
 * Le gestionnaire de memoire physique a besoin de memoire pour ses propres
 * structures — bitmap, listes buddy, tableau de metadonnees. Le gestionnaire
 * virtuel a besoin de trames pour ses tables de pages. Chacun a donc besoin de
 * l'autre, et rien ne peut demarrer.
 *
 * Cet allocateur rompt le cycle. Il ne recycle rien, ne tient aucune structure,
 * et se contente d'avancer un curseur dans une plage physique reservee. C'est
 * assez pour batir tout le reste, apres quoi il se retire et rend ce qu'il n'a
 * pas distribue.
 *
 * ## Cycle de vie
 *
 * @code
 * Boot -> InitialiseFrom(BootInfo)   la plus grande plage libre est saisie
 *      -> Allocate(...)              structures du PMA, tables de pages
 *      -> Retire()                   le reliquat repart au PMA
 * @endcode
 *
 * Apres Retire(), toute allocation echoue par MemoryError::InvalidState : c'est
 * volontaire, un appel tardif signalerait une dependance mal ordonnee.
 *
 * ## Ce qu'il ne fait pas
 *
 * Il ne mappe rien. Les adresses rendues sont *physiques* ; les ecrire suppose
 * qu'elles soient accessibles, ce que garantit pour l'instant l'identity mapping
 * mis en place par le code d'amorçage. Le jour ou le noyau passera en adressage
 * haut, la conversion deviendra explicite.
 */

#include <cstdint>

#include "hal/boot_info.hpp"
#include "memory/core/address.hpp"
#include "memory/core/memory_error.hpp"
#include "memory/core/page.hpp"
#include "memory/core/range.hpp"

namespace kernel::memory {

    /**
     * @brief Plus grande plage physique utilisable ne recouvrant aucune region
     *        reservee de la carte memoire.
     *
     * Seules les regions declarees utilisables sont candidates, et toute region
     * d'un autre type — image du noyau, firmware, ACPI, memoire defectueuse —
     * est decoupee hors des candidates. Le resultat est aligne sur une page vers
     * l'interieur : on ne distribue que des pages entieres.
     *
     * @returns La plage retenue, vide si la carte n'en offre aucune.
     */
    [[nodiscard]] PhysicalRange LargestFreeRange(const HAL::BootInfo& info);

    class BootstrapAllocator {
    public:
        constexpr BootstrapAllocator() = default;

        BootstrapAllocator(const BootstrapAllocator&)            = delete;
        BootstrapAllocator& operator=(const BootstrapAllocator&) = delete;

        /**
         * @brief Prend possession d'une plage physique explicite.
         *
         * @pre La plage doit etre alignee sur une page et non vide.
         * @post Allocate et AllocatePages deviennent utilisables.
         */
        MemoryStatus Initialise(PhysicalRange arena);

        /**
         * @brief Choisit automatiquement la plage a partir de la carte memoire.
         */
        MemoryStatus InitialiseFrom(const HAL::BootInfo& info);

        /**
         * @brief Reserve `bytes` octets alignes sur `alignment`.
         *
         * @param alignment Puissance de deux. Par defaut une page, taille des
         *                  tables de traduction et des structures du PMA.
         * @returns L'adresse physique du bloc, remis a zero.
         */
        [[nodiscard]] MemoryResult<PhysicalAddress> Allocate(
            std::uint64_t bytes, std::uint64_t alignment = Page::SIZE);

        /**
         * @brief Reserve `count` trames consecutives, remises a zero.
         */
        [[nodiscard]] MemoryResult<PhysicalPage> AllocatePages(std::uint64_t count);

        /// Plage confiee a l'allocateur.
        [[nodiscard]] PhysicalRange Arena() const { return m_arena; }

        /// Partie encore disponible.
        [[nodiscard]] PhysicalRange Remaining() const;

        [[nodiscard]] std::uint64_t Used() const;
        [[nodiscard]] std::uint64_t Available() const;

        [[nodiscard]] bool IsActive() const { return m_active; }

        /**
         * @brief Ferme l'allocateur et rend ce qui n'a pas ete distribue.
         *
         * @returns Le reliquat, a confier au gestionnaire de memoire physique.
         * @post Toute allocation ulterieure echoue par InvalidState.
         */
        PhysicalRange Retire();

    private:
        PhysicalRange   m_arena{};
        PhysicalAddress m_cursor{};
        bool            m_active = false;
    };

    /**
     * @brief Instance unique du noyau.
     *
     * Sans constructeur a executer : l'objet est entierement nul en .bss, ce qui
     * evite toute dependance à une initialisation statique — que les scripts
     * d'edition de liens du projet n'exécutent de toute facon pas.
     */
    [[nodiscard]] BootstrapAllocator& Bootstrap();

} /* namespace kernel::memory */
