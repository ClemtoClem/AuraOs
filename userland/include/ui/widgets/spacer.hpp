#pragma once

/**
 * @file spacer.hpp
 * @brief Widget `SpacerWidget`.
 */

#include "ui/widgets/base.hpp"

namespace aura::ui {

    class SpacerWidget : public Widget {
    public:
        void Draw(gfx::Canvas&, const Theme&) override {}
        /// Un espace n'a pas de taille propre : seul `Grow` lui en donne.
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t>) const override {
            return gfx::Size<std::int32_t>{0, 0};
        }
        class Builder : public ::aura::ui::Builder {
        public:
            Builder(SpacerWidget& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme) {}
        };
    };

} /* namespace aura::ui */
