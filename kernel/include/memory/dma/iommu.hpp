#pragma once

/**
 * @brief Gestionnaire des unités de traduction des accès périphériques.
 *
 * ## Deux mondes
 * Sans IOMMU, un périphérique émet directement des adresses physiques : lui
 * confier un tampon suppose que celui-ci soit physiquement contigu, et lui
 * donner une mauvaise adresse revient à lui laisser écrire n'importe où en
 * mémoire.
 *
 * Avec IOMMU, le périphérique voit un espace d'adressage qui lui est propre. Le
 * tampon peut être dispersé en mémoire tout en lui paraissant contigu, et ce
 * qu'il n'a pas le droit de toucher lui est simplement invisible.
 *
 * ## Pourquoi une table d'opérations, et non un Concept seul
 * Le reste du noyau résout ses backends à la compilation : `HardwarePaging` est
 * un Concept parce qu'une image ne tourne que sur une architecture. Cette raison
 * **ne vaut pas ici**. Un même binaire x86_64 démarre sur une machine Intel
 * comme sur une machine AMD, et le choix entre VT-d et AMD-Vi se fait à
 * l'amorçage, en lisant les tables du firmware. Il faut donc une indirection.
 *
 * Elle prend la forme d'une table de pointeurs de fonctions `constexpr`, et non
 * d'une classe à fonctions virtuelles, pour deux raisons qui tiennent au noyau :
 *   - **aucun constructeur statique n'est exécuté**. Un objet global de classe
 *     dérivée n'aurait jamais son pointeur de table virtuelle installé ; une
 *     table `constexpr` est posée en `.rodata` par l'éditeur de liens, sans la
 *     moindre initialisation à l'exécution ;
 *   - étant en mémoire morte, **elle ne peut pas être détournée** par une
 *     écriture errante. Pour un sous-système dont la raison d'être est de
 *     contenir les accès directs à la mémoire, ce n'est pas un détail.
 *
 * Le Concept @ref IommuBackend est conservé : il vérifie les signatures à la
 * compilation, et @ref MakeOps fabrique la table à partir de lui. Les deux
 * mécanismes se complètent au lieu de s'exclure.
 */

#include <concepts>
#include <cstddef>
#include <cstdint>

#include "lib/option.hpp"
#include "memory/core/address.hpp"
#include "memory/core/memory_error.hpp"
#include "memory/dma/iommu_domain.hpp"
#include "memory/dma/iommu_types.hpp"

namespace aura::kernel::memory {

    // ========================================================================
    // Ce qu'une unité annonce d'elle-même
    // ========================================================================
    struct IommuCapabilities {
        // Largeur de l'espace d'adressage offert aux périphériques.
        std::uint8_t device_address_bits = 0;
        // Tailles de page mappables, une par bit : le bit `n` signifie qu'une
        // page de `2^n` octets se pose en une seule entrée. Toutes les unités
        // savent faire 4 Kio ; les superpages sont facultatives.
        std::uint64_t page_sizes = 0;
        // Domaines distincts que le matériel sait distinguer.
        std::uint16_t max_domains = 0;

        /**
         * @brief L'unité espionne-t-elle les caches du processeur ?
         * 
         * Si non, toute modification des tables de traduction doit être vidangée
         * vers la mémoire avant que le matériel ne la lise. Le supposer à tort
         * donne une IOMMU qui traduit d'après des tables périmées — une panne
         * qui ne se manifeste que sous charge.
         */
        bool coherent_tables = false;

        [[nodiscard]] constexpr bool Supports(unsigned shift) const {
            return shift < 64 && (page_sizes & (std::uint64_t{1} << shift)) != 0;
        }
    };

    // ========================================================================
    // Contrat d'un backend
    // ========================================================================
    /**
     * @brief Ce que doit fournir une unité de traduction des accès périphériques.
     *
     * Toutes les opérations sont statiques : un backend n'a pas d'instance, il
     * pilote un matériel unique dont l'état vit dans son unité de traduction.
     * L'état propre à un domaine voyage dans le `IommuDomain` lui-même, par sa
     * racine de tables et son `Cookie`.
     */
    template <typename T>
    concept IommuBackend = requires(IommuDomain& domain, const IommuDomain& constant,
                                    const IommuDevice& device, IommuCapabilities& caps,
                                    PhysicalAddress physical, DeviceAddress address,
                                    DeviceRange range, std::uint64_t bytes,
                                    DmaPermissions permissions) {
        // Nom affiché au démarrage.
        { T::Name() } -> std::same_as<const char*>;

        /**
         * Cherche l'unité, projette ses registres, lit ses capacités et la met
         * en état de fonctionner. `false` si elle est absente : ce n'est pas une
         * erreur, seulement une machine qui n'en a pas.
         */
        { T::Probe(caps) } -> std::same_as<bool>;

        // --- Cycle de vie d'un domaine ---
        { T::CreateDomain(domain) } -> std::same_as<MemoryStatus>;
        { T::DestroyDomain(domain) } -> std::same_as<void>;

        // --- Traduction ---
        { T::Map(domain, address, physical, bytes, permissions) }
            -> std::same_as<MemoryStatus>;
        { T::Unmap(domain, address, bytes) } -> std::same_as<MemoryStatus>;
        { T::Protect(domain, address, bytes, permissions) } -> std::same_as<MemoryStatus>;
        { T::Translate(constant, address) } -> std::same_as<lib::Option<PhysicalAddress>>;

        // --- Rattachement ---
        { T::Attach(domain, device) } -> std::same_as<MemoryStatus>;
        { T::Detach(domain, device) } -> std::same_as<MemoryStatus>;

        // --- Invalidation ---
        // Séparée de Map et Unmap à dessein : poser dix traductions puis
        // invalider une fois coûte infiniment moins que dix invalidations, et
        // seul l'appelant sait où s'arrête son lot.
        { T::Invalidate(domain, range) } -> std::same_as<MemoryStatus>;
        { T::InvalidateAll(domain) } -> std::same_as<MemoryStatus>;
    };

