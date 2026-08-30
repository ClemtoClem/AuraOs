#pragma once

/**
 * @brief Contrat des backends de pagination.
 *
 * ## Pourquoi un Concept et non une classe de base virtuelle
 *
 * Le noyau ne fait tourner qu'une architecture a la fois : le choix est connu a
 * la compilation, et une table de fonctions virtuelles ne ferait qu'ajouter une
 * indirection sur le chemin le plus chaud du gestionnaire memoire. Le Concept
 * exprime la meme exigence, la verifie aussi strictement, et disparait ensuite.
 *
 * ## Ce que le contrat garantit au code generique
 *
 * Que rien de ce qui suit n'ait a remonter jusqu'a lui : CR3, TTBR0_EL1, satp,
 * invlpg, TLBI, sfence.vma, le format des entrees, la place du bit NX. Le
 * gestionnaire virtuel ne connait que des adresses typees et des attributs
 * generiques ; c'est le backend qui traduit.
 *
 * ## Ajouter une architecture
 *
 * Fournir un `arch/<nom>/paging.hpp` satisfaisant ce concept et une branche dans
 * `arch/current.hpp`. Ni le VMM, ni les VMA, ni le tas, ni le PMA ne changent.
 */

#include <concepts>
#include <cstdint>

#include "lib/option.hpp"
#include "memory/core/memory_attributes.hpp"
#include "memory/core/memory_error.hpp"
#include "memory/core/page.hpp"
#include "memory/pma/zone.hpp"
#include "hal/interrupt.hpp"
#include "memory/vmm/page_fault.hpp"
#include "memory/vmm/page_table.hpp"

namespace kernel::memory {

    template <typename T>
    concept HardwarePaging = requires(PageTableRoot root, VirtualAddress virtual_address,
                                      PhysicalAddress physical_address,
                                      std::uint64_t length, MemoryAttributes attributes,
                                      PhysicalMemoryManager& frames, PageSize size,
                                      const HAL::Interrupt::Frame& frame,
                                      HAL::Interrupt::Handler handler) {
        // --- Capacites, connues a la compilation ---

        /// Nombre de niveaux de traduction. Trois en Sv39, quatre ailleurs.
        { T::LEVELS } -> std::convertible_to<unsigned>;

        /// L'architecture sait-elle mapper une page de cette taille d'un seul bloc ?
        { T::Supports(size) } -> std::same_as<bool>;

        /**
         * Programme les registres de controle de la traduction — MAIR et TCR sur
         * AArch64, rien sur les deux autres — sans encore activer quoi que ce
         * soit. Doit preceder toute activation.
         */
        { T::PrepareTranslation() } -> std::same_as<MemoryStatus>;

        // --- Cycle de vie d'un espace de traduction ---

        { T::CreateRoot(frames) } -> std::same_as<MemoryResult<PageTableRoot>>;
        { T::DestroyRoot(root, frames) } -> std::same_as<void>;
        { T::CurrentRoot() } -> std::same_as<PageTableRoot>;
        { T::Activate(root) } -> std::same_as<void>;

        // --- Traduction ---

        { T::Map(root, virtual_address, physical_address, length, attributes, frames) }
            -> std::same_as<MemoryStatus>;
        { T::Unmap(root, virtual_address, length) } -> std::same_as<MemoryStatus>;
        { T::Protect(root, virtual_address, length, attributes) }
            -> std::same_as<MemoryStatus>;
        { T::Translate(root, virtual_address) }
            -> std::same_as<lib::Option<PhysicalAddress>>;
        { T::Query(root, virtual_address) }
            -> std::same_as<lib::Option<MemoryAttributes>>;

        // --- Tampon de traduction ---

        { T::InvalidatePage(virtual_address) } -> std::same_as<void>;
        { T::InvalidateAll() } -> std::same_as<void>;

        // --- Fautes de page ---

        /// Traduit l'etat materiel de la faute vers sa description generique.
        { T::DecodeFault(frame) } -> std::same_as<PageFault>;

        /// Enregistre le gestionnaire sur les vecteurs de faute de page.
        { T::InstallFaultHandler(handler) } -> std::same_as<bool>;

        // --- Ordonnancement memoire ---

        { T::Barrier() } -> std::same_as<void>;
    };

} /* namespace kernel::memory */
