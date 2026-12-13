#pragma once

/**
 * @brief Description normalisee de l'etat de la machine au demarrage.
 *
 * Chaque architecture remplit cette structure a partir de la source qui lui est
 * propre (Multiboot2 sur x86_64, Device Tree sur AArch64) afin que le cœur du
 * noyau n'ait jamais a connaitre le protocole de boot utilise.
 */

#include "types.hpp"

namespace HAL {

    /// Nature d'une plage de la carte memoire.
    enum class MemoryType : std::uint8_t {
        Usable,           ///< Librement utilisable par le noyau.
        Reserved,         ///< Reservee par le firmware / MMIO.
        AcpiReclaimable,  ///< Tables ACPI, recuperable apres parsing.
        AcpiNvs,          ///< Zone ACPI non volatile, a ne jamais toucher.
        Defective,        ///< Memoire declaree defectueuse.
        KernelImage,      ///< Occupee par l'image du noyau elle-meme.
    };

    /// Une plage contigue de la carte memoire physique.
    struct MemoryRegion {
        PhysAddr   base;
        std::uint64_t length;
        MemoryType type;

        constexpr PhysAddr End() const { return base + length; }
    };

    /// Description d'un framebuffer lineaire, quand le firmware en fournit un.
    struct Framebuffer {
        PhysAddr      address;
        std::uint32_t width;
        std::uint32_t height;
        std::uint32_t pitch;   ///< Nombre d'octets entre deux lignes.
        std::uint8_t  bpp;     ///< Bits par pixel.
        bool          valid;
    };

    /// Nombre maximal de plages memoire retenues (les suivantes sont ignorees).
    constexpr std::size_t MAX_MEMORY_REGIONS = 32;

    /**
     * @brief Un processeur declare par le firmware.
     *
     * `hardware_id` est l'identifiant que le materiel lui donne : APIC ID sur
     * x86_64, champs d'affinite de MPIDR_EL1 sur AArch64, numero de hart sur
     * RISC-V. Ces valeurs ne sont ni continues ni ordonnees ; elles ne servent
     * qu'a s'adresser au cœur, jamais a indexer un tableau. C'est le role de
     * CpuId, construit par aura::kernel::CpuTopology par-dessus cette liste.
     */
    struct ProcessorInfo {
        std::uint64_t hardware_id;
        /// `false` pour un emplacement declare mais inutilisable (`status =
        /// "disabled"`, bit Enabled de l'ACPI a zero) : il est conserve pour que
        /// la numerotation logique reste stable, mais ne sera jamais demarre.
        bool          usable;
    };

    /// Nombre maximal de processeurs retenus (les suivants sont ignores).
    constexpr std::size_t MAX_PROCESSORS = 64;

    /**
     * @brief Une plage de memoire rattachee à un nœud de proximite.
     *
     * Sur une machine multi-socket, la RAM n'est pas equidistante de tous les
     * processeurs : chaque banque est physiquement proche d'un groupe de cœurs
     * et loin des autres. Le firmware decrit ce decoupage — table SRAT sur
     * x86_64, propriete `numa-node-id` du Device Tree ailleurs.
     *
     * `node` est l'identifiant que le firmware emploie. Comme pour les
     * processeurs, il n'est ni continu ni ordonne : c'est aura::kernel::NumaTopology
     * qui le traduit en identifiant logique dense.
     */
    struct MemoryAffinity {
        PhysAddr      base;
        std::uint64_t length;
        std::uint32_t node;
        /// `false` pour une plage declaree mais desactivee par le firmware.
        bool          usable;
    };

    /// Nombre maximal de plages d'affinite retenues.
    constexpr std::size_t MAX_MEMORY_AFFINITIES = 16;

    /// Nombre maximal de noeuds de proximite pris en charge.
    constexpr std::size_t MAX_NUMA_NODES = 8;

    struct BootInfo {
        /// Ligne de commande passee par le bootloader (jamais nullptr).
        const char* command_line;
        /// Nom du bootloader (jamais nullptr).
        const char* bootloader_name;

        MemoryRegion regions[MAX_MEMORY_REGIONS];
        std::size_t  region_count;

