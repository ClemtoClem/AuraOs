#pragma once

/**
 * @file icon.hpp
 * @brief Widget `Icon`.
 */

#include "ui/widgets/base.hpp"

namespace aura::ui {

    class Icon : public Widget {
    public:
        using Glyph = ::aura::ui::Glyph;
        void SetGlyph(Glyph glyph) { m_glyph = glyph; }
        void SetColor(gfx::Color color) { m_color = color; m_has_color = true; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;

        AURA_DEFAULT_WIDGET_BUILDER(Icon);
    private:
        Glyph m_glyph = Glyph::None;
        gfx::Color m_color{};
        bool m_has_color = false;
    };

} /* namespace aura::ui */
