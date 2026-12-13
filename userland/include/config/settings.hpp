#pragma once

/**
 * @file settings.hpp
 * @brief Parametres systeme persistants dans /etc/aura/settings.json.
 *
 * Le format est le JSON plat de `FlatJson` : pas d'allocation, pas de valeurs
 * imbriquees.
 *
 * ## Un cache partage plutot qu'une relecture periodique
 * Tous les composants (compositeur, entree, applications) partagent le meme
 * espace d'adressage. `Current()` renvoie donc une copie d'un cache unique,
 * charge une fois depuis le disque ; `Apply()` l'ecrit, le persiste et
 * incremente `Generation()`. Un composant qui veut reagir a chaud compare
 * simplement deux entiers, au lieu de relire et d'analyser le fichier chaque
 * seconde comme le faisaient auparavant chaque service et chaque application.
 */

#include <cstdint>

#include "lib/text.hpp"

namespace aura::config {

    struct SystemSettings {
        /// Ancien reglage (avant `timezone`) : relu pour migrer, plus ecrit.
        bool utc = true;
        bool vsync = true;
        char keyboard[16] = "azerty";
        char language[8] = "fr";
        /// Fuseau horaire : zone (`Europe/Paris`) ou `UTC±HH:MM` (voir config/timezone.hpp).
        char timezone[40] = "UTC";
        char theme[16] = "dark";
        /// Style procedural (voir gfx/wallpaper.hpp) ou chemin d'un .bmp.
        char wallpaper[96] = "aurora";
        /// Disposition du bureau : `auto`, `desktop` ou `tablet`.
        char mode[12] = "auto";

        // --- Polices (voir gfx/font_system.hpp) ---
        /// Police de l'interface : `builtin`, nom d'une police embarquée ou de
        /// /etc/aura/fonts (`DejaVuSans.ttf`), ou chemin absolu.
        char font[96] = "builtin";
        /// Police du terminal et de l'éditeur, même syntaxe.
        char font_mono[96] = "builtin";
        /// Hauteur de ligne en pixels, 10 à 48 (16 : celle de la police 8x16).
        std::int32_t font_size = 16;

        // --- Serveur d'affichage (voir service/display_config.hpp) ---
        /// Sortie reglee : `auto`, `primary` ou un nom (`HDMI-A-1`, `Virtual-2`).
        char display_output[16] = "auto";
        /// `preferred` ou `LARGEURxHAUTEUR[@FREQUENCE]` (`1920x1080@60`).
        char display_mode[20] = "preferred";
        /// `auto` (selon la densite de l'ecran) ou un facteur (`1`, `1.25`, `2`).
        char display_scale[8] = "auto";
        /// `normal`, `right`, `inverted` ou `left`.
        char display_rotation[10] = "normal";
        /// `extend` (etendu), `mirror` (miroir) ou `single` (ecran principal seul).
        char display_layout[8] = "extend";
        /// Ecran principal : `auto` ou un nom de sortie.
        char display_primary[16] = "auto";
        /// Place de la sortie reglee par rapport a l'ecran principal :
        /// `right`, `left`, `above` ou `below`.
        char display_position[8] = "right";
    };

    inline constexpr const char* SETTINGS_PATH = "/etc/aura/settings.json";

    [[nodiscard]] bool LoadSettings(SystemSettings& settings,
                                    aura::kernel::lib::StringView path = SETTINGS_PATH);
    [[nodiscard]] bool SaveSettings(const SystemSettings& settings,
                                    aura::kernel::lib::StringView path = SETTINGS_PATH,
                                    aura::kernel::lib::Text* error = nullptr);

    /// Copie coherente des parametres courants (charges a la premiere demande).
    [[nodiscard]] SystemSettings Current();

    /// Compteur incremente a chaque changement applique. Jamais nul apres le
    /// premier chargement : 0 signifie « jamais lu » pour un observateur.
    [[nodiscard]] std::uint32_t Generation();

    /// Remplace les parametres courants, les persiste et notifie les
    /// observateurs. @returns `false` si l'ecriture disque a echoue ; le cache
    /// est tout de meme mis a jour pour la session.
    bool Apply(const SystemSettings& settings, aura::kernel::lib::Text* error = nullptr);

    /// Copie bornee d'une chaine dans un champ de `SystemSettings`.
    template <std::size_t Capacity>
    void Assign(char (&field)[Capacity], aura::kernel::lib::StringView value) {
        std::size_t length = value.Size() < Capacity - 1 ? value.Size() : Capacity - 1;
        for (std::size_t index = 0; index < length; ++index) {
            field[index] = value[index];
        }
        field[length] = '\0';
    }

} /* namespace aura::config */
