#pragma once

/**
 * @file icon_button.hpp
 * @brief Widget `IconButton`.
 */

#include "ui/widgets/base.hpp"
#include "ui/widgets/button.hpp"

namespace aura::ui {

    class IconButton : public Button {
    public:
        using Icon = Glyph;
        void SetIcon(Icon icon) { m_icon = icon; }
        [[nodiscard]] Icon GetIcon() const { return m_icon; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;

        AURA_DEFAULT_WIDGET_BUILDER(IconButton);
    private:
        Icon m_icon = Icon::None;
    };

} /* namespace aura::ui */
