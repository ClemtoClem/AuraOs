#pragma once

/**
 * @brief Domaines d'isolation, périphériques et groupes.
 *
 * ## Les trois niveaux, et pourquoi il en faut trois
 * ```text
 * Périphérique  ->  Groupe  ->  Domaine  ->  Tables  ->  Mémoire physique
 * ```
 * Le **domaine** est un espace d'adressage de périphérique : un jeu de tables de
 * traduction, et rien d'autre n'y est visible. C'est l'unité d'isolation.
 *
 * Le **groupe** existe parce que le matériel ne permet pas toujours d'isoler
 * deux périphériques l'un de l'autre. Deux fonctions derrière un pont PCI qui
 * ne sait pas étiqueter les requêtes émettent des accès indiscernables ; les
 * séparer en deux domaines donnerait l'illusion d'une isolation qui n'existe
 * pas. Le groupe est donc la **plus petite granularité d'isolation réelle**, et
 * c'est lui, non le périphérique, qu'on rattache à un domaine.
 *
 * Le **périphérique** est ce que voit le pilote.
 *
 * ## Fermeture par défaut
 * Un domaine naît vide. Aucune adresse n'y est traduite tant qu'un pilote n'a
 * pas demandé un mappage, et une adresse non traduite est refusée par le
 * matériel. C'est l'inverse de la situation sans IOMMU, où tout est permis.
 *
 * ## Règles de verrouillage
 * Chaque domaine porte son propre `IrqSpinlock`, pris par toute opération qui
 * touche ses tables ou son allocateur d'adresses. Le grain est le domaine et
 * non l'unité : deux domaines se mappent en parallèle sans se gêner, ce qui est
 * le cas fréquent. Les structures partagées par toute une unité — table racine,
 * Device Table, file de commandes — sont protégées par le backend, sous son
 * propre verrou.
 *
 * Un verrou de domaine n'est **jamais** pris en tenant un verrou de backend :
 * l'ordre est toujours domaine puis backend, ce qui exclut l'interblocage.
 */

#include <cstddef>
#include <cstdint>

#include "lib/option.hpp"
#include "memory/core/memory_error.hpp"
#include "memory/dma/iommu_types.hpp"
#include "memory/sync/lock_guard.hpp"
#include "memory/sync/spinlock.hpp"

namespace aura::kernel::memory {

    struct IommuOps;

    // Identifiant de domaine, tel que le matériel l'inscrit dans ses tables.
    using DomainId = std::uint16_t;
    // Domaine de repli, créé à l'initialisation et sans aucun mappage.
    inline constexpr DomainId DEFAULT_DOMAIN = 0;
    // Nombre de domaines simultanés. Un par machine virtuelle, plus quelques
    // domaines de service : seize suffit tant qu'il n'y a pas d'hyperviseur.
    inline constexpr std::size_t MAX_DOMAINS = 16;
    // Périphériques rattachables à un même domaine.
    inline constexpr std::size_t MAX_DEVICES_PER_DOMAIN = 8;
    // Fragments libres suivis par l'allocateur d'adresses d'un domaine.
    inline constexpr std::size_t MAX_FREE_RANGES = 32;

    // ========================================================================
    // Périphérique et groupe
    // ========================================================================
    /**
     * @brief Un périphérique, du point de vue de l'IOMMU.
     *
     * Il ne porte volontairement aucun pilote ni aucun BAR : l'IOMMU n'a besoin
     * que de savoir comment le matériel le nomme, et sous quelle unité il tombe.
     */
    struct IommuDevice {
        DeviceStream stream{};

        // Indice de l'unité de remappage qui couvre ce périphérique. Une
        // machine à plusieurs unités ne les traite pas indifféremment : router
        // un périphérique vers la mauvaise revient à ne pas le router du tout.
        std::uint8_t unit = 0;
        // Groupe d'isolation. Voir @ref IommuGroup.
        std::uint16_t group = 0;

