#pragma once

/**
 * @brief Zones physiques et gestionnaire de memoire physique.
 *
 * ## Pourquoi decouper la RAM
 *
 * Toute la memoire physique n'est pas equivalente. Un controleur ISA n'adresse
 * que 24 bits, une carte PCI ancienne que 32 : leur allouer un tampon au-dela de
 * leur portee produit une panne silencieuse — le transfert part ailleurs. Les
 * zones reservent les adresses basses, rares, aux peripheriques qui n'ont pas le
 * choix, et servent tout le reste depuis le haut.
 *
 * ## Ce qui n'existe pas ici
 *
 * Pas de zone HighMemory. Elle n'a de sens qu'en 32 bits, ou le noyau ne peut
 * pas mapper toute la RAM d'un coup ; en 64 bits l'espace virtuel est assez
 * vaste pour tout couvrir.
 *
 * ## Repli
 *
 * Une demande en zone Normal peut etre servie depuis n'importe quelle zone plus
 * basse — c'est de la memoire ordinaire. L'inverse est faux : une demande DMA ne
 * se replie jamais vers le haut, faute de quoi la garantie disparaitrait.
 */

#include <cstdint>

#include "arch/current.hpp"
#include "hal/boot_info.hpp"
#include "memory/core/memory_error.hpp"
#include "memory/core/page.hpp"
#include "memory/core/range.hpp"
#include "memory/pma/bootstrap.hpp"
#include "memory/pma/buddy.hpp"
#include "memory/pma/numa.hpp"
#include "memory/pma/page_metadata.hpp"
#include "memory/sync/atomic.hpp"

namespace kernel::memory {

    /**
     * @brief Classe d'adressabilite d'une trame.
     *
     * L'ordre de l'enumeration est celui des adresses croissantes : il autorise
     * le repli d'une zone vers celles qui la precedent.
     */
    enum class PhysicalZone : std::uint8_t {
        /// Sous DMA_LIMIT. Rare et precieuse : reservee aux controleurs 24 bits.
        DMA = 0,
        /// Sous DMA32_LIMIT. Peripheriques PCI a adresse de bus 32 bits.
        DMA32,
        /// Tout le reste. Zone de service par defaut.
        Normal,

        Count
    };

    inline constexpr std::size_t ZONE_COUNT = static_cast<std::size_t>(PhysicalZone::Count);

    const char* Describe(PhysicalZone zone);

    /// Zone d'appartenance d'une adresse physique.
    [[nodiscard]] constexpr PhysicalZone ZoneOf(PhysicalAddress address) {
        if (address.Value() < arch::Memory::DMA_LIMIT) {
            return PhysicalZone::DMA;
        }
        if (address.Value() < arch::Memory::DMA32_LIMIT) {
            return PhysicalZone::DMA32;
        }
        return PhysicalZone::Normal;
    }

    /**
     * @brief Exigences d'une allocation physique.
     *
     * Regroupees en structure : la liste d'arguments reste lisible, et ajouter
     * une contrainte plus tard — un noeud NUMA — ne cassera aucun appel.
     */
    struct PhysicalAllocationConstraints {
        /// Zone souhaitee. Le repli vers les zones plus basses est automatique.
        PhysicalZone zone = PhysicalZone::Normal;

        /**
         * @brief Placement souhaite parmi les noeuds de proximite.
         *
         * La valeur par defaut — politique Default, noeud invalide — designe le
         * noeud du coeur courant, puis les autres par distance croissante. C'est
         * exactement le comportement d'avant l'existence du NUMA sur une machine
         * a un seul noeud : aucun appel existant ne change de sens.
         */
        NumaConstraints numa{};

        /// Alignement exige, en octets. Doit etre une puissance de deux.
        std::uint64_t alignment = Page::SIZE;

        /// Adresse la plus haute acceptable, borne comprise.
        PhysicalAddress max_address{PhysicalAddress::MAXIMUM};

        /// Exige des trames physiquement consecutives.
        bool contiguous = true;
    };

    /**
     * @brief Gestionnaire de memoire physique du noyau.
     *
     * Un allocateur binaire par zone, plus la table de metadonnees partagee.
     *
     * Invariants : une trame appartient a une seule zone ; toute trame rendue a
     * l'allocateur y avait ete prise ; la somme des trames libres par zone egale
     * le total rapporte.
     *
     * Propriete : le gestionnaire ne possede pas la memoire qu'il distribue — il
     * en tient le compte. C'est l'appelant qui doit rendre ce qu'il a pris.
     *
     * Garanties SMP : chaque zone a son verrou ; deux allocations dans des zones
     * differentes ne se genent pas.
     */
    class PhysicalMemoryManager {
    public:
        constexpr PhysicalMemoryManager() = default;

        PhysicalMemoryManager(const PhysicalMemoryManager&)            = delete;
        PhysicalMemoryManager& operator=(const PhysicalMemoryManager&) = delete;

        /**
         * @brief Construit le gestionnaire depuis la carte memoire.
         *
         * Dimensionne la table de metadonnees sur les seules regions utilisables,
         * puis verse dans les zones tout ce qui n'est ni reserve, ni occupe par
         * l'image du noyau, ni deja consomme par l'allocateur d'amorcage.
         *
         * @param info      Carte memoire normalisee.
         * @param bootstrap Allocateur d'amorcage, source du stockage interne.
         *                  Il est retire a l'issue de l'operation et son reliquat
         *                  verse dans les zones.
         */
        MemoryStatus Initialise(const HAL::BootInfo& info, BootstrapAllocator& bootstrap);

