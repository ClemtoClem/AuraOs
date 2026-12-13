#pragma once

/**
 * @file manager.hpp
 * @brief Le registre des périphériques et des pilotes, et le seul lieu où ils
 *        se marient.
 *
 * ## Qui appelle quoi
 * ```text
 *   RegisterBus(bus)       → bus.Scan() → AddDevice() → sondage de ce périphérique
 *   RegisterDriver(driver) → sondage de tous les périphériques libres par ce pilote
 *   liaison réussie        → nouvel essai des périphériques en attente
 * ```
 * L'ordre d'arrivée des bus et des pilotes est donc indifférent : un
 * périphérique déclaré avant son pilote est lié à l'enregistrement du pilote,
 * un pilote enregistré avant son périphérique le lie à la déclaration.
 *
 * ## Le verrou n'est pas tenu pendant `Bind`
 * Un pilote qui se saisit d'un contrôleur de bus déclare les périphériques
 * qu'il révèle, donc rappelle `AddDevice` : tenir le verrou pendant `Bind`
 * serait un interblocage garanti. Le périphérique est à la place **réservé**
 * (état `Probing`) avant que le verrou ne soit rendu, ce qui suffit à écarter
 * un autre cœur qui tenterait de le lier au même instant.
 *
 * ## Appariement en O(pilotes × périphériques)
 * Sans conséquence à l'échelle d'AuraOS. Il vaut mieux le dire que de bâtir un
 * index dont personne n'a encore besoin.
 */

#include <cstddef>

#include "dev/bus.hpp"
#include "dev/device.hpp"
#include "dev/driver.hpp"
#include "dev/error.hpp"
#include "lib/option.hpp"
#include "memory/sync/spinlock.hpp"

namespace aura::kernel::dev {

    /// Périphériques retenus simultanément, racines de bus comprises. La
    /// machine `virt` d'AArch64 en déclare une cinquantaine, dont trente-deux
    /// transports virtio.
    inline constexpr std::size_t MAX_DEVICES = 128;

    inline constexpr std::size_t MAX_DRIVERS = 32;
    inline constexpr std::size_t MAX_BUSES   = 8;

    class DriverManager {
    public:
        constexpr DriverManager() = default;

        DriverManager(const DriverManager&)            = delete;
        DriverManager& operator=(const DriverManager&) = delete;

        // --- Bus ---

        /**
         * @brief Enregistre un bus, crée sa racine et le parcourt.
         * @returns `NotPresent` si le bus n'existe pas sur cette machine ; il
         *          n'est alors pas retenu.
         */
        [[nodiscard]] DeviceStatus RegisterBus(Bus& bus);

        // --- Périphériques ---

        /**
         * @brief Déclare un périphérique, puis cherche un pilote pour lui.
         *
         * @returns Le périphérique, qu'un pilote l'ait lié ou non ;
         *          `AlreadyExists` si le nom est pris ; `NoSpace` si la table
         *          est pleine — le périphérique est alors compté par
         *          `RejectedCount`, pour qu'un tableau trop petit se voie.
         */
        [[nodiscard]] DeviceResult<Device*> AddDevice(const DeviceDescription& description);

        /**
         * @brief Retire un périphérique, ses descendants d'abord.
         *
         * Un enfant ne survit pas à son parent : un disque ne reste pas
         * joignable une fois son contrôleur retiré.
         *
         * @returns `Busy` si l'un d'eux est en cours de sondage.
         */
        [[nodiscard]] DeviceStatus RemoveDevice(Device& device);

        /**
         * @brief Retire tous les descendants d'un périphérique, pas lui-même.
         *
         * Ce que fait le destructeur d'un pilote de bus — pont hôte PCI,
         * transport virtio — avant de rendre ce que ses enfants désignent.
         *
         * @returns `Busy` si l'un d'eux est en cours de sondage.
         */
        [[nodiscard]] DeviceStatus RemoveChildren(const Device& parent);

        // --- Pilotes ---

        /// Enregistre un pilote et lui propose chaque périphérique libre.
        [[nodiscard]] DeviceStatus RegisterDriver(Driver& driver);

