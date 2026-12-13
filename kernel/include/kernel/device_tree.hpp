#pragma once

/**
 * @brief Lecteur de Device Tree aplati (FDT / DTB).
 *
 * Ni ARM ni RISC-V ne possèdent d'équivalent du BIOS pour enumerer le matériel :
 * le firmware transmet à la place un « Device Tree », un arbre de nœuds et de
 * propriétes sérialise, entièrement en gros-boutiste. Ce module est partage par
 * toutes les architectures qui démarrent de cette façon ; chacune fournit
 * simplement le visiteur qui en extrait ce dont elle a besoin.
 */
#include <cstddef>
#include <cstdint>

namespace aura::kernel::DeviceTree {

    /// Nombre magique en tête de tout blob DTB valide.
    constexpr std::uint32_t MAGIC = 0xD00DFEED;
    /// Profondeur du nœud racine, de ses enfants directs, puis de leurs enfants.
    constexpr int ROOT_DEPTH       = 1;
    constexpr int CHILD_DEPTH      = 2;
    constexpr int GRANDCHILD_DEPTH = 3;

    /// Une propriéte rencontrée pendant le parcours.
    struct Property {
        const char*
         name;
        const std::uint8_t* value;
        std::uint32_t
       length;
    };

    /// Le nœud auquel appartient la propriéte visitee.
    struct Node {
/// Nom du nœud, partie « @adresse » comprise ("memory@40000000").
        const char* name;
/// 1 pour la racine, 2 pour ses enfants directs, etc.
        int depth;
/// Nom du nœud parent, ou "" à la racine. Deux nœuds homonymes places
/// ailleurs dans l'arbre se distinguent ainsi ("cpu@0" sous "/cpus").
        const char* parent;        /**
         * @brief Cellules déclarées par le nœud *parent*, avec lesquelles se lit
         *        le `reg` du nœud visite.
         * 
         * C'est bien le parent qui fixe le format : `/` déclare les cellules qui         * codent le `reg` de `/memory@...`, et `/cpus` celles qui codent le `reg`         * de `/cpus/cpu@...` — sur AArch64 et RISC-V, `/cpus` annonce         * `#address-cells = <1>` et `#size-cells = <0>` la ou la racine annonce 2         * et 2. Lire un numéro de hart avec les cellules de la racine renverrait         * donc deux fois trop d'octets.         */        std::uint32_t address_cells;        std::uint32_t size_cells;
    };

    /// Appèle pour chaque propriéte rencontrée.
    using Visitor = void (*)(const Node& node, const Property& property, void* user);
    /**
     * @brief Parcourir le blob et appeler `visitor` sur chaque propriéte.
     * @param address Adresse du blob, telle que transmise par le firmware.
     * @returns `false` si le blob est absent, de magic invalide ou corrompu.
     */
    bool Parse(std::uintptr_t address, Visitor visitor, void* user);

    /**
     * @brief Taille totale du blob, en-tête compris.
     * @returns 0 si aucun blob valide ne se trouve à cette adresse — c'est
     *          aussi ce qui distingue une machine décrite par Device Tree
     *          d'une autre.
     */
    std::uint32_t BlobSize(std::uintptr_t address);
    // --- Lecture des entiers gros-boutistes du blob ---
    std::uint32_t ReadBe32(const void* source);
    std::uint64_t ReadBe64(const void* source);

    /// Lit un entier code sur `cells` mots de 32 bits (cas des propriétes `reg`).
    std::uint64_t ReadCells(const std::uint8_t* source, std::uint32_t cells);
    /**
     * @brief Compare le nom d'un nœud à un préfixe, en ignorant le « @adresse ».
     *        NodeNameMatches("memory@40000000", "memory") vaut `true`.
     */
    bool NodeNameMatches(const char* name, const char* prefix);
    /// Compare le nom d'une propriéte à une chaîne litterale.
    bool PropertyNameIs(const Property& property, const char* name);
    /// Compare la valeur d'une propriéte texte à une chaîne litterale.
    bool PropertyValueIs(const Property& property, const char* text);
    // ------------------------------------------------------------------------
    // Énumération des processeurs
    // ------------------------------------------------------------------------
    /**
     * @brief État a conserver d'un appel a l'autre pendant la collecte des CPU.
     *
     * Un nœud `/cpus/cpu@N` est décrit par plusieurs propriétes, visitees
     * séparément : `reg` porte l'identifiant matériel, `status` peut le déclarer
     * inutilisable, et rien ne garantit leur ordre. Le processeur n'est donc
     * publie qu'au changement de nœud, une fois toutes ses propriétes vues.
     */
    struct CpuCollector {
        const char*   node        = nullptr;
  ///< Nœud en cours d'accumulation.
        std::uint64_t hardware_id = 0;
        bool
          has_id      = false;
        bool
          disabled    = false;
        std::size_t   count       = 0;
        ///< Processeurs publies jusqu'ici.
    };
    /// Signature du recepteur appele une fois par processeur reconnu.
    using CpuSink = void (*)(std::uint64_t hardware_id, bool usable);
    /**
     * @brief Visiteur partiel : reconnaît les nœuds `/cpus/cpu@N` et alimente
     *        `collector`. A appeler depuis le visiteur de l'architecture.
     */
    void CollectCpu(const Node& node, const Property& property,
                    CpuCollector& collector, CpuSink sink);

