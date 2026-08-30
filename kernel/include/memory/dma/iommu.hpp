#pragma once

/**
 * @brief Abstraction de l'unite de traduction des acces peripheriques.
 *
 * ## Deux mondes
 *
 * Sans IOMMU, un peripherique emet directement des adresses physiques : lui
 * confier un tampon suppose que celui-ci soit physiquement contigu, et lui
 * donner une mauvaise adresse revient a lui laisser ecrire n'importe ou en
 * memoire.
 *
 * Avec IOMMU, le peripherique voit un espace d'adressage qui lui est propre. Le
 * tampon peut etre disperse en memoire tout en lui paraissant contigu, et ce
 * qu'il n'a pas le droit de toucher lui est simplement invisible.
 *
 * ## Pourquoi l'abstraire sans l'exiger
 *
 * Aucune des trois machines ciblees n'en expose une par defaut. Mais un
 * gestionnaire DMA ecrit en supposant l'absence d'IOMMU melange irremediablement
 * adresse physique et adresse de peripherique, et l'ajouter apres coup demande
 * de reprendre chaque pilote. Le type DeviceAddress et ce contrat coutent peu
 * aujourd'hui et evitent cette reprise.
 */

#include <concepts>
#include <cstddef>

#include "memory/core/address.hpp"
#include "memory/core/memory_error.hpp"

namespace kernel::memory {

    /**
     * @brief Ce que doit fournir une unite de traduction des acces peripheriques.
     */
    template <typename T>
    concept IommuBackend = requires(PhysicalAddress physical, DeviceAddress device,
                                    std::size_t size) {
        /// `true` si une traduction est reellement en place.
        { T::IsPresent() } -> std::same_as<bool>;

        /// Rend la plage physique visible du peripherique.
        { T::Map(physical, size) } -> std::same_as<MemoryResult<DeviceAddress>>;

        /// Retire la visibilite.
        { T::Unmap(device, size) } -> std::same_as<MemoryStatus>;
    };

    /**
     * @brief Absence d'IOMMU : le peripherique voit la memoire physique.
     *
     * La traduction est l'identite. Les types restent distincts, ce qui garde le
     * code des pilotes correct le jour ou une vraie IOMMU s'interpose.
     */
    struct NoIommu {
        static constexpr bool IsPresent() { return false; }

        static MemoryResult<DeviceAddress> Map(PhysicalAddress physical, std::size_t size) {
            (void)size;
            return lib::Ok(DeviceAddress{physical.Value()});
        }

        static MemoryStatus Unmap(DeviceAddress, std::size_t) { return {}; }

        /// Conversion inverse, valide uniquement en l'absence d'IOMMU.
        static PhysicalAddress ToPhysical(DeviceAddress device) {
            return PhysicalAddress{device.Value()};
        }
    };

    static_assert(IommuBackend<NoIommu>,
                  "NoIommu doit satisfaire le contrat IommuBackend");

    /// Unite active. Une plateforme qui en expose une substituera son backend ici.
    using SystemIommu = NoIommu;

} /* namespace kernel::memory */
