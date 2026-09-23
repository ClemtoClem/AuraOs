#pragma once

/**
 * @brief Ponts hôtes PCI déclarés par le firmware.
 *
 * ## Ce que ce fichier ne fait pas
 *
 * Il n'énumère rien. Il ne porte que ce que **seul le firmware** sait dire : où
 * se trouve la fenêtre de configuration, quels numéros de bus elle couvre, et à
 * quel segment elle appartient. Le parcours du bus vit dans `dev/pci/`.
 *
 * La séparation n'est pas gratuite : ces informations se lisent très tôt — dans
 * les tables ACPI sur x86_64, dans le Device Tree ailleurs — à un moment où ni
 * l'espace d'adressage du noyau ni le tas n'existent. Elles sont donc relevées
 * pendant `EarlyInit` et rangées dans un tableau statique, exactement comme les
 * IO-APIC et le HPET.
 *
 * ## Deux façons d'atteindre l'espace de configuration
 *
 * | Mécanisme | Où | Portée |
 * | --- | --- | --- |
 * | Ports 0xCF8 / 0xCFC | x86_64 seulement | 256 premiers octets |
 * | ECAM projeté en mémoire | partout | 4096 octets |
 *
 * Les 256 premiers octets suffisent à tout le PCI historique. Les suivants
 * portent les capacités étendues du PCIe — dont ATS et PASID, que l'IOMMU
 * voudra lire. Une machine qui ne déclare pas d'ECAM reste utilisable, avec
 * moins de choses visibles.
 */
#include <cstddef>
#include <cstdint>

namespace HAL::Pci {

    /// Ponts hôtes retenus. Une machine de bureau n'en a qu'un ; un serveur à
/// plusieurs sockets en aligne un par segment.
    inline constexpr std::size_t MAX_HOST_BRIDGES = 8;
    /**
     * @brief Une fenêtre de configuration, telle que le firmware la décrit.
     *
     * L'adresse de `bus_start` se trouve au début de la fenêtre : le décalage
     * d'un bus se compte **depuis `bus_start`**, et non depuis zéro. Une
     * machine dont le premier segment commence au bus 0 masque cette subtilité ;
     * un second segment la rendrait visible sous forme de silence.
     */
    struct HostBridge {
        std::uint64_t ecam_base = 0;
    ///< Adresse physique, ou 0 si absente
        std::uint64_t ecam_size = 0;
    ///< Longueur de la fenêtre, en octets
        std::uint16_t segment   = 0;
    ///< Domaine PCI
        std::uint8_t  bus_start = 0;
        std::uint8_t  bus_end   = 255;

        [[nodiscard]] bool HasEcam() const { return ecam_base != 0 && ecam_size != 0; }
    };

    /// Nombre de ponts hôtes déclarés par le firmware.
    [[nodiscard]] std::size_t HostBridgeCount(void);
    /// Description du n-ième pont. Indice hors bornes : description nulle.
    [[nodiscard]] HostBridge HostBridgeAt(std::size_t index);
    /**
     * @brief L'espace de configuration est-il atteignable par ports d'E/S ?
     *
     * Vrai sur x86_64 seulement. C'est le mécanisme historique, et le seul qui
     * fonctionne sans qu'aucune table ne l'ait déclaré — ce qui en fait le
     * recours quand le firmware ne dit rien.
     */
    [[nodiscard]] bool HasPortAccess(void);
    namespace detail {

        /**
         * @brief Déclarer un pont hôte. Réservé au code qui lit le firmware.
         * @returns `false` si MAX_HOST_BRIDGES est atteint, si la fenêtre est
         *          vide, ou si le segment est déjà connu.
         */
        bool AddHostBridge(std::uint64_t ecam_base, std::uint64_t ecam_size,
                           std::uint16_t segment, std::uint8_t bus_start,
                           std::uint8_t bus_end);

    } /* namespace detail */

} /* namespace HAL::Pci */