        // --- Allocation ---

        [[nodiscard]] MemoryResult<PhysicalPage> AllocatePage(
            PhysicalZone zone = PhysicalZone::Normal);

        [[nodiscard]] MemoryResult<PhysicalPage> AllocatePages(
            std::uint64_t count, const PhysicalAllocationConstraints& constraints = {});

        [[nodiscard]] MemoryResult<PhysicalPage> AllocateOrder(
            Order order, const PhysicalAllocationConstraints& constraints = {});

        // --- Liberation ---
        //
        // La zone est retrouvee par l'adresse : l'appelant n'a pas a la retenir.

        void FreePage(PhysicalPage page);
        void FreePages(PhysicalPage page, std::uint64_t count);
        void FreeOrder(PhysicalPage page, Order order);

        // --- Comptage de references ---
        //
        // Socle du Copy-on-Write : une trame partagee n'est rendue que lorsque
        // le dernier espace d'adressage l'abandonne.

        void Acquire(PhysicalPage page) { m_metadata.Acquire(page); }

        /// Decremente ; libere la trame quand plus personne ne la reference.
        void ReleaseReference(PhysicalPage page);

        [[nodiscard]] std::uint32_t References(PhysicalPage page) const {
            return m_metadata.References(page);
        }

        // --- Etat ---

        [[nodiscard]] std::uint64_t FreePageCount() const;
        [[nodiscard]] std::uint64_t TotalPageCount() const;
        [[nodiscard]] std::uint64_t FreePageCount(PhysicalZone zone) const;
        [[nodiscard]] std::uint64_t TotalPageCount(PhysicalZone zone) const;

        // --- Etat par noeud ---
        //
        // Sans ces compteurs, rien ne distinguerait une politique de placement
        // qui fonctionne d'une qui ne fait rien : les deux rendent des adresses
        // valides, seulement pas au meme endroit.

        [[nodiscard]] std::uint64_t FreePageCount(NodeId node) const;
        [[nodiscard]] std::uint64_t TotalPageCount(NodeId node) const;

        /// Allocations servies par le noeud demande, et par un autre.
        [[nodiscard]] std::uint64_t LocalAllocations() const { return m_local.Load(); }
        [[nodiscard]] std::uint64_t RemoteAllocations() const { return m_remote.Load(); }

        [[nodiscard]] bool IsReady() const { return m_ready; }
        [[nodiscard]] PageMetadataTable& Metadata() { return m_metadata; }

        /// Octets consommes par les structures du gestionnaire lui-meme.
        [[nodiscard]] std::uint64_t OverheadBytes() const {
            return m_metadata.FootprintBytes();
        }

    private:
        /// Plage d'adresses couverte par une zone.
        [[nodiscard]] static PhysicalRange ZoneRange(PhysicalZone zone);

        /// Verse une plage dans la ou les zones qui la recouvrent.
        MemoryStatus ReleaseToZones(PhysicalRange range);

        /// Verse le fragment d'un seul noeud dans ses zones.
        MemoryStatus ReleaseToNode(PhysicalRange range, NodeId node);

        /// Tente une allocation dans un noeud donne, avec repli entre zones.
        MemoryResult<PhysicalPage> AllocateInNode(
            NodeId node, Order order, const PhysicalAllocationConstraints& constraints);

        /// Ordre d'essai des noeuds, selon la politique demandee.
        std::size_t NodeOrder(const PhysicalAllocationConstraints& constraints,
                              NodeId (&order)[MAX_NODES]);

        [[nodiscard]] BuddyAllocator& AllocatorFor(NodeId node, PhysicalZone zone) {
            return m_zones[node.Index()][static_cast<std::size_t>(zone)];
        }

        [[nodiscard]] const BuddyAllocator& AllocatorFor(NodeId node,
                                                         PhysicalZone zone) const {
            return m_zones[node.Index()][static_cast<std::size_t>(zone)];
        }

        /// Noeud d'une adresse, ramene au premier quand rien ne la couvre.
        [[nodiscard]] static NodeId NodeOfAddress(PhysicalAddress address) {
            const auto node = Numa().NodeOf(address);
            return node.IsSome() ? node.Unwrap() : FIRST_NODE;
        }

        PageMetadataTable m_metadata;

        /// Un allocateur binaire par couple (noeud, zone). Sur une machine sans
        /// NUMA, seule la premiere ligne est peuplee, et le cout est nul.
        BuddyAllocator    m_zones[MAX_NODES][ZONE_COUNT];

        /// Compteur tournant de la politique Interleave.
        ///
        /// Il est global, donc partage entre tous les coeurs. C'est acceptable
        /// tant qu'un seul s'execute ; il devra devenir per-CPU avec le SMP,
        /// faute de quoi chaque allocation deviendrait un point de contention.
        Atomic<std::uint64_t> m_interleave{0};

        Atomic<std::uint64_t> m_local{0};
        Atomic<std::uint64_t> m_remote{0};

        bool              m_ready = false;
    };

    /// Instance unique du noyau, nulle en .bss faute de constructeur a executer.
    [[nodiscard]] PhysicalMemoryManager& PhysicalMemory();

} /* namespace kernel::memory */
