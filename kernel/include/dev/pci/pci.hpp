#pragma once

/**
 * @file pci.hpp
 * @brief Énumération du bus PCI.
 *
 * ## Ce qu'énumérer veut dire
 * Le bus ne se déclare pas : il se **sonde**. On demande son identifiant
 * constructeur à chaque emplacement possible, et l'absence de réponse — le bus
 * rend alors `0xFFFF`, faute de quelqu'un pour tirer les lignes vers le bas —
 * signifie qu'il n'y a personne. Cela fait, pour un seul bus, 32 × 8 questions.
 *
 * ## Descendre les ponts, et ne pas y tourner en rond
 * Un pont déclare la tranche de bus qui se trouve derrière lui. Le parcours est
 * donc récursif, et deux garde-fous l'encadrent : un bus déjà visité n'est
 * jamais redescendu — un firmware malformé peut déclarer un cycle — et la
 * profondeur est bornée. Sans eux, une boucle dans les numéros de bus fait
 * tourner l'amorçage indéfiniment, sans le moindre message.
 *
 * ## Un objet du pilote, pas un global
 * L'énumérateur appartient à l'instance du pilote de pont hôte
 * (`dev/drivers/pci_host.hpp`), qui le crée à la liaison et le détruit au
 * détachement — fenêtres ECAM démappées comprises. Les fonctions trouvées
 * restent dans un tableau de taille fixe, **dans** l'objet : l'énumération
 * n'alloue rien au-delà de l'instance elle-même.
 */

#include <cstddef>
#include <cstdint>

#include "dev/pci/pci_config.hpp"
#include "dev/pci/pci_device.hpp"
#include "hal/pci.hpp"
#include "lib/option.hpp"
#include "memory/core/memory_error.hpp"

namespace aura::kernel::pci {

    // Fonctions retenues. Une machine émulée en expose une dizaine ; un serveur
    // bien rempli quelques centaines.
    inline constexpr std::size_t MAX_DEVICES = 64;

    // Segments PCI gérés simultanément.
    inline constexpr std::size_t MAX_SEGMENTS = HAL::Pci::MAX_HOST_BRIDGES;

    // Profondeur de ponts imbriqués. Au-delà, le firmware est malformé.
    inline constexpr std::uint8_t MAX_BRIDGE_DEPTH = 8;

    class PciBus {
    public:
        constexpr PciBus() = default;

        PciBus(const PciBus&)            = delete;
        PciBus& operator=(const PciBus&) = delete;

        /**
         * @brief Met les fenêtres en service et parcourt le bus.
         * @returns `NotPresent` si la machine n'expose aucun moyen d'atteindre
         * l'espace de configuration. Ce n'est pas une erreur : une
         * machine sans PCI est une machine valide.
         * @pre L'espace d'adressage du noyau doit être en service : projeter une
         * fenêtre ECAM l'exige.
         */
        memory::MemoryStatus Initialise();

        [[nodiscard]] bool IsReady() const { return m_ready; }

        // --- Ce qui a été trouvé ---
        [[nodiscard]] std::size_t DeviceCount() const { return m_count; }

        [[nodiscard]] const PciDevice& DeviceAt(std::size_t index) const {
            return m_devices[index];
        }

        [[nodiscard]] const PciDevice* begin() const { return m_devices; }
        [[nodiscard]] const PciDevice* end() const { return m_devices + m_count; }

        // Fonction à une adresse donnée, si elle a été trouvée.
        [[nodiscard]] lib::Option<const PciDevice*> Find(const PciAddress& address) const;

        // Première fonction d'une classe donnée.
        [[nodiscard]] lib::Option<const PciDevice*> FindByClass(
            std::uint8_t class_code, std::uint8_t subclass) const;

        // Nombre de fonctions **vues**, y compris celles que le tableau n'a pas
        // pu retenir. Un écart avec `DeviceCount` signale un tableau trop petit,
        // et il vaut mieux le savoir que de croire la machine plus petite.
        [[nodiscard]] std::size_t SeenCount() const { return m_seen; }
        [[nodiscard]] std::size_t SegmentCount() const { return m_segments; }

        [[nodiscard]] const ConfigSpace& SegmentAt(std::size_t index) const {
            return m_config[index];
        }

        // Fenêtre couvrant une adresse, s'il y en a une.
        [[nodiscard]] const ConfigSpace* ConfigFor(const PciAddress& address) const;

        // --- Manipulation d'une fonction ---
        /**
         * @brief Autorise la fonction à émettre des accès directs à la mémoire.
         * 
         * Aucun contrôleur ne transfère quoi que ce soit sans ce bit. Il est
         * volontairement **séparé** de l'énumération : poser le bit maître de bus
         * sur tout ce qu'on découvre reviendrait à autoriser le DMA à des
         * périphériques dont aucun pilote ne s'occupe, ce qui est exactement ce
         * que l'IOMMU cherche à empêcher.
         */
        memory::MemoryStatus EnableBusMaster(const PciDevice& device) const;

        // Coupe le décodage et la maîtrise du bus.
        memory::MemoryStatus Quiesce(const PciDevice& device) const;

        [[nodiscard]] lib::Option<std::uint16_t> ReadCommand(
            const PciDevice& device) const;

    private:
        // Sonde une fonction et la range si elle répond.
        const PciDevice* Probe(const ConfigSpace& config, const PciAddress& address);

        // Sonde les huit fonctions d'un emplacement.
        void ScanSlot(const ConfigSpace& config,
                      std::uint8_t bus,
                      std::uint8_t device,
                      std::uint8_t depth);

        // Sonde les trente-deux emplacements d'un bus.
        void ScanBus(const ConfigSpace& config, std::uint8_t bus, std::uint8_t depth);

        // Lit et dimensionne les six BAR d'une fonction terminale.
        void ReadBars(const ConfigSpace& config, PciDevice& device);

        // Dimensionne un BAR. @returns le nombre de registres consommés (1 ou 2).
        std::uint8_t SizeBar(const ConfigSpace& config,
                             const PciDevice& device,
                             std::uint8_t index,
                             PciBar& bar);

        [[nodiscard]] bool AlreadyVisited(std::uint16_t segment, std::uint8_t bus) const;
        void MarkVisited(std::uint16_t segment, std::uint8_t bus);

        ConfigSpace m_config[MAX_SEGMENTS]{};
        std::size_t m_segments = 0;

        PciDevice   m_devices[MAX_DEVICES]{};
        std::size_t m_count = 0;
        std::size_t m_seen  = 0;

        // Un bit par bus et par segment, pour ne jamais redescendre deux fois.
        std::uint8_t m_visited[MAX_SEGMENTS][256 / 8]{};
        bool         m_ready = false;
    };

    /**
     * @brief L'énumérateur du pont hôte lié.
     *
     * @returns `NONE` tant qu'aucun pilote ne s'est saisi du pont hôte — une
     *          machine sans PCI, ou un modèle de périphériques pas encore en
     *          service. Le pointeur cesse d'être valide au détachement.
     */
    [[nodiscard]] lib::Option<PciBus*> Pci();

}
 // namespace aura::kernel::pci