        /**
         * @brief Détache un pilote de tous ses périphériques, puis l'oublie.
         *
         * Les périphériques redeviennent libres ; ils seront proposés au
         * prochain pilote enregistré.
         *
         * @returns `Busy` si un sondage est en cours — le pilote pourrait
         *          être celui qu'on est en train d'appeler.
         */
        [[nodiscard]] DeviceStatus UnregisterDriver(Driver& driver);

        /**
         * @brief Repropose les périphériques en attente, jusqu'à ce que plus
         *        rien ne bouge.
         *
         * Appelé de lui-même après chaque liaison réussie. À appeler aussi
         * quand une dépendance **extérieure** au modèle apparaît — l'allocateur
         * DMA, dont les pilotes virtio ont besoin et qui est mis en service
         * après eux.
         */
        void RetryDeferred();

        // --- Inventaire ---

        [[nodiscard]] std::size_t DeviceCount() const;
        [[nodiscard]] std::size_t BoundCount() const;
        [[nodiscard]] std::size_t DeferredCount() const;
        [[nodiscard]] std::size_t DriverCount() const;
        [[nodiscard]] std::size_t BusCount() const;

        /// Périphériques présents d'une fonction donnée, liés ou non.
        [[nodiscard]] std::size_t DeviceCount(DeviceClass device_class) const;
        [[nodiscard]] std::size_t BoundCount(DeviceClass device_class) const;

        /// Périphérique numéro `occurrence` de cette fonction.
        [[nodiscard]] lib::Option<Device*> FindByClass(DeviceClass device_class,
                                                       std::size_t occurrence = 0);

        /**
         * @brief Met en veille tous les périphériques liés.
         *
         * Appelé à un point calme de la séquence d'alimentation : les pilotes
         * peuvent dormir ou attendre le matériel, ce que le gestionnaire de bus
         * ne fait jamais sous son verrou.
         *
         * @returns La première erreur rencontrée ; les autres périphériques sont
         *          tout de même visités.
         */
        [[nodiscard]] DeviceStatus SuspendAll();

        /// Réveille tous les périphériques liés. Même discipline que `SuspendAll`.
        [[nodiscard]] DeviceStatus ResumeAll();

        /// Prépare tous les périphériques liés à une extinction.
        void ShutdownAll();

        /// Déclarations refusées faute de place.
        [[nodiscard]] std::size_t RejectedCount() const;

        /// Périphérique numéro `index`, dans l'ordre des emplacements.
        [[nodiscard]] lib::Option<Device*> DeviceAt(std::size_t index);

        [[nodiscard]] lib::Option<Device*> Find(lib::StringView name);

        /// Racine d'un bus enregistré, par son nom.
        [[nodiscard]] lib::Option<Device*> FindBusRoot(lib::StringView name);

        [[nodiscard]] lib::Option<Driver*> DriverAt(std::size_t index) const;

        /// Nombre de périphériques dont `parent` est le parent direct.
        [[nodiscard]] std::size_t ChildCount(const Device& parent) const;

    private:
        /**
         * @brief Propose un périphérique aux pilotes.
         * @param only Pilote unique à essayer, ou `nullptr` pour tous.
         * @returns `true` si un pilote s'en est saisi.
         */
        bool Probe(Device& device, Driver* only);

        /// Détache un périphérique de son pilote, verrou non tenu.
        [[nodiscard]] DeviceStatus Detach(Device& device);

        [[nodiscard]] Device* FindLocked(lib::StringView name);

        Device      m_devices[MAX_DEVICES]{};
        Driver*     m_drivers[MAX_DRIVERS]{};
        Bus*        m_buses[MAX_BUSES]{};
        Device*     m_bus_roots[MAX_BUSES]{};
        std::size_t m_rejected = 0;

        /// Sondages en cours, tous cœurs confondus.
        std::size_t m_probing = 0;

        /// Évite qu'une liaison faite pendant un nouvel essai n'en lance un autre, imbriqué.
        bool m_retrying     = false;
        bool m_retry_needed = false;

        mutable memory::IrqSpinlock m_lock;
    };

    /// Instance unique du noyau.
    [[nodiscard]] DriverManager& Devices();

} // namespace aura::kernel::dev
