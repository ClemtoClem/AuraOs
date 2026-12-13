#pragma once

/**
 * @file pci_host.hpp
 * @brief Le pilote du pont hôte PCI : l'énumérateur, tenu comme n'importe
 *        quel autre pilote.
 *
 * ## Même motif que tous les pilotes
 * Liaison = construction : `Create` met les fenêtres de configuration en
 * service, parcourt le bus, et déclare chaque fonction trouvée comme un
 * `Device` enfant du pont. Détachement = destruction : les fonctions déclarées
 * sont retirées **d'abord** — elles désignent des objets de l'énumérateur —
 * puis l'énumérateur disparaît, et ses fenêtres ECAM sont démappées par le
 * destructeur de leur `MmioRegion`.
 *
 * ## L'arbre suit les ponts
 * Une fonction située derrière un pont PCI-PCI a ce pont pour parent. Retirer
 * le pont retire donc tout ce qui se trouve derrière lui, comme sur le
 * matériel.
 *
 * ## Ce qui n'est pas déclaré
 * Un BAR mémoire de base nulle : le firmware ne l'a pas placé — c'est le cas de
 * tous sur la machine `virt` d'ARM — et une ressource à l'adresse zéro ferait
 * écrire un pilote au début de la RAM. L'attribution des BAR reste à faire.
 *
 * ## Un seul pont hôte
 * Le bus PCI du modèle déclare **un** pont, qui couvre tous les segments
 * annoncés par le firmware : l'énumérateur sait déjà les parcourir ensemble.
 * Séparer un pont par segment viendra avec la première machine qui en a
 * plusieurs.
 */

#include "dev/driver.hpp"
#include "dev/pci/pci.hpp"

namespace aura::kernel::dev {

    class PciHostBridge final : public DriverInstance {
    public:
        static constexpr const char*       NAME         = "pci-host";
        static constexpr const char* const COMPATIBLE[] = {"aura,pci-host"};
        static constexpr DeviceClass       CLASS        = DeviceClass::Bus;

        /**
         * @brief Met les fenêtres en service, énumère, déclare les fonctions.
         * @returns `NotPresent` si aucune fenêtre n'est accessible ; `Busy` si
         *          un pont hôte est déjà lié.
         */
        [[nodiscard]] static DeviceResult<lib::Box<PciHostBridge>> Create(Device& device);

        /// Retire les fonctions déclarées, puis démappe les fenêtres.
        ~PciHostBridge() override;

        [[nodiscard]] pci::PciBus& Enumerator() { return m_bus; }

        /// Fonctions déclarées au modèle, sur celles que l'énumérateur a trouvées.
        [[nodiscard]] std::size_t DeclaredCount() const { return m_declared; }

        /// Public pour `Box::TryMake` ; passer par `Create`.
        explicit PciHostBridge(Device& device) : m_device(&device) {}

    private:
        /// Déclare chaque fonction énumérée comme un `Device` enfant.
        void DeclareFunctions();

        /// Retire tous les périphériques dont le pont est le parent.
        void RemoveFunctions();

        Device*     m_device;
        pci::PciBus m_bus{};
        std::size_t m_declared   = 0;
        bool        m_registered = false;
    };

    using PciHostDriver = InstanceDriver<PciHostBridge>;

    /// La fonction PCI qu'un périphérique décrit, ou `nullptr` hors du bus PCI.
    [[nodiscard]] const pci::PciDevice* PciFunction(const Device& device);

} // namespace aura::kernel::dev
