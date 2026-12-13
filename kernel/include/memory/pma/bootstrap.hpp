#pragma once

/**
 * @brief Allocateur linéaire d'amorçage.
 *
 * ## Le problème de la poule et de l'œuf
 * Le gestionnaire de mémoire physique a besoin de mémoire pour ses propres
 * structures — bitmap, listes buddy, tableau de métadonnées. Le gestionnaire
 * virtuel a besoin de trames pour ses tables de pages. Chacun a donc besoin de
 * l'autre, et rien ne peut démarrer.
 *
 * Cet allocateur rompt le cycle. Il ne recycle rien, ne tient aucune structure,
 * et se contente d'avancer un curseur dans une plage physique réservée. C'est
 * assez pour bâtir tout le reste, après quoi il se retire et rend ce qu'il n'a
 * pas distribué.
 *
 * ## Cycle de vie
 * @code
 * Boot -> InitialiseFrom(BootInfo)   la plus grande plage libre est saisie
 *      -> Allocate(...)              structures du PMA, tables de pages
 *      -> Retire()                   le reliquat repart au PMA
 * @endcode
 *
 * Après Retire(), toute allocation échoue par MemoryError::InvalidState : c'est
 * volontaire, un appel tardif signalerait une dépendance mal ordonnée.
 *
 * ## Ce qu'il ne fait pas
 * Il ne mappe rien. Les adresses rendues sont physiques ; les écrire suppose
 * qu'elles soient accessibles, ce que garantit pour l'instant l'identity mapping
 * mis en place par le code d'amorçage. Le jour où le noyau passera en adressage
 * haut, la conversion deviendra explicite.
 */
#include <cstdint>

#include "hal/boot_info.hpp"
#include "memory/core/address.hpp"
#include "memory/core/memory_error.hpp"
#include "memory/core/page.hpp"
#include "memory/core/range.hpp"

namespace aura::kernel::memory {

    /**
     * @brief Plus grande plage physique utilisable ne recouvrant aucune région
     *        réservée de la carte mémoire.
     *
     * Seules les régions déclarées utilisables sont candidates, et toute région
     * d'un autre type — image du noyau, firmware, ACPI, mémoire défectueuse —
     * est découpée hors des candidates. Le résultat est aligné sur une page vers
     * l'intérieur : on ne distribue que des pages entières.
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
         * @pre La plage doit être alignée sur une page et non vide.
         * @post Allocate et AllocatePages deviennent utilisables.
         */
        MemoryStatus Initialise(PhysicalRange arena);

        /**
         * @brief Choisit automatiquement la plage à partir de la carte mémoire.
         */
        MemoryStatus InitialiseFrom(const HAL::BootInfo& info);

        /**
         * @brief Réserve `bytes` octets alignés sur `alignment`.
         *
         * @param alignment Puissance de deux. Par défaut une page, taille des
         *                  tables de traduction et des structures du PMA.
         * @returns L'adresse physique du bloc, remis à zéro.
         */
        [[nodiscard]] MemoryResult<PhysicalAddress> Allocate(
            std::uint64_t bytes, std::uint64_t alignment = Page::SIZE);

        /**
         * @brief Réserve `count` trames consécutives, remises à zéro.
         */
        [[nodiscard]] MemoryResult<PhysicalPage> AllocatePages(std::uint64_t count);

        // Plage confiée à l'allocateur.
        [[nodiscard]] PhysicalRange Arena() const { return m_arena; }

        // Partie encore disponible.
        [[nodiscard]] PhysicalRange Remaining() const;
        [[nodiscard]] std::uint64_t Used() const;
        [[nodiscard]] std::uint64_t Available() const;

        [[nodiscard]] bool IsActive() const { return m_active; }

        /**
         * @brief Ferme l'allocateur et rend ce qui n'a pas été distribué.
         *
         * @returns Le reliquat, à confier au gestionnaire de mémoire physique.
         * @post Toute allocation ultérieure échoue par InvalidState.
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
     * Sans constructeur à exécuter : l'objet est entièrement nul en .bss, ce qui
     * évite toute dépendance à une initialisation statique — que les scripts
     * d'édition de liens du projet n'exécutent de toute façon pas.
     */
    [[nodiscard]] BootstrapAllocator& Bootstrap();

}
 // namespace aura::kernel::memory