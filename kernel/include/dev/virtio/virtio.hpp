#pragma once

/**
 * @file virtio.hpp
 * @brief Virtio 1.x : le contrat d'un transport, la file virtuelle, et la
 *        séquence d'initialisation commune à tous les périphériques.
 *
 * ## Pourquoi virtio d'abord
 * C'est le seul matériel que les trois machines émulées exposent à
 * l'identique : un disque, une source d'entropie, une carte réseau, décrits par
 * la même spécification — seul le **transport** change. Sur `virt` d'ARM et de
 * RISC-V, des fenêtres MMIO déclarées par le Device Tree ; sur PC, des
 * fonctions PCI. Un pilote virtio-blk écrit une fois sert donc les trois.
 *
 * ```text
 *   bus de plateforme ─> virtio,mmio ───┐
 *                                       ├─> Device « virtio,device2 » ─> virtio-blk
 *   pont hôte PCI ────> 1AF4:10xx ──────┘   Device « virtio,device4 » ─> virtio-rng
 * ```
 *
 * Le transport est un pilote comme un autre : il se lie à sa fenêtre ou à sa
 * fonction PCI, lit le type du périphérique, et déclare un `Device` enfant dont
 * la chaîne `compatible` est celle du binding Device Tree officiel —
 * `virtio,device<ID>`. Les pilotes de périphérique s'apparient donc par leur
 * table `COMPATIBLE`, comme tous les autres.
 *
 * ## Ce qui est pris en charge, et ce qui ne l'est pas
 * - **Virtio 1.x uniquement** (« moderne »). L'interface *legacy* d'avant 1.0
 *   a une autre disposition de files ; QEMU la choisit par défaut pour
 *   virtio-mmio, d'où `-global virtio-mmio.force-legacy=false` dans le Makefile.
 * - **Files « split »**, pas « packed ».
 * - **Par scrutation, sans interruption.** Livrer une interruption virtio
 *   exige de traduire son spécificateur (Device Tree) ou de programmer un MSI-X
 *   (PCI) : ni les domaines d'interruptions ni les MSI n'existent encore. Une
 *   requête est donc soumise puis attendue ; c'est correct, et lent seulement
 *   pour qui aurait autre chose à faire pendant l'attente.
 */

#include <cstddef>
#include <cstdint>

#include "dev/device.hpp"
#include "dev/error.hpp"
#include "lib/box.hpp"
#include "lib/span.hpp"
#include "memory/core/address.hpp"
#include "memory/dma/dma_allocator.hpp"
#include "memory/sync/spinlock.hpp"

namespace aura::kernel::dev::virtio {

    // ========================================================================
    // CONSTANTES DE LA SPÉCIFICATION
    // ========================================================================

    /// Types de périphérique (virtio 1.2, §5).
    namespace DeviceType {
        inline constexpr std::uint32_t NONE    = 0;
        inline constexpr std::uint32_t NETWORK = 1;
        inline constexpr std::uint32_t BLOCK   = 2;
        inline constexpr std::uint32_t CONSOLE = 3;
        inline constexpr std::uint32_t ENTROPY = 4;
        inline constexpr std::uint32_t GPU     = 16;
        inline constexpr std::uint32_t INPUT   = 18;
        inline constexpr std::uint32_t SOUND   = 25;
    } // namespace DeviceType

    /// Bits du registre d'état (§2.1).
    namespace Status {
        inline constexpr std::uint8_t ACKNOWLEDGE = 1;
        inline constexpr std::uint8_t DRIVER      = 2;
        inline constexpr std::uint8_t DRIVER_OK   = 4;
        inline constexpr std::uint8_t FEATURES_OK = 8;
        inline constexpr std::uint8_t NEEDS_RESET = 64;
        inline constexpr std::uint8_t FAILED      = 128;
    } // namespace Status

    /// Fonctionnalités indépendantes du type de périphérique (§6).
    namespace Feature {
        /// Le périphérique parle virtio 1.x. Exigé : sans lui, c'est l'interface legacy.
        inline constexpr std::uint64_t VERSION_1 = 1ull << 32;
    } // namespace Feature

    /// Longueur maximale d'une chaîne de descripteurs soumise d'un coup.
    inline constexpr std::size_t MAX_CHAIN = 4;

    // ========================================================================
    // TRANSPORT
    // ========================================================================

    /**
     * @brief Ce qu'un transport sait faire, et rien de plus.
     *
     * Deux implémentations, choisies à l'exécution selon le bus où le
     * périphérique a été trouvé : c'est le cas où la règle du projet veut une
     * table virtuelle. Un pilote de périphérique ne voit jamais que ceci.
     */
    class Transport {
    public:
        Transport()                            = default;
        Transport(const Transport&)            = delete;
        Transport& operator=(const Transport&) = delete;

        virtual ~Transport() = default;

        /// Type du périphérique, `DeviceType::NONE` pour un emplacement vide.
        [[nodiscard]] virtual std::uint32_t DeviceId() const = 0;

