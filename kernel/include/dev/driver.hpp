#pragma once

/**
 * @file driver.hpp
 * @brief Contrat d'un pilote : reconnaître un périphérique, puis s'en saisir.
 *
 * ## `virtual`, pour la deuxième fois
 * L'ensemble des pilotes chargés se constitue à l'exécution, exactement comme
 * celui des systèmes de fichiers montés : une table virtuelle est la réponse
 * juste. Le raisonnement est celui de `fs/node.hpp`, et le contre-exemple reste
 * `HardwarePaging`, dont le choix est connu à la compilation.
 *
 * ## Deux temps, et pourquoi
 * `Match` est une question sans effet : il peut être appelé sur tous les
 * périphériques, par n'importe quel cœur, sans rien toucher. `Bind` est
 * l'action : il réserve le matériel, et peut échouer. Les séparer permet au
 * gestionnaire de choisir **avant** d'agir, et à un pilote de refuser un
 * périphérique qu'il a reconnu mais qu'il ne peut pas servir.
 *
 * ## Tables d'appariement
 * La plupart des pilotes reconnaissent leur matériel à une liste d'identités :
 * chaînes `compatible` du Device Tree, ou couples constructeur-modèle PCI.
 * `MatchCompatible` et `MatchPci` écrivent la boucle une fois pour toutes —
 * c'est ce que font `of_device_id` et `pci_device_id` dans Linux.
 */

#include <concepts>
#include <cstdint>
#include <type_traits>

#include "dev/class.hpp"
#include "dev/device.hpp"
#include "dev/error.hpp"
#include "lib/box.hpp"
#include "lib/span.hpp"

namespace aura::kernel::dev {

    /**
     * @brief Force d'une correspondance.
     *
     * Un pilote qui reconnaît un identifiant constructeur-modèle est plus
     * spécifique qu'un pilote qui se contente de la classe du périphérique.
     * Le gestionnaire consulte ce rang avant de lier : un pilote générique
     * enregistré avant le pilote spécifique ne peut donc pas lui voler le
     * matériel.
     */
    enum class MatchRank : std::uint8_t {
        None     = 0, ///< Aucune correspondance.
        Class    = 1, ///< Correspondance par fonction (`DeviceClass`).
        Specific = 2, ///< Correspondance par identité : compatible ou PCI.
    };

    class Driver {
    public:
        constexpr Driver() = default;

        Driver(const Driver&)            = delete;
        Driver& operator=(const Driver&) = delete;

        virtual ~Driver() = default;

        /// Nom du pilote, pour les diagnostics.
        [[nodiscard]] virtual const char* Name() const = 0;

        /**
         * @brief Ce pilote reconnaît-il ce périphérique ?
         *
         * Sans effet de bord, et sans accès au matériel : l'identité portée par
         * le `Device` doit suffire. Un pilote qui aurait besoin de sonder les
         * registres pour se décider le fait dans `Bind`, et rend
         * `NotSupported` s'il s'est trompé.
         */
        [[nodiscard]] virtual bool Match(const Device& device) const = 0;

        /**
         * @brief Force de la correspondance, si `Match` a répondu vrai.
         *
         * Par défaut, un pilote est spécifique. Un pilote de classe — « le
         * premier disque », « n'importe quel flux » — rend `Class` pour être
         * essayé après les pilotes qui connaissent le modèle exact.
         *
         * Le gestionnaire ne l'appelle jamais sur un pilote dont `Match` a
         * répondu faux.
         */
        [[nodiscard]] virtual MatchRank Rank(const Device& /*device*/) const {
            return MatchRank::Specific;
        }

        /**
         * @brief Se saisit du périphérique.
         *
         * Appelé **sans** le verrou du gestionnaire : un pilote peut y déclarer
         * de nouveaux périphériques (un contrôleur de bus révèle ses enfants) ou
         * publier des nœuds dans `/dev`.
         *
         * @returns `ProbeDeferred` si une dépendance manque — le gestionnaire
         *          réessaiera. Toute autre erreur laisse le périphérique libre
         *          pour un autre pilote.
         */
        [[nodiscard]] virtual DeviceStatus Bind(Device& device) = 0;

        /**
         * @brief Rend le périphérique.
         *
         * Le pilote retire ce qu'il a publié et libère son état. Au retour, plus
         * rien ne doit désigner le périphérique de son côté.
         */
        virtual void Unbind(Device& /*device*/) {}

