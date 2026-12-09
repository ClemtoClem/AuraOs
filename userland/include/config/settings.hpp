#pragma once

/**
 * @file settings.hpp
 * @brief Parametres systeme persistants dans /etc/aura/settings.json.
 *
 * Le format est le JSON plat de `FlatJson` : pas d'allocation, pas de valeurs
 * imbriquees. Les composants qui doivent reagir a chaud (compositeur, entree)
 * relisent ce fichier a intervalle court ; l'application Parametres l'ecrit.
 */

#include "core/text.hpp"

namespace aura::config {

    struct SystemSettings {
        bool utc = true;
        bool vsync = true;
        char keyboard[16] = "azerty";
        char language[8] = "fr";
        char theme[16] = "dark";
    };

    inline constexpr const char* SETTINGS_PATH = "/etc/aura/settings.json";

    [[nodiscard]] bool LoadSettings(SystemSettings& settings,
                                    core::StringView path = SETTINGS_PATH);
    [[nodiscard]] bool SaveSettings(const SystemSettings& settings,
                                    core::StringView path = SETTINGS_PATH,
                                    core::Text* error = nullptr);

} /* namespace aura::config */