    /**
     * @brief Table d'opérations d'un backend.
     *
     * Agrégat de pointeurs de fonctions, sans constructeur : une instance
     * `constexpr` se pose en `.rodata` et n'exige aucune initialisation à
     * l'exécution.
     */
    struct IommuOps {
        const char* (*Name)();
        bool (*Probe)(IommuCapabilities& capabilities);

        MemoryStatus (*CreateDomain)(IommuDomain& domain);
        void (*DestroyDomain)(IommuDomain& domain);

        MemoryStatus (*Map)(IommuDomain& domain, DeviceAddress device,
                            PhysicalAddress physical, std::uint64_t bytes,
                            DmaPermissions permissions);
        MemoryStatus (*Unmap)(IommuDomain& domain, DeviceAddress device,
                              std::uint64_t bytes);
        MemoryStatus (*Protect)(IommuDomain& domain, DeviceAddress device,
                                std::uint64_t bytes, DmaPermissions permissions);
        lib::Option<PhysicalAddress> (*Translate)(const IommuDomain& domain,
                                                  DeviceAddress device);

        MemoryStatus (*Attach)(IommuDomain& domain, const IommuDevice& device);
        MemoryStatus (*Detach)(IommuDomain& domain, const IommuDevice& device);

        MemoryStatus (*Invalidate)(IommuDomain& domain, DeviceRange range);
        MemoryStatus (*InvalidateAll)(IommuDomain& domain);
    };

    /**
     * @brief Fabrique la table d'opérations d'un backend.
     *
     * Mécanique et non écrite à la main : un backend qui oublierait une
     * opération ne compile pas, et aucune case ne peut rester nulle par
     * distraction.
     */
    template <IommuBackend T>
    [[nodiscard]] consteval IommuOps MakeOps() {
        return IommuOps{
            &T::Name,       &T::Probe,      &T::CreateDomain, &T::DestroyDomain,
            &T::Map,        &T::Unmap,      &T::Protect,      &T::Translate,
            &T::Attach,     &T::Detach,     &T::Invalidate,   &T::InvalidateAll,
        };
    }

    // ========================================================================
    // Absence d'IOMMU
    // ========================================================================
    /**
     * @brief Absence d'unité : le périphérique voit la mémoire physique.
     *
     * La traduction est l'identité. Les types restent distincts, ce qui garde le
     * code des pilotes correct le jour où une vraie unité s'interpose.
     *
     * Ce backend **n'isole rien**, et ne prétend pas le contraire : `Map` ne
     * pose aucune traduction puisqu'il n'y a pas de table, et un périphérique
     * peut atteindre toute la mémoire qu'on ait appelé `Map` ou non. C'est la
     * situation d'une machine sans IOMMU, pas une approximation de sécurité.
     */
    struct NoIommu {
        static const char* Name() { return "aucune (accès physique direct)"; }

        static bool Probe(IommuCapabilities& capabilities) {
            capabilities = IommuCapabilities{};
            capabilities.device_address_bits = static_cast<std::uint8_t>(PhysicalAddress::BITS);
            capabilities.page_sizes          = std::uint64_t{1} << Page::SHIFT;
            capabilities.max_domains         = 1;
            capabilities.coherent_tables     = true;
            return true;
  // Toujours disponible : c'est le repli.
        }

        static MemoryStatus CreateDomain(IommuDomain&) { return {}; }
        static void DestroyDomain(IommuDomain&) {}

        static MemoryStatus Map(IommuDomain&, DeviceAddress device,
                                PhysicalAddress physical, std::uint64_t,
                                DmaPermissions) {
            // Sans table, la seule traduction représentable est l'identité.
            // Demander autre chose serait une erreur de l'appelant, pas un
            // service dégradé : le taire produirait un périphérique écrivant à
            // une adresse que personne n'a choisie.
            if (device.Value() != physical.Value()) {
                return lib::Err(MemoryError::NotSupported);
            }
            return {};
        }

        static MemoryStatus Unmap(IommuDomain&, DeviceAddress, std::uint64_t) {
            return {};
        }