        /// Somme des longueurs des plages `Usable`.
        std::uint64_t usable_memory;
        /// Adresse physique la plus haute rapportee par la carte memoire.
        PhysAddr      highest_address;

        /// Bornes de l'image du noyau, fournies par le script d'edition de liens.
        PhysAddr kernel_start;
        PhysAddr kernel_end;

        Framebuffer framebuffer;

        /**
         * @brief Processeurs declares par le firmware, dans l'ordre ou il les
         *        enumere. Le cœur d'amorçage n'est pas necessairement le
         *        premier : c'est CpuTopology qui l'identifie, en comparant les
         *        identifiants materiels a celui du cœur courant.
         */
        ProcessorInfo processors[MAX_PROCESSORS];
        std::size_t   processor_count;

        /**
         * @brief Nœud de proximite de chaque processeur, indexe comme
         *        `processors`. Vaut 0 quand le firmware ne dit rien — une
         *        machine sans NUMA est une machine à un seul noeud.
         */
        std::uint32_t processor_node[MAX_PROCESSORS];

        /// Decoupage de la memoire physique par noeud, tel que declare.
        MemoryAffinity memory_affinities[MAX_MEMORY_AFFINITIES];
        std::size_t    memory_affinity_count;

        /**
         * @brief Matrice des distances entre noeuds, en unites ACPI : 10 pour
         *        un acces local, davantage a mesure qu'on s'eloigne.
         *
         * Elle n'est renseignee que si le firmware la fournit (SLIT sur x86_64,
         * `numa-distance-map-v1` sur Device Tree). Sinon toutes les cases valent
         * zero, et la topologie se rabat sur « local = 10, distant = 20 ».
         */
        std::uint8_t numa_distances[MAX_NUMA_NODES][MAX_NUMA_NODES];
        std::size_t  numa_distance_nodes;

        /// Pointeur brut vers la structure d'origine (MBI2 ou blob DTB), ou 0.
        PhysAddr platform_blob;
        /// `true` si le protocole de boot attendu a bien ete reconnu.
        bool     boot_protocol_valid;
    };

    /// @returns Les informations de demarrage, valides des le retour de HAL::EarlyInit.
    const BootInfo& GetBootInfo();

    /// @returns Le nom lisible d'un type de plage memoire.
    const char* MemoryTypeName(MemoryType type);

    namespace detail {

        /**
         * @brief Acces en ecriture a BootInfo, reserve au code d'architecture qui
         *        traduit le protocole de boot pendant HAL::EarlyInit.
         */
        BootInfo& MutableBootInfo();

        /**
         * @brief Ajouter une plage à la carte memoire en tenant les compteurs a jour.
         * @returns `false` si MAX_MEMORY_REGIONS est atteint ou la plage vide.
         */
        bool AddMemoryRegion(PhysAddr base, std::uint64_t length, MemoryType type);

        /**
         * @brief Ajouter un processeur à la liste, en ignorant les doublons.
         * @returns `false` si MAX_PROCESSORS est atteint ou l'identifiant deja connu.
         */
        bool AddProcessor(std::uint64_t hardware_id, bool usable);

        /**
         * @brief Rattacher une plage physique à un nœud de proximite.
         * @returns `false` si MAX_MEMORY_AFFINITIES est atteint ou la plage vide.
         */
        bool AddMemoryAffinity(PhysAddr base, std::uint64_t length, std::uint32_t node,
                               bool usable);

        /**
         * @brief Rattacher un processeur deja declare à un nœud de proximite.
         * @returns `false` si l'identifiant materiel est inconnu.
         */
        bool SetProcessorNode(std::uint64_t hardware_id, std::uint32_t node);

        /**
         * @brief Renseigner la matrice des distances entre noeuds.
         * @param count Nombre de noeuds decrits ; les valeurs sont lues ligne
         *              par ligne dans `values`, de taille count * count.
         */
        bool SetNumaDistances(const std::uint8_t* values, std::size_t count);

        /**
         * @brief Remettre BootInfo a son etat neutre et y inscrire les bornes du noyau.
         */
        void ResetBootInfo();

    } /* namespace detail */

} /* namespace HAL */
