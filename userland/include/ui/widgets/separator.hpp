#pragma once

/**
 * @file separator.hpp
 * @brief Widget `SeparatorWidget`.
 */

#include "ui/widgets/base.hpp"

namespace aura::ui {

    /// Ligne horizontale de separation, epaisseur 1 px par defaut.
    class SeparatorWidget : public Widget {
    public:
        SeparatorWidget() {
            m_style.preferred_height = 1;
            m_style.min_height = 1;
        }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override {
            if (!m_visible) return;
            canvas.FillRect(m_bounds, theme.palette.border);
        }
        [[nodiscard]] gfx::Size<std::int32_t> Measure(
            gfx::Size<std::int32_t> available) const override {
            return gfx::Size<std::int32_t>{available.width, 1};
        }
        class Builder : public ::aura::ui::Builder {
        public:
            Builder(SeparatorWidget& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme) {}
        };
    };

} /* namespace aura::ui */
