#pragma once

/**
 * @brief Supports mémoire : RAM, ROM, flash, NVRAM, MMIO, mémoire persistante.
 *
 * ## Pourquoi un support, et pas seulement un allocateur
 * Le gestionnaire physique ne connaît que des trames libres. Un noyau doit
 * pourtant composer avec des supports qui ne se ressemblent pas : de la DRAM
 * volatile, de la SRAM embarquée, de la ROM qui ne s'écrit jamais, de la flash
 * qui s'efface par blocs avant d'être réécrite, de la NVRAM qui survit à
 * l'extinction, ou des fenêtres MMIO qui ne sont pas de la mémoire du tout.
 *
 * Les traiter comme un seul type obligerait chaque appelant à deviner les
 * opérations permises. Ce module sépare donc deux questions :
 *   - **où** est le support et **ce qu'il est** (`MemoryMedium`) ;
 *   - **comment** on l'alloue ou on y accède (allocateur, projection, pilote).
 *
 * ## Une classe abstraite, mais froide
 * Cette abstraction est volontairement reléguée au chemin lent — découverte,
 * diagnostic, pilotes de flash ou de NVRAM. Le chemin chaud de l'allocation
 * reste le Concept `PhysicalAllocator`, résolu à la compilation. Une table
 * virtuelle sur chaque `AllocatePage` serait un coût que rien ne justifie.
 *
 * ## Ce que le contrat ne prétend pas faire
 * `Read`, `Write` et `Erase` sont des opérations **génériques et copiantes**.
 * Un pilote de flash qui doit envoyer une commande de programmation, ou une
 * MMIO qui exige des accès volatils, peuvent les redéfinir. Le support ne
 * remplace ni `MmioRegion`, ni `DmaBuffer`, ni le future pilote de stockage :
 * il les décrit et fournit le plus petit dénominateur commun.
 */

#include <cstddef>
#include <cstdint>

#include "hal/boot_info.hpp"
#include "lib/option.hpp"
#include "lib/span.hpp"
#include "lib/string.hpp"
#include "memory/core/memory_attributes.hpp"
#include "memory/core/memory_error.hpp"
#include "memory/core/range.hpp"
#include "memory/sync/spinlock.hpp"

namespace aura::kernel::memory {

    /// Longueur maximale d'un nom de support, zéro final exclu.
    inline constexpr std::size_t MAX_MEDIUM_NAME = 31;

    /**
     * @brief Nature physique d'un support.
     *
     * Les valeurs décrivent le comportement attendu, pas une technologie de
     * fabrication : deux mémoires flash de constructeurs différents partagent
     * la même entrée.
     */
    enum class MemoryMediumKind : std::uint8_t {
        Dram,        ///< RAM dynamique, volatile.
        Sram,        ///< RAM statique ou mémoire embarquée, volatile.
        Rom,         ///< Lecture seule, non effaçable.
        NorFlash,    ///< Flash NOR, effaçable par blocs, adressable en octets.
        NandFlash,   ///< Flash NAND, effaçable par blocs, accès par pages.
        Nvram,       ///< Mémoire non volatile à écriture d'octets.
        Persistent,  ///< Mémoire persistante adressable (NVDIMM, CXL PMEM).
        Mmio,        ///< Fenêtre de registres de périphérique.
        Framebuffer, ///< Surface graphique linéaire, écrite en masse.
        Firmware,    ///< Tables ACPI, Device Tree, ROM de firmware.
        Other,       ///< Support non classé.
    };

    /// Nom lisible, pour le journal de démarrage et le shell.
    const char* Describe(MemoryMediumKind kind);

    /// Droits d'accès génériques d'un support.
    enum class MediumAccess : std::uint8_t {
        None,       ///< Ni lecture ni écriture : support réservé.
        ReadOnly,   ///< Lecture seule.
        WriteOnly,  ///< Écriture seule : registre qui déclenche une action.
        ReadWrite,  ///< Lecture et écriture.
    };

    const char* Describe(MediumAccess access);