    /**
     * @brief Publier le dernier processeur accumule. A appeler apres Parse :
     *        le dernier nœud `cpu@N` n'est suivi d'aucun autre qui le chasse.
     */
    void FlushCpu(CpuCollector& collector, CpuSink sink);
    // ------------------------------------------------------------------------
    // Topologie de proximite (NUMA)
    // ------------------------------------------------------------------------
    /**
     * @brief État de la collecte des affinites de proximite.
     *
     * Meme principe que CpuCollector, pour la meme raison : `reg` et
     * `numa-node-id` sont deux propriétes du meme nœud, visitees séparément et
     * dans un ordre que rien ne garantit.
     */
    struct NumaCollector {
        const char*   node        = nullptr;
        bool
          is_memory   = false;
        bool
          is_cpu      = false;

        std::uint64_t base        = 0;
        std::uint64_t length      = 0;
        bool
          has_reg     = false;

        std::uint64_t hardware_id = 0;
        bool
          has_id      = false;

        std::uint32_t numa_node   = 0;
        bool
          has_node    = false;
    };

    /// Recepteurs des trois formes d'information que porte la topologie.
    using MemoryNodeSink = void (*)(std::uint64_t base, std::uint64_t length,
                                    std::uint32_t node);
    using CpuNodeSink    = void (*)(std::uint64_t hardware_id, std::uint32_t node);
    using DistanceSink   = void (*)(std::uint32_t from, std::uint32_t to,
                                    std::uint32_t distance);

    /**
     * @brief Visiteur partiel : reconnaît les affinites de proximite.
     *
     * Il traite les `numa-node-id` des nœuds `/memory@...` et `/cpus/cpu@...`,
     * ainsi que la `distance-matrix` d'un nœud `/distance-map`.
     */
    void CollectNuma(const Node& node, const Property& property, NumaCollector& collector,
                     MemoryNodeSink memory, CpuNodeSink cpu, DistanceSink distance);

    /// Publier la dernière affinite accumulee. A appeler apres Parse.
    void FlushNuma(NumaCollector& collector, MemoryNodeSink memory, CpuNodeSink cpu);
    // ------------------------------------------------------------------------
    // Ponts hôtes PCI
    // ------------------------------------------------------------------------
    /**
     * @brief État a conserver pendant la collecte d'un pont hôte PCI.
     *
     * Meme principe que les deux précédents : `reg`, `bus-range` et
     * `linux,pci-domain` sont trois propriétes du meme nœud, visitees
     * séparément et dans un ordre que rien ne garantit. Le pont n'est donc
     * publie qu'au changement de nœud.
     */
    struct EcamCollector {
        const char* node = nullptr;

        /// Le nœud se déclare-t-il compatible avec l'ECAM générique ? Sans
/// cette vérification, un pont a fenêtre non standard serait lu comme
/// s'il l'était, et chaque registre tombe a cote.
        bool is_ecam = false;
        std::uint64_t base    = 0;
        std::uint64_t size    = 0;
        bool
          has_reg = false;

        std::uint8_t bus_start = 0;
        std::uint8_t bus_end   = 255;

        std::uint16_t segment = 0;
    };

    /// Recepteur appele une fois par pont hôte reconnu.
    using EcamSink = void (*)(std::uint64_t base, std::uint64_t size,
                              std::uint16_t segment, std::uint8_t bus_start,
                              std::uint8_t bus_end);

    /**
     * @brief Visiteur partiel : reconnaît les ponts hôtes PCI a fenêtre ECAM.
     *
     * A appeler depuis le visiteur de l'architecture, comme CollectCpu.
     */
    void CollectEcam(const Node& node, const Property& property,
                     EcamCollector& collector, EcamSink sink);

    /// Publier le dernier pont accumule. A appeler apres Parse.
    void FlushEcam(EcamCollector& collector, EcamSink sink);
} /* namespace aura::kernel::DeviceTree */
