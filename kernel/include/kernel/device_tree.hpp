#pragma once

/**
 * @brief Lecteur de Device Tree aplati (FDT / DTB).
 *
 * Ni ARM ni RISC-V ne possedent d'equivalent du BIOS pour enumerer le materiel :
 * le firmware transmet a la place un « Device Tree », un arbre de noeuds et de
 * proprietes serialise, entierement en gros-boutiste. Ce module est partage par
 * toutes les architectures qui demarrent de cette facon ; chacune fournit
 * simplement le visiteur qui en extrait ce dont elle a besoin.
 */

#include <cstddef>
#include <cstdint>

namespace kernel::DeviceTree {

    /// Nombre magique en tete de tout blob DTB valide.
    constexpr std::uint32_t MAGIC = 0xD00DFEED;

    /// Profondeur du noeud racine, de ses enfants directs, puis de leurs enfants.
    constexpr int ROOT_DEPTH       = 1;
    constexpr int CHILD_DEPTH      = 2;
    constexpr int GRANDCHILD_DEPTH = 3;

    /// Une propriete rencontree pendant le parcours.
    struct Property {
        const char*         name;
        const std::uint8_t* value;
        std::uint32_t       length;
    };

    /// Le noeud auquel appartient la propriete visitee.
    struct Node {
        /// Nom du noeud, partie « @adresse » comprise ("memory@40000000").
        const char* name;
        /// 1 pour la racine, 2 pour ses enfants directs, etc.
        int depth;
        /// Nom du noeud parent, ou "" a la racine. Deux noeuds homonymes places
        /// ailleurs dans l'arbre se distinguent ainsi ("cpu@0" sous "/cpus").
        const char* parent;
        /**
         * @brief Cellules declarees par le noeud *parent*, avec lesquelles se lit
         *        le `reg` du noeud visite.
         *
         * C'est bien le parent qui fixe le format : `/` declare les cellules qui
         * codent le `reg` de `/memory@...`, et `/cpus` celles qui codent le `reg`
         * de `/cpus/cpu@...` — sur AArch64 et RISC-V, `/cpus` annonce
         * `#address-cells = <1>` et `#size-cells = <0>` la ou la racine annonce 2
         * et 2. Lire un numero de hart avec les cellules de la racine renverrait
         * donc deux fois trop d'octets.
         */
        std::uint32_t address_cells;
        std::uint32_t size_cells;
    };

    /// Appele pour chaque propriete rencontree.
    using Visitor = void (*)(const Node& node, const Property& property, void* user);

    /**
     * @brief Parcourir le blob et appeler `visitor` sur chaque propriete.
     * @param address Adresse du blob, telle que transmise par le firmware.
     * @returns `false` si le blob est absent, de magic invalide ou corrompu.
     */
    bool Parse(std::uintptr_t address, Visitor visitor, void* user);

    // --- Lecture des entiers gros-boutistes du blob ---

    std::uint32_t ReadBe32(const void* source);
    std::uint64_t ReadBe64(const void* source);

    /// Lit un entier code sur `cells` mots de 32 bits (cas des proprietes `reg`).
    std::uint64_t ReadCells(const std::uint8_t* source, std::uint32_t cells);

    /**
     * @brief Compare le nom d'un noeud a un prefixe, en ignorant le « @adresse ».
     *        NodeNameMatches("memory@40000000", "memory") vaut `true`.
     */
    bool NodeNameMatches(const char* name, const char* prefix);

    /// Compare le nom d'une propriete a une chaine litterale.
    bool PropertyNameIs(const Property& property, const char* name);

    /// Compare la valeur d'une propriete texte a une chaine litterale.
    bool PropertyValueIs(const Property& property, const char* text);

    // ------------------------------------------------------------------------
    // Enumeration des processeurs
    // ------------------------------------------------------------------------

    /**
     * @brief Etat a conserver d'un appel a l'autre pendant la collecte des CPU.
     *
     * Un noeud `/cpus/cpu@N` est decrit par plusieurs proprietes, visitees
     * separement : `reg` porte l'identifiant materiel, `status` peut le declarer
     * inutilisable, et rien ne garantit leur ordre. Le processeur n'est donc
     * publie qu'au changement de noeud, une fois toutes ses proprietes vues.
     */
    struct CpuCollector {
        const char*   node        = nullptr;  ///< Noeud en cours d'accumulation.
        std::uint64_t hardware_id = 0;
        bool          has_id      = false;
        bool          disabled    = false;
        std::size_t   count       = 0;        ///< Processeurs publies jusqu'ici.
    };

    /// Signature du recepteur appele une fois par processeur reconnu.
    using CpuSink = void (*)(std::uint64_t hardware_id, bool usable);

    /**
     * @brief Visiteur partiel : reconnait les noeuds `/cpus/cpu@N` et alimente
     *        `collector`. A appeler depuis le visiteur de l'architecture.
     */
    void CollectCpu(const Node& node, const Property& property,
                    CpuCollector& collector, CpuSink sink);

    /**
     * @brief Publier le dernier processeur accumule. A appeler apres Parse :
     *        le dernier noeud `cpu@N` n'est suivi d'aucun autre qui le chasse.
     */
    void FlushCpu(CpuCollector& collector, CpuSink sink);

    // ------------------------------------------------------------------------
    // Topologie de proximite (NUMA)
    // ------------------------------------------------------------------------

    /**
     * @brief Etat de la collecte des affinites de proximite.
     *
     * Meme principe que CpuCollector, pour la meme raison : `reg` et
     * `numa-node-id` sont deux proprietes du meme noeud, visitees separement et
     * dans un ordre que rien ne garantit.
     */
    struct NumaCollector {
        const char*   node        = nullptr;
        bool          is_memory   = false;
        bool          is_cpu      = false;

        std::uint64_t base        = 0;
        std::uint64_t length      = 0;
        bool          has_reg     = false;

        std::uint64_t hardware_id = 0;
        bool          has_id      = false;

        std::uint32_t numa_node   = 0;
        bool          has_node    = false;
    };

    /// Recepteurs des trois formes d'information que porte la topologie.
    using MemoryNodeSink = void (*)(std::uint64_t base, std::uint64_t length,
                                    std::uint32_t node);
    using CpuNodeSink    = void (*)(std::uint64_t hardware_id, std::uint32_t node);
    using DistanceSink   = void (*)(std::uint32_t from, std::uint32_t to,
                                    std::uint32_t distance);

    /**
     * @brief Visiteur partiel : reconnait les affinites de proximite.
     *
     * Il traite les `numa-node-id` des noeuds `/memory@...` et `/cpus/cpu@...`,
     * ainsi que la `distance-matrix` d'un noeud `/distance-map`.
     */
    void CollectNuma(const Node& node, const Property& property, NumaCollector& collector,
                     MemoryNodeSink memory, CpuNodeSink cpu, DistanceSink distance);

    /// Publier la derniere affinite accumulee. A appeler apres Parse.
    void FlushNuma(NumaCollector& collector, MemoryNodeSink memory, CpuNodeSink cpu);

} /* namespace kernel::DeviceTree */