        /**
         * @brief Fonction assurée par ce pilote.
         *
         * Sert au classement et aux requêtes « le premier disque », sans
         * connaître le nom du pilote. Un pilote qui ne se prononce pas reste
         * `Generic` ; ce n'est pas une erreur.
         */
        [[nodiscard]] virtual DeviceClass Class() const {
            return DeviceClass::Generic;
        }

        /**
         * @brief Met le matériel en veille.
         *
         * Appelé par la politique d'alimentation, jamais par le gestionnaire de
         * bus. Le pilote doit laisser le périphérique dans un état où `Resume`
         * peut le reprendre ; un pilote qui ne sait pas faire rend
         * `NotSupported` plutôt que de faire semblant.
         */
        [[nodiscard]] virtual DeviceStatus Suspend(Device& /*device*/) { return {}; }

        /// Réveille le matériel après `Suspend`.
        [[nodiscard]] virtual DeviceStatus Resume(Device& /*device*/) { return {}; }

        /**
         * @brief Prépare une extinction ou un redémarrage.
         *
         * N'est pas `Unbind` : le périphérique reste lié, mais le pilote range
         * ce qui doit l'être — caches d'écriture, files DMA — avant que
         * l'alimentation ne disparaisse.
         */
        virtual void Shutdown(Device& /*device*/) {}
    };

    /**
     * @brief Base d'un pilote qui reconnaît une fonction, pas un modèle.
     *
     * Un pilote de classe est volontairement moins prioritaire qu'un pilote
     * qui connaît un identifiant constructeur-modèle. Il sert de repli :
     * « le premier disque dont personne ne s'occupe », « n'importe quel flux ».
     * Le dériver ne dispense pas d'écrire `Bind` et `Unbind` : la classe ne
     * sait pas comment parler au matériel.
     */
    class ClassDriver : public Driver {
    public:
        [[nodiscard]] const char* Name() const override { return m_name; }
        [[nodiscard]] DeviceClass Class() const override { return m_class; }

        [[nodiscard]] bool Match(const Device& device) const override {
            return device.Class() == m_class;
        }

        [[nodiscard]] MatchRank Rank(const Device& /*device*/) const override {
            return MatchRank::Class;
        }

    protected:
        constexpr ClassDriver(DeviceClass device_class, const char* name)
            : m_name(name), m_class(device_class) {}

    private:
        const char* m_name;
        DeviceClass m_class;
    };

    /// Joker d'une table PCI : n'importe quelle valeur convient.
    inline constexpr std::uint16_t PCI_ANY = 0xFFFF;

    /**
     * @brief Une ligne de table d'appariement PCI.
     *
     * Chaque champ est soit une valeur exacte, soit `PCI_ANY`. Les classes sont
     * sur seize bits pour que le joker ne se confonde avec aucune classe réelle.
     */
    struct PciMatch {
        std::uint16_t vendor     = PCI_ANY;
        std::uint16_t device     = PCI_ANY;
        std::uint16_t class_code = PCI_ANY;
        std::uint16_t subclass   = PCI_ANY;

        [[nodiscard]] bool Matches(const PciIdentity& identity) const;
    };

    /// Le périphérique est-il compatible avec l'une des chaînes de la table ?
    [[nodiscard]] bool MatchCompatible(const Device& device,
                                       lib::Span<const char* const> table);

    /// Le périphérique PCI répond-il à l'une des lignes de la table ?
    [[nodiscard]] bool MatchPci(const Device& device, lib::Span<const PciMatch> table);

    // ========================================================================
    // LE MOTIF COMMUN À TOUS LES PILOTES
    // ========================================================================
    //
    // Un pilote n'écrit pas `Bind` ni `Unbind`. Il écrit une **instance** —
    // l'état propre à un périphérique lié — et `InstanceDriver<Instance>`
    // fait le reste :
    //
    //   class MonPeripherique final : public DriverInstance {
    //   public:
    //       static constexpr const char*       NAME         = "mon-pilote";
    //       static constexpr const char* const COMPATIBLE[] = {"fabricant,modele"};
    //       // ou : static constexpr PciMatch PCI_IDS[] = {{0x1AF4, 0x1001}};
    //
    //       static DeviceResult<lib::Box<MonPeripherique>> Create(Device& device);
    //       ~MonPeripherique() override;   // rend tout ce que Create a pris
    //   };
    //   using MonPilote = InstanceDriver<MonPeripherique>;
    //
    // Liaison = construction, détachement = destruction. Ce que l'instance
    // possède — nœuds `/dev`, trames, projections MMIO, périphériques
    // enfants — est rendu par les destructeurs de ses membres, dans l'ordre
    // inverse de leur acquisition. Il n'existe donc aucun chemin où un pilote
    // se détache en oubliant quelque chose.

