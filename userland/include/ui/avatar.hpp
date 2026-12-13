#pragma once

/**
 * @file avatar.hpp
 * @brief Avatar d'un compte : pastille de couleur avec initiale, ou image.
 *
 * Les images importees vivent dans `/etc/aura/avatars/<nom>.bmp` (96x96,
 * persistantes) ; elles sont gardees en cache et relues quand les comptes
 * changent (`security::Generation`).
 */

#include <cstddef>

#include "gfx/canvas.hpp"
#include "security/accounts.hpp"

namespace aura::ui::avatar {

    inline constexpr std::size_t PRESET_COUNT = 8;

    [[nodiscard]] gfx::Color PresetColor(std::size_t index);

    /// Pastille `presetN` avec l'initiale de `label`.
    void DrawPreset(gfx::Canvas& canvas, gfx::Rect<std::int32_t> box, std::size_t index,
                    aura::kernel::lib::StringView label);

    /// Avatar du compte, inscrit dans le disque de `box`.
    void Draw(gfx::Canvas& canvas, gfx::Rect<std::int32_t> box,
              const security::AccountInfo& account);

} /* namespace aura::ui::avatar */
