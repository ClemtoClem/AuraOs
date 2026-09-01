#pragma once

/**
 * @brief Topologie de proximite de la memoire.
 *
 * ## Le probleme
 *
 * Sur une machine a plusieurs sockets, la RAM n'est pas equidistante de tous
 * les processeurs : chaque banque est proche d'un groupe de coeurs et loin des
 * autres. Un acces distant coute plusieurs fois un acces local. Servir une page
 * prise n'importe ou revient donc a tirer au sort la vitesse du programme.
 *
 * ## Ce que ce module apporte
 *
 * Une table qui repond a trois questions, et rien de plus :
 *
 *   - a quel noeud appartient cette adresse physique ?
 *   - a quel noeud appartient ce processeur ?
 *   - quels noeuds essayer, et dans quel ordre, quand le local est plein ?
 *
 * L'allocation elle-meme reste l'affaire de PhysicalMemoryManager, qui
 * l'interroge.
 *
 * ## Le cas a un seul noeud n'est pas un cas particulier
 *
 * Une machine sans NUMA declare un noeud unique couvrant toute la RAM. Tout le
 * reste du noyau suit alors le meme chemin de code que sur une machine a quatre
 * sockets, et la recherche du noeud d'une adresse se resout en une comparaison.
 * Un cas particulier aurait coute un branchement de plus a chaque allocation,
 * et une seconde occasion de se tromper.
 *
 * ## Ou est stocke le noeud d'une trame : nulle part
 *
 * PageMetadata fait seize octets, verifies par un static_assert, et n'a pas de
 * champ libre. Elargir la structure couterait de la RAM proportionnellement a
 * la RAM decrite — 0,4 % de plus pour un octet — alors que le noeud se
 * *recalcule* depuis l'adresse en parcourant une poignee de plages. C'est
 * exactement le compromis deja retenu pour la zone, retrouvee de la meme facon
 * lors d'une liberation.
 */

#include <cstddef>
#include <cstdint>

#include "hal/boot_info.hpp"
#include "lib/option.hpp"
#include "memory/core/address.hpp"
#include "memory/core/range.hpp"

namespace kernel::memory {

    /// Nombre maximal de noeuds pris en charge par cette compilation.
    inline constexpr std::size_t MAX_NODES = HAL::MAX_NUMA_NODES;

    /// Nombre maximal de plages rattachees a des noeuds.
    inline constexpr std::size_t MAX_NODE_RANGES = HAL::MAX_MEMORY_AFFINITIES;

    /**
     * @brief Identifiant logique dense d'un noeud de proximite.
     *
     * Meme raisonnement que pour CpuId : les identifiants de domaine du firmware
     * ne sont ni continus ni ordonnes, et n'ont pas vocation a indexer un
     * tableau. Le type est distinct de CpuId pour que le compilateur refuse de
     * les confondre — un numero de noeud passe la ou un numero de coeur est
     * attendu designerait silencieusement autre chose.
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

    /// Le noeud servi par defaut, et le seul sur une machine sans NUMA.
    inline constexpr NodeId FIRST_NODE{0};

    /// Distances conventionnelles de l'ACPI, reprises par le Device Tree.
    inline constexpr std::uint8_t LOCAL_DISTANCE  = 10;
    inline constexpr std::uint8_t REMOTE_DISTANCE = 20;

    /**
     * @brief Politique de placement d'une allocation.
     *
     * Les quatre formes du monde POSIX, ramenees a ce dont un allocateur a
     * besoin. Elles ne changent que l'*ordre* dans lequel les noeuds sont
     * essayes — jamais le fait qu'une allocation puisse reussir ailleurs, sauf
     * pour Bind qui l'interdit explicitement.
     */
    enum class MemoryPolicy : std::uint8_t {
        /// Le noeud local d'abord, puis les autres par distance croissante.
        Default,
        /// Le noeud demande, et lui seul. L'echec est prefere a l'eloignement.
        Bind,
        /// Les noeuds a tour de role, pour repartir la bande passante.
        Interleave,
        /// Le noeud demande d'abord, puis les autres. Le contraire de Bind.
        Preferred,
    };

