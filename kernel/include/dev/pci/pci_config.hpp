#pragma once

/**
 * @file pci_config.hpp
 * @brief Accès à l'espace de configuration d'une fonction PCI.
 *
 * ## Deux mécanismes, et pourquoi les deux
 * Le PCI d'origine passe par deux ports d'entrée-sortie : une adresse écrite
 * en 0xCF8, une donnée lue ou écrite en 0xCFC. Le mécanisme ne dépend d'aucune
 * table, fonctionne donc là où le firmware ne déclare rien — mais il n'atteint
 * que les 256 premiers octets, et n'existe que sur x86.
 *
 * Le PCI Express projette à la place l'espace de configuration en mémoire :
 * 4096 octets par fonction, une fenêtre d'un mébioctet par bus. C'est le seul
 * mécanisme sur ARM et RISC-V, et le seul qui atteigne les capacités étendues —
 * dont ATS et PASID, que l'IOMMU voudra lire.
 *
 * ## Un commutateur plutôt qu'une table d'opérations
 * L'IOMMU a reçu une table de pointeurs de fonctions parce que le choix entre
 * VT-d et AMD-Vi se fait à l'exécution et que le code appelant est générique.
 * Ici le choix se fait aussi à l'exécution, mais il n'y a que **deux** cas, ils
 * tiennent en quelques lignes chacun, et le chemin n'est parcouru qu'à
 * l'énumération. Un commutateur est plus court, plus lisible, et se prête à
 * l'inlining — la table n'apporterait rien qu'une indirection.
 *
 * ## Largeur et alignement
 * Un accès doit être aligné sur sa propre largeur. Lire un mot de 32 bits à un
 * décalage impair ne rend pas des octets décalés : le pont hôte ignore les bits
 * bas de l'adresse, et la valeur rendue est celle du registre aligné qui le
 * précède. L'erreur est donc silencieuse, et c'est pourquoi elle est refusée.
 */

#include <cstddef>
#include <cstdint>
#include <new>

#include "dev/pci/pci_address.hpp"
#include "lib/option.hpp"
#include "memory/core/memory_error.hpp"
#include "memory/mmio/mmio_mapping.hpp"

namespace kernel::pci {

    // Comment l'espace de configuration est atteint.
    enum class ConfigMechanism : std::uint8_t {
        None,
   ///< Aucun accès : la machine n'a pas de bus PCI.
        PortIo,
 ///< Ports 0xCF8 / 0xCFC. x86_64 uniquement, 256 octets.
        Ecam,
   ///< Fenêtre projetée en mémoire. 4096 octets.
    };

    [[nodiscard]] const char* Describe(ConfigMechanism mechanism);

    /**
     * @brief Fenêtre de configuration d'un segment PCI.
     *
     * Propriété : la fenêtre possède sa projection MMIO, jamais les trames —
     * celles-ci appartiennent au pont hôte.
     */
    class ConfigSpace {
    public:
        constexpr ConfigSpace() = default;

        ConfigSpace(const ConfigSpace&)            = delete;
        ConfigSpace& operator=(const ConfigSpace&) = delete;

        /**
         * @brief Met la fenêtre en service à partir d'un pont hôte déclaré.
         * 
         * Projette l'ECAM si le firmware en annonce un, et retombe sinon sur
         * les ports là où ils existent.
         */
        [[nodiscard]] memory::MemoryStatus Initialise(std::uint16_t segment,
                                                      std::uint8_t bus_start,
                                                      std::uint8_t bus_end,
                                                      memory::PhysicalAddress ecam_base,
                                                      std::uint64_t ecam_size);

        [[nodiscard]] bool IsReady() const { return m_mechanism != ConfigMechanism::None; }
        [[nodiscard]] ConfigMechanism Mechanism() const { return m_mechanism; }
        [[nodiscard]] std::uint16_t Segment() const { return m_segment; }
        [[nodiscard]] std::uint8_t BusStart() const { return m_bus_start; }
        [[nodiscard]] std::uint8_t BusEnd() const { return m_bus_end; }

        // Plus grand décalage lisible, selon le mécanisme retenu.
        [[nodiscard]] std::uint16_t ConfigSize() const {
            return (m_mechanism == ConfigMechanism::Ecam) ? EXTENDED_CONFIG_SIZE
                                                          : LEGACY_CONFIG_SIZE;
        }

        [[nodiscard]] bool Covers(const PciAddress& address) const {
            return IsReady() && address.Segment() == m_segment &&
                   address.Bus() >= m_bus_start && address.Bus() <= m_bus_end;
        }

        // --- Lecture ---
        // Une lecture hors fenêtre rend `NONE` plutôt que `0xFFFF`. Les deux se
        // confondraient : `0xFFFF` est aussi ce que répond un emplacement vide,
        // et l'appelant ne saurait pas s'il a posé une mauvaise question ou
        // reçu une réponse honnête.
        [[nodiscard]] lib::Option<std::uint8_t> Read8(const PciAddress& address,
                                                      std::uint16_t offset) const;
        [[nodiscard]] lib::Option<std::uint16_t> Read16(const PciAddress& address,
                                                        std::uint16_t offset) const;
        [[nodiscard]] lib::Option<std::uint32_t> Read32(const PciAddress& address,
                                                        std::uint16_t offset) const;

        // --- Écriture ---
        memory::MemoryStatus Write8(const PciAddress& address,
                                    std::uint16_t offset,
                                    std::uint8_t value) const;
        memory::MemoryStatus Write16(const PciAddress& address,
                                     std::uint16_t offset,
                                     std::uint16_t value) const;
        memory::MemoryStatus Write32(const PciAddress& address,
                                     std::uint16_t offset,
                                     std::uint32_t value) const;

    private:
        // Vérifie fenêtre, alignement et bornes. Commun aux six accesseurs.
        [[nodiscard]] bool Accepts(const PciAddress& address,
                                   std::uint16_t offset,
                                   std::uint16_t width) const;

        // Adresse virtuelle du registre dans la fenêtre projetée.
        [[nodiscard]] memory::VirtualAddress EcamAddress(const PciAddress& address,
                                                         std::uint16_t offset) const;

        /**
         * @brief Projection de la fenêtre, bâtie par placement new et **jamais détruite**.
         * 
         * Un `MmioRegion` porte un destructeur qui démappe. Un objet global qui
         * en contiendrait un ferait réclamer `__cxa_atexit` à l'édition de
         * liens, que le noyau ne fournit pas — et n'a aucune raison de fournir,
         * puisqu'il n'exécute aucun constructeur statique.
         * 
         * Le démappage n'aurait de toute façon pas de sens : la fenêtre de
         * configuration vit aussi longtemps que la machine. Le même procédé sert
         * déjà aux registres du Local APIC.
         */
        alignas(memory::MmioRegion) std::uint8_t m_storage[sizeof(memory::MmioRegion)]{};
        memory::MmioRegion* m_window = nullptr;

        ConfigMechanism m_mechanism = ConfigMechanism::None;
        std::uint16_t   m_segment   = 0;
        std::uint8_t
    m_bus_start = 0;
        std::uint8_t
    m_bus_end   = 0;
    };

}
 // namespace kernel::pci