    /**
     * @brief Ce qu'un support sait faire, indépendamment de son pilote.
     *
     * Ces propriétés sont des **promesses** vérifiées par les implémentations,
     * pas des conseils. Un appelant peut s'y fier pour choisir un chemin :
     * réserver une page seulement si `allocatable`, n'écrire que si
     * `access == ReadWrite`, ou faire précéder une écriture d'un `Erase` si
     * `erase_before_write`.
     */
    struct MemoryMediumTraits {
        MediumAccess access = MediumAccess::ReadOnly;

        /// Accès à l'octet. Faux pour une flash NAND, lue par pages.
        bool byte_addressable = true;

        /// Le support peut porter du code exécutable.
        bool executable = false;

        /// Toute écriture exige l'effacement préalable du bloc qui la contient.
        bool erase_before_write = false;

        /// Le support peut être la cible d'un transfert DMA.
        bool dma_capable = false;

        /// Le processeur et les périphériques voient le même contenu sans
        /// entretien de cache explicite.
        bool cache_coherent = false;

        /// Le contenu survit à une extinction.
        bool persistent = false;

        /// Le support peut servir de mémoire vive au gestionnaire de trames.
        bool allocatable = false;

        /// Le support peut être projeté dans plusieurs espaces d'adressage.
        bool shareable = false;

        /// Taille d'un bloc d'effacement, en octets. Zéro si sans objet.
        std::uint64_t erase_block = 0;

        /// Plus petite unité d'écriture, en octets.
        std::uint64_t write_granularity = 1;

        [[nodiscard]] constexpr bool IsVolatile() const { return !persistent; }
        [[nodiscard]] constexpr bool IsFixed() const { return !allocatable; }

        [[nodiscard]] constexpr bool IsReadable() const {
            return access == MediumAccess::ReadOnly || access == MediumAccess::ReadWrite;
        }

        [[nodiscard]] constexpr bool IsWritable() const {
            return access == MediumAccess::WriteOnly || access == MediumAccess::ReadWrite;
        }

        [[nodiscard]] constexpr bool operator==(const MemoryMediumTraits&) const = default;
    };

    /**
     * @brief Un support mémoire décrit et, si possible, accessible.
     *
     * Invariants : `Range()` est non vide et alignée sur la granularité de la
     * plateforme ; `Traits()` ne promet jamais plus que ce que `Read`, `Write`
     * et `Erase` savent tenir.
     *
     * Propriété : le support ne possède pas les adresses qu'il décrit. Il ne
     * les libère jamais ; c'est le gestionnaire physique ou le firmware qui en
     * est propriétaire.
     *
     * Garanties SMP : la lecture des métadonnées est sûre une fois le support
     * publié ; les opérations d'accès sont sérialisées par l'implémentation si
     * le matériel l'exige.
     */
    class MemoryMedium {
    public:
        MemoryMedium()                                 = default;
        MemoryMedium(const MemoryMedium&)              = delete;
        MemoryMedium& operator=(const MemoryMedium&)   = delete;

        virtual ~MemoryMedium() = default;

        [[nodiscard]] virtual lib::StringView Name() const = 0;
        [[nodiscard]] virtual MemoryMediumKind Kind() const = 0;
        [[nodiscard]] virtual PhysicalRange Range() const = 0;
        [[nodiscard]] virtual MemoryMediumTraits Traits() const = 0;

        /**
         * @brief Copie `destination.Size()` octets à partir de `offset`.
         *
         * @param offset Décalage **relatif au début de `Range()`**.
         * @returns Le nombre d'octets lus, ou `NotSupported` si l'accès n'a
         *          pas de sens pour ce support, `PermissionDenied` si la
         *          lecture est interdite, `InvalidRange` si la demande déborde.
         */
        [[nodiscard]] virtual MemoryResult<std::size_t> Read(
            std::uint64_t /*offset*/, lib::Span<std::uint8_t> /*destination*/) const {
            return lib::Err(MemoryError::NotSupported);
        }

        /// Écrit les octets de `source`, avec les mêmes règles que `Read`.
        [[nodiscard]] virtual MemoryStatus Write(std::uint64_t /*offset*/,
                                                 lib::Span<const std::uint8_t> /*source*/) {
            return lib::Err(MemoryError::NotSupported);
        }