        [[nodiscard]] constexpr bool operator==(const IommuDevice& other) const {
            return stream == other.stream;
        }
    };

    /**
     * @brief Plus petite granularité d'isolation que le matériel garantit.
     *
     * Deux périphériques d'un même groupe **ne peuvent pas** être séparés : les
     * rattacher à deux domaines différents serait une isolation de façade. Le
     * gestionnaire refuse donc de le faire, plutôt que de laisser croire.
     */
    struct IommuGroup {
        std::uint16_t id = 0;

        // Domaine auquel tout le groupe est rattaché, s'il l'est.
        DomainId domain   = DEFAULT_DOMAIN;
        bool
     attached = false;
    };

    // ========================================================================
    // Allocateur d'adresses de périphérique
    // ========================================================================
    /**
     * @brief Distribue les adresses que le périphérique verra.
     *
     * ## Pourquoi un allocateur, et non l'adresse physique
     * C'est tout l'intérêt d'une IOMMU : le pilote demande une plage
     * *contiguë*, l'allocateur la lui donne dans l'espace du périphérique, et
     * les tables la font correspondre à des trames qui, elles, peuvent être
     * dispersées n'importe où.
     *
     * ## Premier ajustement, sur une liste bornée
     * Une liste de fragments libres, gardée triée, avec fusion des voisins à la
     * libération. Le nombre de fragments est borné : au-delà, l'allocation
     * échoue franchement par `NoSpace` plutôt que de dégrader silencieusement.
     * Ce n'est pas une limite gênante — l'espace d'un périphérique se compte en
     * téraoctets, et les tampons DMA d'un noyau se comptent en dizaines.
     *
     * La première page n'est jamais distribuée : une adresse de périphérique
     * nulle doit rester reconnaissable comme invalide, exactement comme un
     * pointeur nul.
     */
    class DeviceAddressAllocator {
    public:
        constexpr DeviceAddressAllocator() = default;

        // Met l'allocateur en service sur une fenêtre d'adresses.
        void Initialise(DeviceRange window);
        // Retire tous les fragments. L'allocateur redevient inutilisable.
        void Reset();
        [[nodiscard]] bool IsReady() const { return m_count != 0 || m_ready; }

        /**
         * @brief Réserve `bytes` octets contigus, alignés sur `alignment`.
         * 
         * @returns `NoSpace` si aucun fragment ne convient, `InvalidRange` si la
         *          demande est vide.
         */
        [[nodiscard]] MemoryResult<DeviceAddress> Allocate(std::uint64_t bytes,
                                                           std::uint64_t alignment);

        // Rend une plage précédemment réservée, en fusionnant avec ses voisines.
        void Free(DeviceAddress address, std::uint64_t bytes);
        [[nodiscard]] std::uint64_t FreeBytes() const;
        [[nodiscard]] std::size_t FragmentCount() const { return m_count; }

    private:
        // Insère `range` à sa place et fusionne avec ses voisines immédiates.
        void Insert(DeviceRange range);
        DeviceRange m_free[MAX_FREE_RANGES]{};
        std::size_t m_count = 0;
        bool
        m_ready = false;
    };

    // ========================================================================
    // Domaine
    // ========================================================================
    /**
     * @brief Un espace d'adressage de périphérique.
     *
     * Propriété : le domaine possède ses tables de traduction, allouées par le
     * backend au moment de sa création et rendues à sa destruction. Il ne
     * possède **pas** les trames qu'il rend visibles — celles-ci appartiennent à
     * qui les a allouées, et un démappage ne les libère jamais.
     */
    class IommuDomain {
    public:
        constexpr IommuDomain() = default;

        IommuDomain(const IommuDomain&)            = delete;
        IommuDomain& operator=(const IommuDomain&) = delete;

        // --- Identité et état ---
        [[nodiscard]] DomainId Id() const { return m_id; }
        [[nodiscard]] bool IsLive() const { return m_live; }

