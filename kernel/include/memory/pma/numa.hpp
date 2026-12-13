#pragma once

/**
 * @brief Topologie de proximité de la mémoire.
 *
 * ## Le problème
 * Sur une machine à plusieurs sockets, la RAM n'est pas équidistante de tous
 * les processeurs : chaque banque est proche d'un groupe de cœurs et loin des
 * autres. Un accès distant coûte plusieurs fois un accès local. Servir une page
 * prise n'importe où revient donc à tirer au sort la vitesse du programme.
 *
 * ## Ce que ce module apporte
 * Une table qui répond à trois questions, et rien de plus :
 *   - à quel nœud appartient cette adresse physique ?
 *   - à quel nœud appartient ce processeur ?
 *   - quels nœuds essayer, et dans quel ordre, quand le local est plein ?
 *
 * L'allocation elle-même reste l'affaire de PhysicalMemoryManager, qui
 * l'interroge.
 *
 * ## Le cas à un seul nœud n'est pas un cas particulier
 * Une machine sans NUMA déclare un nœud unique couvrant toute la RAM. Tout le
 * reste du noyau suit alors le même chemin de code que sur une machine à quatre
 * sockets, et la recherche du nœud d'une adresse se résout en une comparaison.
 * Un cas particulier aurait coûté un branchement de plus à chaque allocation,
 * et une seconde occasion de se tromper.
 *
 * ## Où est stocké le nœud d'une trame : nulle part
 * PageMetadata fait seize octets, vérifiés par un static_assert, et n'a pas de
 * champ libre. Élargir la structure coûterait de la RAM proportionnellement à
 * la RAM décrite — 0,4 % de plus pour un octet — alors que le nœud se
 * recalcul de puis l'adresse en parcourant une poignée de plages. C'est
 * exactement le compromis déjà retenu pour la zone, retrouvée de la même façon
 * lors d'une libération.
 */
#include <cstddef>
#include <cstdint>

#include "hal/boot_info.hpp"
#include "lib/option.hpp"
#include "memory/core/address.hpp"
#include "memory/core/range.hpp"

namespace aura::kernel::memory {

    // Nombre maximal de nœuds pris en charge par cette compilation.
    inline constexpr std::size_t MAX_NODES = HAL::MAX_NUMA_NODES;

    // Nombre maximal de plages rattachées à des nœuds.
    inline constexpr std::size_t MAX_NODE_RANGES = HAL::MAX_MEMORY_AFFINITIES;

    /**
     * @brief Identifiant logique dense d'un nœud de proximité.
     *
     * Même raisonnement que pour CpuId : les identifiants de domaine du firmware
     * ne sont ni continus ni ordonnés, et n'ont pas vocation à indexer un
     * tableau. Le type est distinct de CpuId pour que le compilateur refuse de
     * les confondre — un numéro de nœud passé là où un numéro de cœur est
     * attendu désignerait silencieusement autre chose.
     */
    class NodeId {
    public:
        using ValueType = std::uint32_t;

        static constexpr ValueType INVALID = 0xFFFF'FFFFu;

        constexpr NodeId() = default;
        constexpr explicit NodeId(ValueType value) : m_value(value) {}

        [[nodiscard]] constexpr ValueType   Value() const { return m_value; }
        [[nodiscard]] constexpr bool        IsValid() const { return m_value != INVALID; }
        [[nodiscard]] constexpr std::size_t Index() const {
            return static_cast<std::size_t>(m_value);
        }

        friend constexpr bool operator==(NodeId left, NodeId right) {
            return left.m_value == right.m_value;
        }
        friend constexpr bool operator!=(NodeId left, NodeId right) {
            return left.m_value != right.m_value;
        }

    private:
        ValueType m_value = INVALID;
    };

    // Le nœud servi par défaut, et le seul sur une machine sans NUMA.
    inline constexpr NodeId FIRST_NODE{0};

    // Distances conventionnelles de l'ACPI, reprises par le Device Tree.
    inline constexpr std::uint8_t LOCAL_DISTANCE  = 10;
    inline constexpr std::uint8_t REMOTE_DISTANCE = 20;

    /**
     * @brief Politique de placement d'une allocation.
     *
     * Les quatre formes du monde POSIX, ramenées à ce dont un allocateur a
     * besoin. Elles ne changent que l'ordre dans lequel les nœuds sont
     * essayés — jamais le fait qu'une allocation puisse réussir ailleurs, sauf
     * pour Bind qui l'interdit explicitement.
     */
    enum class MemoryPolicy : std::uint8_t {
        Default,    ///< Le nœud local d'abord, puis les autres par distance croissante.
        Bind,       ///< Le nœud demandé, et lui seul. L'échec est préféré à l'éloignement.
        Interleave, ///< Les nœuds à tour de rôle, pour répartir la bande passante.
        Preferred,  ///< Le nœud demandé d'abord, puis les autres. Le contraire de Bind.
    };

