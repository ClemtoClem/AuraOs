#pragma once

/**
 * @file draw.hpp
 * @brief Aides de dessin internes partagees par les implementations de
 *        widgets. Non installe : reserve a src/ui/widgets/.
 */

#include "ui/widgets.hpp"

namespace aura::ui::detail {


    inline void TextIn(gfx::Canvas& canvas, gfx::Rect<std::int32_t> bounds, aura::kernel::lib::StringView text,
                gfx::Color color, Alignment align = Alignment::Start,
                std::int32_t scale = 1) {
        if (text.Empty()) {
            return;
        }
        const std::int32_t width = gfx::Canvas::TextWidth(text, scale);
        std::int32_t x = bounds.x;
        if (align == Alignment::Center) {
            x = bounds.x + (bounds.width - width) / 2;
        } else if (align == Alignment::End) {
            x = bounds.Right() - width;
        }
        const std::int32_t height = gfx::Canvas::LineHeight(scale);
        const std::int32_t y = bounds.y + (bounds.height - height) / 2;
        canvas.DrawTextClipped(bounds, x, y, text, color, scale);
    }

    inline void Circle(gfx::Canvas& canvas, gfx::Point<std::int32_t> center, std::int32_t radius,
                gfx::Color color, bool filled) {
        if (radius <= 0) return;
        if (filled) {
            canvas.FillCircle(center, radius, color);
        } else {
            canvas.DrawCircle(center, radius, color);
        }
    }

    inline void DrawIcon(gfx::Canvas& canvas, Glyph icon, gfx::Rect<std::int32_t> box,
                  gfx::Color color) {
        icons::Draw(canvas, icon, box, color);
    }


} /* namespace aura::ui::detail */
