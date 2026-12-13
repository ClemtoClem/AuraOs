#pragma once

/**
 * @file device.hpp
 * @brief Un périphérique détecté : son identité et ses ressources brutes.
 *
 * ## Il décrit, il ne fait rien
 * Un `Device` ne sait ni lire ni écrire : il dit **où** est le matériel (plages
 * MMIO, ports, lignes d'interruption) et **ce qu'il est** (chaîne `compatible`
 * du Device Tree, identifiants PCI). Ce qu'on en fait appartient au pilote qui
 * s'en saisit, et aux interfaces qu'il implémente — `BlockDevice`,
 * `CharDevice` — quand elles ont un sens pour ce matériel.
 *
 * ## Objet plat, sans allocation
 * Même choix que `PciDevice` : les noms et la liste `compatible` sont
 * **copiés** dans l'objet. Un bus ne peut pas garantir que la chaîne qu'il a lue
 * survivra — un blob Device Tree peut être relogé, une table ACPI récupérée —
 * et une vue sur elle serait un pointeur pendant différé.
 *
 * ## Propriété
 * Les périphériques appartiennent au `DriverManager`, qui les range dans un
 * tableau fixe : leur adresse est stable pour toute leur vie, et un pilote peut
 * la retenir.
 */

#include <cstddef>
#include <cstdint>

#include "dev/class.hpp"
#include "dev/error.hpp"
#include "lib/option.hpp"
#include "lib/span.hpp"
#include "lib/string.hpp"

namespace aura::kernel::dev {

    class Driver;
    class DriverManager;

    /// Longueur maximale d'un nom de périphérique, zéro final exclu.
    inline constexpr std::size_t MAX_DEVICE_NAME = 47;

    /// Taille maximale de la liste `compatible`, zéros intermédiaires compris.
    inline constexpr std::size_t MAX_COMPATIBLE = 95;

    /// Ressources (plages et lignes) retenues par périphérique.
    inline constexpr std::size_t MAX_RESOURCES = 8;

    /// Mots du spécificateur d'interruption Device Tree retenus.
    inline constexpr std::size_t MAX_INTERRUPT_CELLS = 8;

    /// Protocole par lequel un périphérique a été trouvé.
    enum class BusKind : std::uint8_t {
        Root,      ///< Racine d'un bus : le bus lui-même, parent de ce qu'il déclare.
        Virtual,   ///< Périphérique logiciel : `null`, disque en RAM.
        Platform,  ///< Déclaré par le firmware : Device Tree ou ACPI.
        Pci,       ///< Énuméré sur le bus PCI.
        Virtio,    ///< Déclaré par un transport virtio (MMIO ou PCI).
    };

    const char* Describe(BusKind kind);

    enum class ResourceKind : std::uint8_t {
        None,
        Memory,     ///< Plage MMIO, en adresses physiques.
        Port,       ///< Plage de ports d'entrée-sortie (x86 seulement).
        Interrupt,  ///< Ligne d'interruption déjà traduite en numéro global.
    };

    const char* Describe(ResourceKind kind);

    struct Resource {
        ResourceKind  kind   = ResourceKind::None;
        std::uint64_t base   = 0;
        std::uint64_t length = 0;

        [[nodiscard]] constexpr bool IsValid() const { return kind != ResourceKind::None; }
    };

    /// Identité d'une fonction PCI, copiée de l'espace de configuration.
    struct PciIdentity {
        std::uint16_t vendor           = 0;
        std::uint16_t device           = 0;
        std::uint16_t subsystem_vendor = 0;
        std::uint16_t subsystem        = 0;
        std::uint8_t  class_code       = 0;
        std::uint8_t  subclass         = 0;
        std::uint8_t  prog_interface   = 0;
        std::uint8_t  revision         = 0;
    };

    /**
     * @brief Spécificateur d'interruption tel que le Device Tree le donne.
     *
     * **Brut, non interprété.** Son format appartient au contrôleur
     * d'interruptions parent : trois mots pour un GIC (type, numéro, drapeaux),
     * un seul pour un PLIC. Le traduire en numéro global est le travail d'un
     * domaine d'interruptions, que le noyau n'a pas encore ; deviner le format
     * ici donnerait un numéro faux à tous les périphériques d'un autre
     * contrôleur.
     */
    struct InterruptSpecifier {
        std::uint32_t cells[MAX_INTERRUPT_CELLS]{};
        std::size_t   count = 0;
    };

    /// Cycle de vie d'un périphérique vis-à-vis des pilotes.
    enum class DeviceState : std::uint8_t {
        Unbound,   ///< Aucun pilote ne s'en est saisi.
        Probing,   ///< Un pilote est en train de s'en saisir, sur un cœur quelconque.
        Bound,     ///< Un pilote s'en occupe.
        Deferred,  ///< Un pilote l'a reconnu mais attend une dépendance.
    };

    const char* Describe(DeviceState state);

    /**
     * @brief Ce qu'un bus remplit pour déclarer un périphérique.
     *
     * Distinct de `Device` : le bus ne décide ni de l'état, ni du pilote, ni de
     * l'emplacement. Tout ce qu'il peut écrire est ici, rien de plus.
     */
    struct DeviceDescription {
        lib::StringView name{};
        BusKind         bus    = BusKind::Virtual;
        class Device*   parent = nullptr;