    // Contraintes de placement, jointes à une demande d'allocation.
    struct NumaConstraints {
        MemoryPolicy policy = MemoryPolicy::Default;
        NodeId node{}; ///< Nœud visé par Bind et Preferred ; ignoré par les deux autres.
    };

    /**
     * @brief Table des nœuds et de leurs plages.
     *
     * Invariants : les identifiants logiques sont denses (`0..Count()-1`) ; les
     * plages ne se recouvrent pas ; une machine sans description déclare un
     * nœud unique couvrant toute la mémoire utilisable.
     *
     * Propriété : la table est statique et n'est jamais libérée.
     *
     * Garanties SMP : construite sur le cœur d'amorçage avant tout démarrage de
     * cœur secondaire, puis lue seulement. Aucun verrou n'est nécessaire.
     */
    class NumaTopology {
    public:
        // Une plage physique rattachée à un nœud.
        struct NodeRange {
            PhysicalRange range{};
            NodeId
        node{};
        };

        /**
         * @brief Construit la table depuis les affinités déclarées par le firmware.
         * 
         * @param info Informations de démarrage, déjà remplies.
         * 
         * @post Count() >= 1. Sans aucune déclaration, un nœud unique couvre
         *       toute la mémoire utilisable — ce qui est la description exacte
         *       d'une machine sans NUMA.
         */
        void Initialise(const HAL::BootInfo& info);
        [[nodiscard]] std::size_t Count() const { return m_count; }
        [[nodiscard]] std::size_t RangeCount() const { return m_range_count; }

        // `true` si le firmware a réellement décrit plusieurs nœuds.
        [[nodiscard]] bool IsDistributed() const { return m_count > 1; }

        /**
         * @brief Nœud auquel appartient une adresse physique.
         * @returns NONE si l'adresse ne tombe dans aucune plage déclarée.
         */
        [[nodiscard]] lib::Option<NodeId> NodeOf(PhysicalAddress address) const;

        // Nœud de rattachement d'un processeur, par son identifiant logique.
        [[nodiscard]] NodeId NodeOfCpu(std::size_t logical_cpu) const;

        // Distance entre deux nœuds, en unités ACPI.
        [[nodiscard]] std::uint8_t Distance(NodeId from, NodeId to) const;

        /**
         * @brief Ordre de repli d'un nœud : lui-même, puis les autres par
         *        distance croissante.
         * 
         * @param from  Nœud de départ.
         * @param order Tableau recevant les identifiants, dans l'ordre d'essai.
         * @returns Nombre d'entrées écrites, égal à Count().
         * 
         * L'ordre est trié par distance et non par numéro : le nœud le plus
         * proche n'est pas le suivant dans la numérotation, et l'y supposer
         * ferait choisir la mauvaise banque une fois sur deux.
         */
        std::size_t FallbackOrder(NodeId from, NodeId (&order)[MAX_NODES]) const;

        // Plage décrite à l'index donné, pour les diagnostics et les tests.
        [[nodiscard]] const NodeRange& RangeAt(std::size_t index) const {
            return m_ranges[index];
        }

        // Identifiant matériel du nœud logique, tel que le firmware le nomme.
        [[nodiscard]] std::uint32_t FirmwareId(NodeId node) const {
            return m_firmware_id[node.Index()];
        }

        [[nodiscard]] bool IsInitialised() const { return m_count != 0; }

    private:
        // Traduit un identifiant de domaine du firmware en NodeId dense.
        NodeId Intern(std::uint32_t firmware_id);
        [[nodiscard]] lib::Option<NodeId> Lookup(std::uint32_t firmware_id) const;

        NodeRange     m_ranges[MAX_NODE_RANGES]{};
        std::size_t   m_range_count = 0;

        std::uint32_t m_firmware_id[MAX_NODES]{};
        std::size_t   m_count = 0;

        // Nœud de chaque processeur, indexé par identifiant logique.
        NodeId        m_cpu_node[HAL::MAX_PROCESSORS]{};
        std::uint8_t  m_distance[MAX_NODES][MAX_NODES]{};
        bool          m_has_distances = false;
    };

    // Instance unique de la topologie de proximité.
    [[nodiscard]] NumaTopology& Numa();

}
 // namespace aura::kernel::memory