        // Racine des tables de traduction, telle que le matériel la lit.
        [[nodiscard]] PhysicalAddress TableRoot() const { return m_root; }
        // Valeur libre à l'usage du backend : format de table, largeur
        // d'adresse retenue, numéro d'unité. Le générique n'y touche pas.
        [[nodiscard]] std::uint64_t Cookie() const { return m_cookie; }
        void SetCookie(std::uint64_t cookie) { m_cookie = cookie; }
        void SetTableRoot(PhysicalAddress root) { m_root = root; }

        // --- Traduction ---
        /**
         * @brief Établit une traduction pour une plage physiquement contiguë.
         * 
         * @param device      Adresse de périphérique, obtenue par @ref Reserve.
         * @param physical    Début de la plage physique.
         * @param bytes       Longueur, multiple de la taille de page.
         * @param permissions Droits accordés. `None` n'a pas de sens ici.
         * 
         * @pre `device` et `physical` sont alignés sur une page, et `bytes` en
         *      est un multiple.
         */
        [[nodiscard]] MemoryStatus Map(DeviceAddress device, PhysicalAddress physical,
                                       std::uint64_t bytes, DmaPermissions permissions);

        /**
         * @brief Établit une traduction pour une mémoire dispersée.
         * 
         * Les morceaux sont posés bout à bout dans l'espace du périphérique :
         * il voit une plage contiguë commençant à `device`, quelle que soit la
         * dispersion réelle des trames.
         * 
         * En cas d'échec à mi-parcours, ce qui a déjà été posé est retiré : le
         * domaine ne garde jamais un mappage partiel, qui laisserait le
         * périphérique accéder à une partie d'un tampon dont il ne saurait rien.
         */
        [[nodiscard]] MemoryStatus MapScattered(DeviceAddress device,
                                                const ScatterList& chunks,
                                                DmaPermissions permissions);

        [[nodiscard]] MemoryStatus Unmap(DeviceAddress device, std::uint64_t bytes);

        // Change les droits d'une plage déjà traduite, sans la déplacer.
        [[nodiscard]] MemoryStatus Protect(DeviceAddress device, std::uint64_t bytes,
                                           DmaPermissions permissions);

        // Force la visibilité des modifications par le matériel.
        [[nodiscard]] MemoryStatus Flush();
        // Adresse physique derrière une adresse de périphérique, si elle existe.
        [[nodiscard]] lib::Option<PhysicalAddress> Translate(DeviceAddress device) const;
        // `true` si l'adresse porte une traduction dans ce domaine.
        [[nodiscard]] bool Contains(DeviceAddress device) const {
            return Translate(device).IsSome();
        }

        // --- Espace d'adressage du périphérique ---
        // Réserve une plage d'adresses, sans encore la traduire.
        [[nodiscard]] MemoryResult<DeviceAddress> Reserve(std::uint64_t bytes,
                                                          std::uint64_t alignment);

        // Rend une plage réservée. Le démappage reste à la charge de l'appelant.
        void Release(DeviceAddress device, std::uint64_t bytes);

        // --- Comptage, pour le diagnostic et les tests ---
        [[nodiscard]] std::uint64_t MappedBytes() const { return m_mapped; }
        [[nodiscard]] std::size_t DeviceCount() const { return m_devices; }

        friend class IommuManager;

    private:
        // Démappe sans prendre le verrou : l'appelant le tient déjà.
        MemoryStatus UnmapLocked(DeviceAddress device, std::uint64_t bytes);

        mutable IrqSpinlock m_lock{};

        const IommuOps* m_ops = nullptr;

        DomainId
        m_id     = DEFAULT_DOMAIN;
        bool
            m_live   = false;
        PhysicalAddress m_root{};
        std::uint64_t   m_cookie = 0;

        DeviceAddressAllocator m_addresses{};
        std::uint64_t
          m_mapped = 0;

        IommuDevice m_attached[MAX_DEVICES_PER_DOMAIN]{};
        std::size_t m_devices = 0;
    };

}
 // namespace aura::kernel::memory