    /// Contraintes de placement, jointes a une demande d'allocation.
    struct NumaConstraints {
        MemoryPolicy policy = MemoryPolicy::Default;
        /// Noeud vise par Bind et Preferred ; ignore par les deux autres.
        NodeId       node{};
    };

    /**
     * @brief Table des noeuds et de leurs plages.
     *
     * Invariants : les identifiants logiques sont denses (`0..Count()-1`) ; les
     * plages ne se recouvrent pas ; une machine sans description declare un
     * noeud unique couvrant toute la memoire utilisable.
     *
     * Propriete : la table est statique et n'est jamais liberee.
     *
     * Garanties SMP : construite sur le coeur d'amorcage avant tout demarrage de
     * coeur secondaire, puis lue seulement. Aucun verrou n'est necessaire.
     */
    class NumaTopology {
    public:
        /// Une plage physique rattachee a un noeud.
        struct NodeRange {
            PhysicalRange range{};
            NodeId        node{};
        };

        /**
         * @brief Construit la table depuis les affinites declarees par le firmware.
         *
         * @param info Informations de demarrage, deja remplies.
         *
         * @post Count() >= 1. Sans aucune declaration, un noeud unique couvre
         *       toute la memoire utilisable — ce qui est la description exacte
         *       d'une machine sans NUMA.
         */
        void Initialise(const HAL::BootInfo& info);

        [[nodiscard]] std::size_t Count() const { return m_count; }
        [[nodiscard]] std::size_t RangeCount() const { return m_range_count; }

        /// `true` si le firmware a reellement decrit plusieurs noeuds.
        [[nodiscard]] bool IsDistributed() const { return m_count > 1; }

        /**
         * @brief Noeud auquel appartient une adresse physique.
         * @returns NONE si l'adresse ne tombe dans aucune plage declaree.
         */
        [[nodiscard]] lib::Option<NodeId> NodeOf(PhysicalAddress address) const;

        /// Noeud de rattachement d'un processeur, par son identifiant logique.
        [[nodiscard]] NodeId NodeOfCpu(std::size_t logical_cpu) const;

        /// Distance entre deux noeuds, en unites ACPI.
        [[nodiscard]] std::uint8_t Distance(NodeId from, NodeId to) const;

        /**
         * @brief Ordre de repli d'un noeud : lui-meme, puis les autres par
         *        distance croissante.
         *
         * @param from  Noeud de depart.
         * @param order Tableau recevant les identifiants, dans l'ordre d'essai.
         * @returns Nombre d'entrees ecrites, egal a Count().
         *
         * L'ordre est **trie par distance et non par numero** : le noeud le plus
         * proche n'est pas le suivant dans la numerotation, et l'y supposer
         * ferait choisir la mauvaise banque une fois sur deux.
         */
        std::size_t FallbackOrder(NodeId from, NodeId (&order)[MAX_NODES]) const;

        /// Plage decrite a l'index donne, pour les diagnostics et les tests.
        [[nodiscard]] const NodeRange& RangeAt(std::size_t index) const {
            return m_ranges[index];
        }

        /// Identifiant materiel du noeud logique, tel que le firmware le nomme.
        [[nodiscard]] std::uint32_t FirmwareId(NodeId node) const {
            return m_firmware_id[node.Index()];
        }

        [[nodiscard]] bool IsInitialised() const { return m_count != 0; }

    private:
        /// Traduit un identifiant de domaine du firmware en NodeId dense.
        NodeId Intern(std::uint32_t firmware_id);
        [[nodiscard]] lib::Option<NodeId> Lookup(std::uint32_t firmware_id) const;

        NodeRange     m_ranges[MAX_NODE_RANGES]{};
        std::size_t   m_range_count = 0;

        std::uint32_t m_firmware_id[MAX_NODES]{};
        std::size_t   m_count = 0;

        /// Noeud de chaque processeur, indexe par identifiant logique.
        NodeId        m_cpu_node[HAL::MAX_PROCESSORS]{};

        std::uint8_t  m_distance[MAX_NODES][MAX_NODES]{};
        bool          m_has_distances = false;
    };

    /// Instance unique de la topologie de proximite.
    [[nodiscard]] NumaTopology& Numa();

} /* namespace kernel::memory */