        /**
         * @brief Efface `bytes` octets à partir de `offset`.
         *
         * Réservé aux supports dont `erase_before_write` est vrai. Un support
         * qui n'a pas de commande d'effacement rend `NotSupported` plutôt que
         * de simuler un effacement par des écritures, qui ne serait pas fidèle
         * au matériel.
         */
        [[nodiscard]] virtual MemoryStatus Erase(std::uint64_t /*offset*/,
                                                 std::uint64_t /*bytes*/) {
            return lib::Err(MemoryError::NotSupported);
        }

        /// Force les écritures en attente à atteindre le support.
        [[nodiscard]] virtual MemoryStatus Sync() { return {}; }
    };

    /**
     * @brief Support adressable directement par le noyau.
     *
     * L'implémentation passe par la projection directe (`DirectMap`). Elle
     * convient donc à la RAM, à la ROM, à la NVRAM et aux fenêtres MMIO déjà
     * couvertes par l'espace du noyau — pas à une flash qui exige une
     * séquence de commandes.
     *
     * Les accès MMIO sont faits un octet à la fois à travers un pointeur
     * `volatile` : le compilateur ne peut ni fusionner deux écritures, ni
     * supprimer une lecture dont le résultat est un effet de bord.
     */
    class DirectMappedMedium : public MemoryMedium {
    public:
        DirectMappedMedium() = default;

        DirectMappedMedium(lib::StringView name, PhysicalRange range,
                           MemoryMediumKind kind, MemoryMediumTraits traits) {
            (void)Configure(name, range, kind, traits);
        }

        /**
         * @brief Renseigne le support.
         * @returns `InvalidArgument` si le nom est trop long, `InvalidRange`
         *          si la plage est vide.
         */
        [[nodiscard]] MemoryStatus Configure(lib::StringView name, PhysicalRange range,
                                             MemoryMediumKind kind,
                                             MemoryMediumTraits traits);

        [[nodiscard]] lib::StringView Name() const override {
            return lib::StringView{m_name, m_name_length};
        }
        [[nodiscard]] MemoryMediumKind Kind() const override { return m_kind; }
        [[nodiscard]] PhysicalRange     Range() const override { return m_range; }
        [[nodiscard]] MemoryMediumTraits Traits() const override { return m_traits; }

        [[nodiscard]] MemoryResult<std::size_t> Read(
            std::uint64_t offset, lib::Span<std::uint8_t> destination) const override;

        [[nodiscard]] MemoryStatus Write(
            std::uint64_t offset, lib::Span<const std::uint8_t> source) override;

    protected:
        [[nodiscard]] bool Contains(std::uint64_t offset, std::size_t bytes) const;

        char               m_name[MAX_MEDIUM_NAME + 1]{};
        std::size_t        m_name_length = 0;
        PhysicalRange      m_range{};
        MemoryMediumKind   m_kind   = MemoryMediumKind::Other;
        MemoryMediumTraits m_traits{};
    };

    /**
     * @brief Support d'amorçage, bâti depuis la carte mémoire du firmware.
     *
     * Chaque région devient un support décrit par ses droits réels :
     * - `Usable` : DRAM allouable, lisible, inscriptible et partageable ;
     * - `AcpiReclaimable` / `AcpiNvs` : firmware en lecture seule ;
     * - `KernelImage` : DRAM en lecture seule — le noyau ne se réécrit pas ;
     * - `Reserved` / `Defective` : support réservé, aucun accès générique.
     *
     * Aucune région réservée n'est touchée : la décrire ne l'ouvre pas.
     */
    class BootRegionMedium final : public DirectMappedMedium {
    public:
        BootRegionMedium() = default;

        /// Renseigne le support depuis une région de `BootInfo`.
        [[nodiscard]] MemoryStatus ConfigureBoot(std::size_t index,
                                                 const HAL::MemoryRegion& region);
    };