        static MemoryStatus Protect(IommuDomain&, DeviceAddress, std::uint64_t,
                                    DmaPermissions) {
            // Aucun droit n'est représentable sans table de traduction.
            return lib::Err(MemoryError::NotSupported);
        }

        static lib::Option<PhysicalAddress> Translate(const IommuDomain&,
                                                      DeviceAddress device) {
            return lib::Some(PhysicalAddress{device.Value()});
        }

        static MemoryStatus Attach(IommuDomain&, const IommuDevice&) { return {}; }
        static MemoryStatus Detach(IommuDomain&, const IommuDevice&) { return {}; }

        static MemoryStatus Invalidate(IommuDomain&, DeviceRange) { return {}; }
        static MemoryStatus InvalidateAll(IommuDomain&) { return {}; }

        // Conversion inverse, valide uniquement en l'absence d'IOMMU.
        static constexpr PhysicalAddress ToPhysical(DeviceAddress device) {
            return PhysicalAddress{device.Value()};
        }

        // `true` si une traduction est réellement en place. Jamais, ici.
        static constexpr bool IsPresent() { return false; }
    };

    static_assert(IommuBackend<NoIommu>,
                  "NoIommu doit satisfaire le contrat IommuBackend");

    inline constexpr IommuOps NO_IOMMU_OPS = MakeOps<NoIommu>();

    // ========================================================================
    // Gestionnaire
    // ========================================================================
    /**
     * @brief Point d'entrée unique du sous-système.
     *
     * Il possède les domaines — un tableau statique, pas d'allocation — choisit
     * le backend au démarrage, et tient le registre des fautes matérielles.
     */
    class IommuManager {
    public:
        constexpr IommuManager() = default;

        IommuManager(const IommuManager&)            = delete;
        IommuManager& operator=(const IommuManager&) = delete;

        /**
         * @brief Cherche une unité et la met en service.
         * 
         * Essaie les backends de l'architecture dans l'ordre, puis retombe sur
         * `NoIommu`. Crée ensuite le domaine de repli, qui reste vide.
         * 
         * @returns Toujours `Ok` sauf si le domaine de repli n'a pas pu être
         *          créé : une machine sans IOMMU est une machine valide.
         */
        MemoryStatus Initialise();
        [[nodiscard]] bool IsReady() const { return m_ready; }

        // `true` si une unité réelle traduit. `false` avec `NoIommu`.
        [[nodiscard]] bool IsPresent() const { return m_present; }
        [[nodiscard]] const char* Name() const {
            return (m_ops != nullptr) ? m_ops->Name() : "non initialisée";
        }

        [[nodiscard]] const IommuCapabilities& Capabilities() const {
            return m_capabilities;
        }

        // --- Domaines ---
        /**
         * @brief Crée un domaine vide.
         * 
         * @param window Fenêtre d'adresses distribuée aux pilotes. Vide : la
         *               fenêtre par défaut de l'unité est employée.
         */
        [[nodiscard]] MemoryResult<IommuDomain*> CreateDomain(DeviceRange window = {});

        // Détruit un domaine et rend ses tables. Refuse si des périphériques y
        // sont encore rattachés : les détacher d'abord est le travail du
        // pilote, et le faire à sa place masquerait l'oubli.
        [[nodiscard]] MemoryStatus DestroyDomain(IommuDomain& domain);

        /**
         * @brief Domaine où tombe tout périphérique qu'aucun pilote n'a réclamé.
         * 
         * Il est **vide**, et le reste. C'est la traduction concrète de la
         * fermeture par défaut : un périphérique inconnu ne peut rien atteindre.
         */
        [[nodiscard]] IommuDomain& DefaultDomain() { return m_domains[DEFAULT_DOMAIN]; }
        [[nodiscard]] lib::Option<IommuDomain*> Find(DomainId id);

        [[nodiscard]] std::size_t LiveDomains() const { return m_live_domains; }

        // --- Périphériques ---
        [[nodiscard]] MemoryStatus Attach(IommuDomain& domain, const IommuDevice& device);
        [[nodiscard]] MemoryStatus Detach(IommuDomain& domain, const IommuDevice& device);

        // --- Fautes ---
        // Journalise une faute matérielle. Ne panique jamais : une faute est la
        // preuve que l'isolation fonctionne, pas celle d'un bogue du noyau.
        void ReportFault(const DmaFault& fault);
        [[nodiscard]] std::uint64_t FaultCount() const { return m_faults; }
        [[nodiscard]] const DmaFault& LastFault() const { return m_last_fault; }

    private:
        [[nodiscard]] DeviceRange DefaultWindow() const;

        const IommuOps* m_ops = &NO_IOMMU_OPS;

        IommuCapabilities m_capabilities{};
        bool
              m_ready   = false;
        bool
              m_present = false;

        IommuDomain m_domains[MAX_DOMAINS]{};
        std::size_t m_live_domains = 0;

        std::uint64_t m_faults = 0;
        DmaFault
      m_last_fault{};
    };

    // Instance unique du noyau. Valide après InitialiseIommu.
    [[nodiscard]] IommuManager& Iommu();
    MemoryStatus InitialiseIommu();

}
 // namespace aura::kernel::memory