    /**
     * @brief Base de l'état propre à un périphérique lié.
     *
     * Rien d'autre qu'un destructeur virtuel et l'interdiction de copier :
     * une instance désigne un matériel, et deux copies se le disputeraient.
     */
    class DriverInstance {
    public:
        DriverInstance()                                 = default;
        DriverInstance(const DriverInstance&)            = delete;
        DriverInstance& operator=(const DriverInstance&) = delete;

        virtual ~DriverInstance() = default;
    };

    template <typename T>
    concept HasCompatibleTable = requires {
        { lib::Span<const char* const>{T::COMPATIBLE} };
    };

    template <typename T>
    concept HasPciTable = requires {
        { lib::Span<const PciMatch>{T::PCI_IDS} };
    };

    /// L'instance déclare la fonction qu'elle assure.
    template <typename T>
    concept HasDeviceClass = requires {
        { T::CLASS } -> std::convertible_to<DeviceClass>;
    };

    /**
     * @brief Ce qu'une instance doit fournir pour qu'un pilote en soit tiré.
     *
     * Vérifié à la compilation : un pilote qui s'écarterait du motif ne
     * compile pas, plutôt que de se comporter autrement à l'exécution.
     */
    template <typename T>
    concept DriverInstanceType =
        std::derived_from<T, DriverInstance> &&
        (HasCompatibleTable<T> || HasPciTable<T>) &&
        requires(Device& device) {
            { T::NAME } -> std::convertible_to<const char*>;
            { T::Create(device) } -> std::same_as<DeviceResult<lib::Box<T>>>;
        };

    /**
     * @brief Le pilote tiré d'une instance : la plomberie, écrite une fois.
     *
     * - `Match` consulte la table de l'instance, `compatible` ou PCI.
     * - `Bind` appelle `Instance::Create`, et range l'instance dans l'état
     *   privé du périphérique.
     * - `Unbind` la reprend et la détruit.
     */
    template <DriverInstanceType Instance>
    class InstanceDriver final : public Driver {
    public:
        [[nodiscard]] const char* Name() const override { return Instance::NAME; }

        [[nodiscard]] DeviceClass Class() const override {
            if constexpr (HasDeviceClass<Instance>) {
                return Instance::CLASS;
            } else {
                return DeviceClass::Generic;
            }
        }

        [[nodiscard]] bool Match(const Device& device) const override {
            if constexpr (HasCompatibleTable<Instance>) {
                if (MatchCompatible(device, Instance::COMPATIBLE)) {
                    return true;
                }
            }
            if constexpr (HasPciTable<Instance>) {
                if (MatchPci(device, Instance::PCI_IDS)) {
                    return true;
                }
            }
            return false;
        }

        [[nodiscard]] DeviceStatus Bind(Device& device) override {
            auto created = Instance::Create(device);
            if (created.IsError()) {
                // L'instance à moitié prête, s'il y en a eu une, a déjà été
                // détruite par son `Box` : rien à défaire ici.
                return lib::Err(created.Error());
            }
            device.SetDriverData(created.Value().Leak());
            return {};
        }

        void Unbind(Device& device) override {
            auto* instance = static_cast<Instance*>(device.DriverData());
            // Reprise puis sortie de portée : le destructeur rend tout.
            (void)lib::Box<Instance>::Adopt(instance);
        }

        /// L'instance liée à un périphérique que ce pilote sert.
        [[nodiscard]] static Instance& InstanceOf(Device& device) {
            KERNEL_REQUIRE(device.DriverData() != nullptr, "InstanceDriver : périphérique non lié");
            return *static_cast<Instance*>(device.DriverData());
        }
    };

} // namespace aura::kernel::dev
