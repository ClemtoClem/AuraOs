#pragma once

/**
 * @file theme.hpp
 * @brief Metriques et palette partagees par les widgets.
 *
 * Le theme est une valeur, pas un singleton : les tests peuvent en construire
 * un clair, un sombre ou un theme a contraste eleve sans muter l'interface.
 */

#include "lib/text.hpp"
#include "gfx/color.hpp"

namespace aura::ui {

    struct Theme {
        gfx::Palette palette{};

        std::int32_t radius = 8;
        std::int32_t padding = 12;
        std::int32_t gap = 8;
        std::int32_t title_height = 32;
        std::int32_t topbar_height = 34;
        std::int32_t taskbar_height = 48;
        std::int32_t control_height = 30;
        std::int32_t font_scale = 1;

        [[nodiscard]] static Theme Dark() { return Theme{}; }

        [[nodiscard]] static Theme Named(aura::kernel::lib::StringView name) {
            return name == aura::kernel::lib::StringView{"light"} ? Light() : Dark();
        }

        [[nodiscard]] static Theme Light() {
            Theme theme{};
            theme.palette.background = gfx::Color::Rgb(0xF4F6FA);
            theme.palette.background_alt = gfx::Color::Rgb(0xE8ECF3);
            theme.palette.surface = gfx::Color::Rgb(0xFFFFFF);
            theme.palette.surface_alt = gfx::Color::Rgb(0xF1F4F8);
            theme.palette.surface_hover = gfx::Color::Rgb(0xE4EAF3);
            theme.palette.border = gfx::Color::Rgb(0xC8D1DE);
            theme.palette.text = gfx::Color::Rgb(0x17202C);
            theme.palette.text_dim = gfx::Color::Rgb(0x5C697A);
            theme.palette.selection = gfx::Color::Rgb(0xD7E7FF);
            theme.palette.shadow = gfx::Color::Rgba(20, 30, 45, 60);
            return theme;
        }
    };

} /* namespace aura::ui */
