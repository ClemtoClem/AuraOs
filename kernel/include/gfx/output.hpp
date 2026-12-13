#pragma once

/**
 * @file output.hpp
 * @brief Sorties d'affichage : connecteurs, modes, EDID et configuration.
 *
 * ## Le modele
 * Comme KMS (Linux), le noyau decrit des **sorties** (connecteurs physiques
 * ou virtuels) nommees par type et numero — `HDMI-A-1`, `DP-1`, `eDP-1`,
 * `VGA-1`, `Virtual-1` — chacune connectee ou non, avec la liste des modes
 * que l'ecran accepte (lue dans son EDID quand il en fournit un).
 *
 * Le noyau n'applique aucune politique : il expose les sorties et applique la
 * configuration que le serveur d'affichage du userland lui transmet (mode de
 * chaque sortie, position dans la surface commune, rotation, region de
 * l'image logique a y afficher). Choisir la resolution preferee, placer les
 * ecrans en etendu ou en miroir, designer l'ecran principal, fixer l'echelle :
 * tout cela se decide en userland (`service/display_config.hpp`).
 *
 * ## Pilotes
 * Un pilote de controleur (virtio-gpu, VGA Bochs...) enregistre un
 * `OutputController`. Le registre attribue les noms et compte les generations :
 * un branchement, un debranchement ou une fenetre hote redimensionnee change
 * la generation, que le serveur d'affichage surveille pour se reconfigurer.
 */

#include <cstddef>
#include <cstdint>

namespace aura::kernel::gfx {

    /// Type de connecteur. Les noms suivent ceux de DRM/KMS.
    enum class ConnectorType : std::uint8_t {
        Unknown = 0,
        VGA,
        DVI,
        HDMIA,        ///< HDMI standard (type A).
        HDMIC,        ///< Mini-HDMI (type C).
        HDMID,        ///< Micro-HDMI (type D).
        DisplayPort,
        MiniDisplayPort,
        EmbeddedDisplayPort,
        UsbC,         ///< DisplayPort Alt Mode / Thunderbolt sur USB-C.
        Virtual,      ///< Sortie d'un GPU virtuel (virtio-gpu, DRM virtuel).
    };

    /// Prefixe du nom de sortie (`HDMI-A`, `DP`, `eDP`...).
    [[nodiscard]] const char* ConnectorPrefix(ConnectorType type);
    /// Libelle lisible (`HDMI standard`, `DisplayPort (USB-C)`...).
    [[nodiscard]] const char* ConnectorLabel(ConnectorType type);

    /// Orientation appliquee a une sortie (sens horaire).
    enum class Rotation : std::uint8_t { Normal = 0, Right = 1, Inverted = 2, Left = 3 };

    struct VideoMode {
        std::uint16_t width = 0;
        std::uint16_t height = 0;
        std::uint16_t refresh = 0;  ///< Centiemes de hertz : 6000 = 60,00 Hz.
        bool preferred = false;

        [[nodiscard]] constexpr bool operator==(const VideoMode& other) const {
            return width == other.width && height == other.height && refresh == other.refresh;
        }
    };

    inline constexpr std::size_t MAX_MODES = 24;
    inline constexpr std::size_t MAX_OUTPUTS = 8;

    /// Ce qu'un EDID dit de l'ecran.
    struct EdidInfo {
        bool valid = false;
        char vendor[4]{};          ///< Code PNP du fabricant (« DEL », « SAM », « RHT »).
        char monitor[14]{};        ///< Nom du moniteur, s'il est declare.
        std::uint16_t product = 0;
        std::uint16_t width_mm = 0;
        std::uint16_t height_mm = 0;
        bool digital = false;
        bool hdmi = false;         ///< Bloc fournisseur HDMI present (recepteur HDMI).
        VideoMode modes[MAX_MODES]{};
        std::size_t mode_count = 0;
    };

    /// Analyse un EDID (128 octets + extensions CEA-861). Les modes sont
    /// dedoublonnes ; le premier descripteur detaille est le mode prefere.
    [[nodiscard]] EdidInfo ParseEdid(const std::uint8_t* data, std::size_t size);

    /// Etat d'une sortie, tel que le pilote le connait.
    struct OutputInfo {
        char name[16]{};
        ConnectorType type = ConnectorType::Unknown;
        bool connected = false;
        bool enabled = false;
        Rotation rotation = Rotation::Normal;
        VideoMode current{};
        std::int32_t x = 0;              ///< Position dans la surface commune.
        std::int32_t y = 0;
        EdidInfo edid{};                 ///< Modes et identite de l'ecran.
    };

    /// Configuration demandee pour une sortie. `source_*` designe la region de
    /// l'image logique composee par le userland a y afficher ; elle est mise a
    /// l'echelle et tournee vers le mode de la sortie.
    struct OutputRequest {
        std::uint8_t output = 0;
        bool enabled = false;
        VideoMode mode{};
        std::int32_t x = 0;
        std::int32_t y = 0;
        Rotation rotation = Rotation::Normal;
        std::int32_t source_x = 0;
        std::int32_t source_y = 0;
        std::int32_t source_width = 0;
        std::int32_t source_height = 0;
    };

    struct DisplayConfiguration {
        std::uint8_t count = 0;
        OutputRequest outputs[MAX_OUTPUTS]{};
    };

    /// Controleur d'affichage : un pilote, une ou plusieurs sorties.
    class OutputController {
    public:
        virtual ~OutputController() = default;
        [[nodiscard]] virtual std::size_t OutputCount() const = 0;
        [[nodiscard]] virtual ConnectorType Type(std::size_t index) const = 0;
        /// Remplit l'etat de la sortie (sans le nom, attribue par le registre).
        virtual void Describe(std::size_t index, OutputInfo& info) = 0;
        /// Applique les demandes qui concernent ce controleur (indices locaux).
        [[nodiscard]] virtual bool Configure(const OutputRequest* requests, std::size_t count) = 0;
    };

    /// Registre des sorties de toutes les cartes.
    bool RegisterController(OutputController& controller);
    void UnregisterController(OutputController& controller);
    /// Signale un changement (branchement, nouvelle taille preferee).
    void OutputsChanged();
    [[nodiscard]] std::uint32_t OutputGeneration();
    [[nodiscard]] std::size_t OutputCount();
    /// Etat de la sortie `index` (numerotation globale), nom compris.
    [[nodiscard]] bool OutputAt(std::size_t index, OutputInfo& info);
    /// Applique une configuration (indices globaux).
    [[nodiscard]] bool ConfigureOutputs(const DisplayConfiguration& configuration);

} /* namespace aura::kernel::gfx */