        [[nodiscard]] virtual std::uint8_t ReadStatus()                   = 0;
        virtual void                       WriteStatus(std::uint8_t status) = 0;

        [[nodiscard]] virtual std::uint64_t DeviceFeatures()                        = 0;
        virtual void                        WriteDriverFeatures(std::uint64_t features) = 0;

        /// Taille maximale de la file `index`, zéro si elle n'existe pas.
        [[nodiscard]] virtual std::uint16_t QueueMaxSize(std::uint16_t index) = 0;

        /// Déclare les trois zones d'une file et la met en service.
        [[nodiscard]] virtual DeviceStatus EnableQueue(std::uint16_t index, std::uint16_t size,
                                                       memory::DeviceAddress descriptors,
                                                       memory::DeviceAddress driver_area,
                                                       memory::DeviceAddress device_area) = 0;

        /// Prévient le périphérique que la file `index` a du nouveau.
        virtual void Notify(std::uint16_t index) = 0;

        /// Lit l'espace de configuration propre au type de périphérique.
        [[nodiscard]] virtual std::uint32_t ReadConfig32(std::uint32_t offset) = 0;
        [[nodiscard]] virtual std::uint8_t  ReadConfig8(std::uint32_t offset)  = 0;
        /// Écrit dans l'espace de configuration (sélecteurs de virtio-input,
        /// acquittement des événements de virtio-gpu).
        virtual void WriteConfig32(std::uint32_t offset, std::uint32_t value) = 0;
        virtual void WriteConfig8(std::uint32_t offset, std::uint8_t value)   = 0;

        /**
         * @brief Rend le périphérique apte à émettre du DMA.
         *
         * Sur PCI : bit maître de bus, et rattachement au domaine IOMMU du
         * noyau s'il y a une IOMMU. Sur MMIO : rien. Appelé par
         * `DmaAccess`, qui défait l'autorisation à sa destruction.
         */
        [[nodiscard]] virtual DeviceStatus EnableDma() { return {}; }
        virtual void                       DisableDma() {}

        /// Lit un champ de 64 bits, relu tant que la génération change (§2.5.1).
        [[nodiscard]] std::uint64_t ReadConfig64(std::uint32_t offset);

        /// Réinitialise, et attend que le périphérique le confirme.
        [[nodiscard]] DeviceStatus Reset();

    protected:
        /// Compteur de génération de la configuration, 0 si le transport n'en a pas.
        [[nodiscard]] virtual std::uint32_t ConfigGeneration() = 0;
    };

    /// Le transport d'un périphérique virtio, ou `nullptr` s'il n'en vient pas.
    [[nodiscard]] Transport* TransportOf(const Device& device);

    /**
     * @brief Déclare le périphérique qu'un transport a trouvé.
     *
     * Nommé `virtioN` au premier numéro libre, compatible `virtio,device<ID>`
     * en hexadécimal — la chaîne du binding Device Tree officiel —, enfant du
     * transport. Le transport le retire dans son destructeur, par
     * `DriverManager::RemoveChildren`.
     */
    [[nodiscard]] DeviceStatus DeclareDevice(Device& parent, Transport& transport);

    // ========================================================================
    // RAII DU PÉRIPHÉRIQUE
    // ========================================================================

    /**
     * @brief Autorisation de DMA, retirée à la destruction.
     *
     * Premier membre acquis par un pilote, donc dernier rendu : le périphérique
     * ne perd son accès à la mémoire qu'une fois réinitialisé et ses tampons
     * rendus.
     */
    class DmaAccess {
    public:
        constexpr DmaAccess() = default;
        DmaAccess(const DmaAccess&)            = delete;
        DmaAccess& operator=(const DmaAccess&) = delete;
        DmaAccess(DmaAccess&& other) noexcept : m_transport(other.m_transport) { other.m_transport = nullptr; }
        DmaAccess& operator=(DmaAccess&& other) noexcept;
        ~DmaAccess();

        [[nodiscard]] static DeviceResult<DmaAccess> Enable(Transport& transport);

    private:
        explicit DmaAccess(Transport& transport) : m_transport(&transport) {}
        Transport* m_transport = nullptr;
    };

    /**
     * @brief Le périphérique en service ; réinitialisé à la destruction.
     *
     * Réinitialiser est la seule façon sûre d'arrêter un périphérique virtio :
     * après la confirmation, il ne touche plus à aucune file. Ce membre est
     * donc détruit **avant** les files et les tampons qu'il pourrait lire.
     */
    class Activation {
    public:
        constexpr Activation() = default;
        Activation(const Activation&)            = delete;
        Activation& operator=(const Activation&) = delete;
        Activation(Activation&& other) noexcept
            : m_transport(other.m_transport), m_features(other.m_features) {
            other.m_transport = nullptr;
        }
        Activation& operator=(Activation&& other) noexcept;
        ~Activation();