    /**
     * @brief Registre des supports mémoire connus.
     *
     * Table à capacité fixe, sans allocation : elle est utilisable avant le tas.
     * Les supports d'amorçage sont construits en place dans le registre ; les
     * supports fournis par un pilote restent la propriété de leur pilote et ne
     * sont référencés que par pointeur.
     *
     * Garanties SMP : toutes les opérations publiques prennent le verrou.
     */
    class MemoryMediumRegistry {
    public:
        /// Régions d'amorçage, plus quelques supports ajoutés par des pilotes.
        static constexpr std::size_t CAPACITY = HAL::MAX_MEMORY_REGIONS + 8;

        constexpr MemoryMediumRegistry() = default;

        MemoryMediumRegistry(const MemoryMediumRegistry&)            = delete;
        MemoryMediumRegistry& operator=(const MemoryMediumRegistry&) = delete;

        /**
         * @brief Décrit chaque région de la carte mémoire.
         *
         * @returns `NoSpace` si une région ne tient pas, `InvalidState` si
         *          l'initialisation a déjà eu lieu.
         *
         * @post Les noms sont stables et uniques (`boot0`, `boot1`, ...).
         */
        [[nodiscard]] MemoryStatus InitialiseFrom(const HAL::BootInfo& info);

        /// Ajoute un support. @returns `AlreadyExists` si son nom est pris.
        [[nodiscard]] MemoryStatus Register(MemoryMedium& medium);

        /// Retire un support. Ne détruit jamais un support d'amorçage.
        bool Unregister(MemoryMedium& medium);

        [[nodiscard]] lib::Option<MemoryMedium*> Find(lib::StringView name);
        [[nodiscard]] lib::Option<const MemoryMedium*> Find(lib::StringView name) const;

        [[nodiscard]] lib::Option<MemoryMedium*> At(std::size_t index);
        [[nodiscard]] lib::Option<const MemoryMedium*> At(std::size_t index) const;

        /// Premier support dont la plage contient `address`.
        [[nodiscard]] lib::Option<MemoryMedium*> FindContaining(PhysicalAddress address);

        /// Supports d'une nature donnée, dans l'ordre d'enregistrement.
        [[nodiscard]] lib::Option<MemoryMedium*> FindByKind(MemoryMediumKind kind,
                                                            std::size_t occurrence = 0);

        [[nodiscard]] std::size_t Count() const;
        [[nodiscard]] std::size_t Count(MemoryMediumKind kind) const;

        /// Somme des tailles des supports de cette nature.
        [[nodiscard]] std::uint64_t TotalBytes(MemoryMediumKind kind) const;

        [[nodiscard]] bool IsInitialised() const { return m_boot_count != 0; }

    private:
        [[nodiscard]] MemoryMedium* FindLocked(lib::StringView name) const;
        [[nodiscard]] bool          RegisterLocked(MemoryMedium& medium);

        MemoryMedium* m_media[CAPACITY]{};
        std::size_t   m_count = 0;

        alignas(BootRegionMedium)
            std::uint8_t m_boot_storage[sizeof(BootRegionMedium) * HAL::MAX_MEMORY_REGIONS]{};
        std::size_t m_boot_count = 0;

        mutable IrqSpinlock m_lock;
    };

    /// Registre du noyau. Valide avant le gestionnaire physique.
    [[nodiscard]] MemoryMediumRegistry& MemoryMedia();

    /**
     * @brief Traduit les propriétés d'un support en attributs de projection.
     *
     * C'est le pont entre « ce que le support promet » et « ce que la MMU doit
     * poser » :
     * - `None` devient une page de garde ;
     * - `ReadOnly` devient lecture seule ;
     * - `WriteOnly` devient lecture-écriture, faute de bit write-only dans les
     *   trois architectures — l'accesseur `WriteOnly<T>` reste la protection ;
     * - MMIO devient `Device`, NVRAM devient `WriteThrough`.
     *
     * @param privilege `User` pour une projection destinée à un pilote en
     *                  espace utilisateur.
     */
    [[nodiscard]] MemoryAttributes AttributesForMedium(
        const MemoryMedium& medium,
        Privilege privilege = Privilege::Kernel);

} // namespace aura::kernel::memory