        /// Fonction du périphérique, quand le bus la connaît déjà.
        DeviceClass device_class = DeviceClass::Generic;

        /**
         * @brief Liste `compatible`, au format du Device Tree.
         *
         * Des chaînes terminées par un zéro, mises bout à bout, **de la plus
         * spécifique à la plus générique** : `"arm,pl011\0arm,primecell\0"`.
         * Un pilote générique reconnaît ainsi un matériel dont il ignore le
         * modèle exact.
         *
         * @note Les pilotes sont essayés dans leur ordre d'enregistrement,
         *       pas dans celui de la liste : un pilote spécifique n'a priorité
         *       que s'il est enregistré avant le générique. Classer les
         *       correspondances viendra avec le premier couple qui l'exige.
         */
        lib::StringView compatible{};

        Resource           resources[MAX_RESOURCES]{};
        std::size_t        resource_count = 0;
        InterruptSpecifier interrupts{};
        PciIdentity        pci{};

        /// Objet propre au bus (`const pci::PciDevice*` pour PCI), jamais possédé.
        const void* bus_data = nullptr;

        /// Ajoute une ressource. @returns `NoSpace` au-delà de `MAX_RESOURCES`.
        DeviceStatus AddResource(Resource resource);
    };

    class Device {
    public:
        constexpr Device() = default;

        Device(const Device&)            = delete;
        Device& operator=(const Device&) = delete;

        // --- Identité ---

        [[nodiscard]] lib::StringView Name() const { return {m_name, m_name_length}; }
        [[nodiscard]] const char*     NameCStr() const { return m_name; }
        [[nodiscard]] BusKind         Bus() const { return m_bus; }
        [[nodiscard]] Device*         Parent() const { return m_parent; }

        /**
         * @brief Fonction du périphérique.
         *
         * La valeur déclarée par le bus prime ; à défaut, celle du pilote lié.
         * Un périphérique libre et non classé rend `Generic`.
         */
        [[nodiscard]] DeviceClass Class() const;

        /**
         * @brief Le périphérique se déclare-t-il compatible avec `entry` ?
         *
         * Compare à **chacune** des chaînes de la liste, pas seulement à la
         * première : c'est ce qui permet au pilote générique `arm,primecell`
         * de reconnaître un `arm,pl011`.
         */
        [[nodiscard]] bool IsCompatible(lib::StringView entry) const;

        /// Chaîne `compatible` numéro `index`, ou `NONE` au-delà de la dernière.
        [[nodiscard]] lib::Option<lib::StringView> CompatibleAt(std::size_t index) const;

        /// Identité PCI. Exige un périphérique trouvé sur ce bus.
        [[nodiscard]] const PciIdentity& Pci() const;

        [[nodiscard]] const InterruptSpecifier& Interrupts() const { return m_interrupts; }

        [[nodiscard]] const void* BusData() const { return m_bus_data; }

        // --- Ressources ---

        [[nodiscard]] lib::Span<const Resource> Resources() const {
            return {m_resources, m_resource_count};
        }

        /// Ressource numéro `index` parmi celles de ce genre.
        [[nodiscard]] lib::Option<Resource> FindResource(ResourceKind kind,
                                                         std::size_t  index = 0) const;

        // --- Liaison ---

        [[nodiscard]] DeviceState State() const { return m_state; }
        [[nodiscard]] bool        IsBound() const { return m_state == DeviceState::Bound; }
        [[nodiscard]] Driver*     BoundDriver() const { return m_driver; }

        /**
         * @brief État privé du pilote lié — le `dev_get_drvdata` de Linux.
         *
         * Posé par le pilote dans `Bind`, effacé par le gestionnaire au
         * détachement. Le pilote reste propriétaire de ce qu'il désigne.
         */
        [[nodiscard]] void* DriverData() const { return m_driver_data; }
        void                SetDriverData(void* data) { m_driver_data = data; }

        /// Emplacement occupé dans la table du gestionnaire.
        [[nodiscard]] bool IsPresent() const { return m_present; }

    private:
        friend class DriverManager;

        /// Remplit l'emplacement depuis une description. Appelé par le gestionnaire seul.
        [[nodiscard]] DeviceStatus Assign(const DeviceDescription& description);

        /// Remet l'emplacement à vide.
        void Clear();

        char        m_name[MAX_DEVICE_NAME + 1]{};
        std::size_t m_name_length = 0;

        char        m_compatible[MAX_COMPATIBLE + 1]{};
        std::size_t m_compatible_length = 0;

        Resource           m_resources[MAX_RESOURCES]{};
        std::size_t        m_resource_count = 0;
        InterruptSpecifier m_interrupts{};
        PciIdentity        m_pci{};

        BusKind     m_bus         = BusKind::Virtual;
        DeviceClass m_class       = DeviceClass::Generic;
        Device*     m_parent      = nullptr;
        const void* m_bus_data    = nullptr;
        DeviceState m_state       = DeviceState::Unbound;
        Driver*     m_driver      = nullptr;
        void*       m_driver_data = nullptr;
        bool        m_present     = false;
    };

} // namespace aura::kernel::dev