        /**
         * @brief Étapes 1 à 6 de §3.1.1 : réinitialiser, reconnaître,
         *        négocier.
         *
         * @param wanted Fonctionnalités que le pilote sait employer.
         *               `VERSION_1` est ajoutée d'office et exigée.
         * @returns L'activation en cours — encore sans `DRIVER_OK` — et, par
         *          `Features`, ce qui a été accepté des deux côtés.
         */
        [[nodiscard]] static DeviceResult<Activation> Begin(Transport& transport, std::uint64_t wanted);

        /// Étape 8 : `DRIVER_OK`. À appeler une fois les files en service.
        [[nodiscard]] DeviceStatus Complete();

        [[nodiscard]] std::uint64_t Features() const { return m_features; }
        [[nodiscard]] bool Has(std::uint64_t feature) const { return (m_features & feature) != 0; }

    private:
        explicit Activation(Transport& transport) : m_transport(&transport) {}
        Transport*    m_transport = nullptr;
        std::uint64_t m_features  = 0;
    };

    // ========================================================================
    // FILE VIRTUELLE
    // ========================================================================

    /// Un maillon d'une chaîne de descripteurs.
    struct Segment {
        memory::DeviceAddress address{};
        std::uint32_t         length = 0;
        /// Le périphérique écrit dans ce tampon (réponse), ou le lit (requête).
        bool device_writes = false;
    };

    /**
     * @brief Une file « split » (§2.7), tenue dans une seule page DMA.
     *
     * Table de descripteurs, anneau du pilote, anneau du périphérique : les
     * trois zones sont découpées dans le même tampon, ce que virtio 1.x permet
     * puisque chaque adresse est déclarée séparément.
     *
     * Synchrone : `Submit` soumet une chaîne, prévient le périphérique et
     * attend qu'il la rende. Un verrou sérialise les appelants.
     */
    class Virtqueue {
    public:
        /// Taille retenue : assez pour quelques requêtes, et tout tient dans une page.
        static constexpr std::uint16_t PREFERRED_SIZE = 64;

        /**
         * @brief Prend le tampon de la file, et la déclare au transport.
         * @pre `Activation::Begin` a réussi : la file se déclare entre la
         *      négociation et `DRIVER_OK`.
         */
        [[nodiscard]] static DeviceResult<lib::Box<Virtqueue>> Create(Transport& transport,
                                                                      std::uint16_t index);

        /**
         * @brief Soumet une chaîne et attend son retour.
         * @returns Le nombre d'octets que le périphérique a écrits ; `Timeout`
         *          s'il ne l'a pas rendue.
         */
        [[nodiscard]] DeviceResult<std::uint32_t> Submit(lib::Span<const Segment> chain);

        [[nodiscard]] std::uint16_t Size() const { return m_size; }

        // --------------------------------------------------------------
        // Mode réception (files d'événements)
        // --------------------------------------------------------------
        // Le périphérique remplit des tampons à son rythme : ils sont armés
        // d'avance, un descripteur chacun, puis récupérés sans attendre et
        // réarmés. Une file sert soit `Submit`, soit ce mode, jamais les deux.

        /// Arme un tampon inscriptible par le périphérique dans le descripteur
        /// `slot` (< Size) et le publie.
        [[nodiscard]] DeviceStatus Arm(std::uint16_t slot, const Segment& buffer);

        /// Prend le prochain tampon rendu, sans attendre.
        /// @returns `false` si le périphérique n'a rien rendu.
        [[nodiscard]] bool Reap(std::uint16_t& slot, std::uint32_t& written);

        /// Republie un descripteur déjà armé, après lecture de son contenu.
        void Rearm(std::uint16_t slot);

        /// Prévient le périphérique des tampons republiés.
        void Kick();

        /// Public pour `Box::TryMake` ; passer par `Create`.
        Virtqueue(Transport& transport, std::uint16_t index) : m_transport(&transport), m_index(index) {}

    private:
        /**
         * @brief Un champ de l'anneau, au décalage donné dans la page.
         *
         * `volatile` : le périphérique écrit dans l'anneau à l'insu du
         * compilateur, qui garderait sinon en registre un indice déjà périmé.
         */
        template <typename T>
        [[nodiscard]] volatile T& At(std::uint32_t offset) const {
            return *reinterpret_cast<volatile T*>(static_cast<std::uint8_t*>(m_ring.Data()) + offset);
        }

        Transport*        m_transport;
        std::uint16_t     m_index;
        std::uint16_t     m_size          = 0;
        std::uint16_t     m_last_used     = 0;
        std::uint32_t     m_driver_offset = 0;
        std::uint32_t     m_device_offset = 0;
        /// Posé après une attente sans réponse : une chaîne est peut-être
        /// encore entre les mains du périphérique, et réutiliser ses
        /// descripteurs lui ferait lire autre chose que ce qu'il croit.
        bool              m_broken = false;
        memory::DmaBuffer m_ring{};
        memory::Spinlock  m_lock;
    };

} // namespace aura::kernel::dev::virtio
