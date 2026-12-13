#include "ui/icons.hpp"

#include "ui/theme.hpp"

namespace aura::ui::icons {

namespace {

    using Point = gfx::Point<std::int32_t>;
    using Rect = gfx::Rect<std::int32_t>;

    struct AppStyle {
        const char* id;
        gfx::Color top;
        gfx::Color bottom;
        Glyph glyph;
    };

    // Une teinte par application : le dock reste lisible d'un coup d'oeil.
    constexpr AppStyle APP_STYLES[] = {
        {"terminal", gfx::Color::Rgb(0x3A4150), gfx::Color::Rgb(0x161A22), Glyph::Terminal},
        {"explorer", gfx::Color::Rgb(0xFFC857), gfx::Color::Rgb(0xF08C1A), Glyph::Folder},
        {"editor", gfx::Color::Rgb(0x5AA8FF), gfx::Color::Rgb(0x2563EB), Glyph::Edit},
        {"calculator", gfx::Color::Rgb(0x3EDBA0), gfx::Color::Rgb(0x0E9F6E), Glyph::Calculator},
        {"monitor", gfx::Color::Rgb(0xFF7A7A), gfx::Color::Rgb(0xD62F4B), Glyph::Chart},
        {"media", gfx::Color::Rgb(0xC98BFF), gfx::Color::Rgb(0x7C3AED), Glyph::Play},
        {"settings", gfx::Color::Rgb(0x9AA8BC), gfx::Color::Rgb(0x4B5768), Glyph::Gear},
    };

    [[nodiscard]] const AppStyle* StyleOf(aura::kernel::lib::StringView id) {
        for (const AppStyle& style : APP_STYLES) {
            if (id == aura::kernel::lib::StringView{style.id}) return &style;
        }
        return nullptr;
    }

    void Chevron(gfx::Canvas& canvas, Point center, std::int32_t size, std::int32_t dx,
                 std::int32_t dy, gfx::Color color, std::int32_t stroke) {
        // Pointe en (center + d*size/2), branches perpendiculaires.
        const Point tip{center.x + dx * size / 4, center.y + dy * size / 4};
        const Point a{tip.x - dx * size / 2 - dy * size / 2, tip.y - dy * size / 2 - dx * size / 2};
        const Point b{tip.x - dx * size / 2 + dy * size / 2, tip.y - dy * size / 2 + dx * size / 2};
        canvas.DrawLine(a, tip, color, stroke);
        canvas.DrawLine(b, tip, color, stroke);
    }

    void Triangle(gfx::Canvas& canvas, Point center, std::int32_t size, bool right,
                  gfx::Color color) {
        // Triangle plein pointant a droite (ou a gauche), lignes horizontales.
        for (std::int32_t row = 0; row <= size; ++row) {
            const std::int32_t distance = row <= size / 2 ? row : size - row;
            const std::int32_t length = (distance * 2 * size) / (size > 0 ? size : 1) / 2 + 1;
            const std::int32_t y = center.y - size / 2 + row;
            const std::int32_t base = center.x - size / 3;
            if (right) {
                canvas.FillRect(Rect{base, y, length, 1}, color);
            } else {
                canvas.FillRect(Rect{center.x + size / 3 - length, y, length, 1}, color);
            }
        }
    }

} /* namespace */

void Draw(gfx::Canvas& canvas, Glyph glyph, Rect box, gfx::Color color) {
    const std::int32_t cx = box.x + box.width / 2;
    const std::int32_t cy = box.y + box.height / 2;
    const std::int32_t s = box.width < box.height ? box.width : box.height;
    const std::int32_t size = s / 2;
    const std::int32_t stroke = s >= 28 ? 2 : (s >= 14 ? 2 : 1);
    const Point center{cx, cy};
    switch (glyph) {
    case Glyph::Back:
        canvas.DrawLine({cx + size / 2, cy}, {cx - size / 2, cy}, color, stroke);
        Chevron(canvas, {cx - size / 4, cy}, size, -1, 0, color, stroke);
        break;
    case Glyph::Close:
        canvas.DrawLine({cx - size / 2, cy - size / 2}, {cx + size / 2, cy + size / 2}, color, stroke);
        canvas.DrawLine({cx + size / 2, cy - size / 2}, {cx - size / 2, cy + size / 2}, color, stroke);
        break;
    case Glyph::Menu:
        for (std::int32_t index = -1; index <= 1; ++index) {
            canvas.FillRoundedRect(Rect{cx - size / 2, cy + index * (size / 3 + 1) - 1, size, 2}, 1, color);
        }
        break;
    case Glyph::More:
        for (std::int32_t index = -1; index <= 1; ++index) {
            canvas.FillCircle({cx + index * (size / 2), cy}, s >= 20 ? 2 : 1, color);
        }
        break;
    case Glyph::Plus:
        canvas.FillRect(Rect{cx - size / 2, cy - 1, size, 2}, color);
        canvas.FillRect(Rect{cx - 1, cy - size / 2, 2, size}, color);
        break;
    case Glyph::Minus:
        canvas.FillRect(Rect{cx - size / 2, cy - 1, size, 2}, color);
        break;
    case Glyph::Play:
        Triangle(canvas, {cx + size / 8, cy}, size, true, color);
        break;
    case Glyph::Pause:
        canvas.FillRoundedRect(Rect{cx - size / 2, cy - size / 2, size / 3, size}, 1, color);
        canvas.FillRoundedRect(Rect{cx + size / 6, cy - size / 2, size / 3, size}, 1, color);
        break;
    case Glyph::Stop:
        canvas.FillRoundedRect(Rect{cx - size / 2, cy - size / 2, size, size}, 2, color);
        break;
    case Glyph::Next:
        Triangle(canvas, {cx - size / 6, cy}, size * 3 / 4, true, color);
        canvas.FillRect(Rect{cx + size / 3, cy - size * 3 / 8, 2, size * 3 / 4}, color);
        break;
    case Glyph::Previous:
        Triangle(canvas, {cx + size / 6, cy}, size * 3 / 4, false, color);
        canvas.FillRect(Rect{cx - size / 3 - 2, cy - size * 3 / 8, 2, size * 3 / 4}, color);
        break;
    case Glyph::Refresh:
    case Glyph::Restart:
        canvas.DrawArc(center, size / 2 + 1, 80, 900, color, stroke);
        Chevron(canvas, {cx + size / 2, cy - size / 6}, size / 2 + 2, 0, 1, color, stroke);
        break;
    case Glyph::Trash:
        canvas.DrawRoundedRect(Rect{cx - size / 2 + 1, cy - size / 3, size - 2, size * 5 / 6}, 2, color, stroke);
        canvas.FillRect(Rect{cx - size / 2 - 1, cy - size / 2, size + 2, stroke}, color);
        canvas.FillRect(Rect{cx - size / 6, cy - size / 2 - 2, size / 3, 2}, color);
        break;
    case Glyph::Check:
        canvas.DrawLine({cx - size / 2, cy}, {cx - size / 8, cy + size / 3}, color, stroke);
        canvas.DrawLine({cx - size / 8, cy + size / 3}, {cx + size / 2, cy - size / 3}, color, stroke);
        break;
    case Glyph::Star:
        canvas.DrawLine({cx, cy - size / 2}, {cx - size / 3, cy + size / 2}, color, stroke);
        canvas.DrawLine({cx, cy - size / 2}, {cx + size / 3, cy + size / 2}, color, stroke);
        canvas.DrawLine({cx - size / 2, cy - size / 8}, {cx + size / 2, cy - size / 8}, color, stroke);
        canvas.DrawLine({cx - size / 2, cy - size / 8}, {cx + size / 3, cy + size / 2}, color, stroke);
        canvas.DrawLine({cx + size / 2, cy - size / 8}, {cx - size / 3, cy + size / 2}, color, stroke);
        break;
    case Glyph::Theme:
        canvas.DrawCircle(center, size / 2 + 1, color, stroke);
        canvas.FillRoundedRect(Rect{cx, cy - size / 2, size / 2 + 1, size + 1}, 0, color);
        break;
    case Glyph::Home:
        canvas.DrawLine({cx - size / 2 - 1, cy}, {cx, cy - size / 2 - 1}, color, stroke);
        canvas.DrawLine({cx, cy - size / 2 - 1}, {cx + size / 2 + 1, cy}, color, stroke);
        canvas.DrawRect(Rect{cx - size / 3, cy - 1, size * 2 / 3 + 1, size / 2 + 2}, color, stroke);
        break;
    case Glyph::Trophy:
        canvas.DrawRoundedRect(Rect{cx - size / 2, cy - size / 2, size, size / 2 + 2}, 3, color, stroke);
        canvas.FillRect(Rect{cx - 1, cy, 3, size / 3}, color);
        canvas.FillRect(Rect{cx - size / 3, cy + size / 3, size * 2 / 3, 2}, color);
        break;
    case Glyph::Language:
    case Glyph::Monitor:
        if (glyph == Glyph::Language) {
            canvas.DrawCircle(center, size / 2 + 1, color, 1);
            canvas.DrawLine({cx - size / 2, cy}, {cx + size / 2, cy}, color, 1);
            canvas.DrawLine({cx, cy - size / 2}, {cx, cy + size / 2}, color, 1);
        } else {
            canvas.DrawRoundedRect(Rect{cx - size / 2 - 2, cy - size / 2, size + 4, size * 2 / 3 + 2}, 2, color, stroke);
            canvas.FillRect(Rect{cx - size / 4, cy + size / 2, size / 2, 2}, color);
        }
        break;
    case Glyph::User:
    case Glyph::Users: {
        const std::int32_t head = size / 4 + 1;
        const std::int32_t shift = glyph == Glyph::Users ? size / 4 : 0;
        if (glyph == Glyph::Users) {
            canvas.DrawCircle({cx + shift + 2, cy - size / 4}, head - 1, color, 1);
            canvas.DrawArc({cx + shift + 2, cy + size / 2}, size / 2 - 1, 580, 956, color, 1);
        }
        canvas.DrawCircle({cx - shift, cy - size / 4}, head, color, stroke);
        canvas.DrawArc({cx - shift, cy + size / 2 + 1}, size / 2 + 1, 580, 956, color, stroke);
        break;
    }
    case Glyph::Lock:
        canvas.DrawRoundedRect(Rect{cx - size / 2, cy - size / 2, size, size / 2 + 3}, size / 4, color, stroke);
        canvas.FillRoundedRect(Rect{cx - size / 2 - 2, cy - 1, size + 4, size / 2 + 3}, 2, color);
        break;
    case Glyph::Clock:
        canvas.DrawCircle(center, size / 2 + 1, color, stroke);
        canvas.DrawLine(center, {cx, cy - size / 3}, color, stroke);
        canvas.DrawLine(center, {cx + size / 4, cy}, color, stroke);
        break;
    case Glyph::Search:
        canvas.DrawCircle({cx - size / 6, cy - size / 6}, size / 3 + 1, color, stroke);
        canvas.DrawLine({cx + size / 6, cy + size / 6}, {cx + size / 2, cy + size / 2}, color, stroke + 1);
        break;
    case Glyph::Power:
        canvas.DrawArc(center, size / 2 + 1, 384 + 64, 1024 + 384 - 64 - 128, color, stroke);
        canvas.FillRect(Rect{cx - stroke / 2, cy - size / 2 - 2, stroke, size / 2 + 2}, color);
        break;
    case Glyph::Folder:
        canvas.FillRoundedRect(Rect{cx - size / 2 - 2, cy - size / 2, size / 2 + 2, size / 3}, 2, color);
        canvas.FillRoundedRect(Rect{cx - size / 2 - 2, cy - size / 3, size + 4, size * 5 / 6}, 3, color);
        break;
    case Glyph::File:
        canvas.DrawRoundedRect(Rect{cx - size / 2 + 2, cy - size / 2 - 1, size - 3, size + 2}, 2, color, stroke);
        canvas.FillRect(Rect{cx - size / 4 + 1, cy - size / 8, size / 2, 1}, color);
        canvas.FillRect(Rect{cx - size / 4 + 1, cy + size / 8, size / 2, 1}, color);
        break;
    case Glyph::Gear: {
        const std::int32_t outer = size / 2 + 2;
        for (std::int32_t tooth = 0; tooth < 8; ++tooth) {
            canvas.DrawArc(center, outer, tooth * 128 - 20, tooth * 128 + 20, color, stroke + 1);
        }
        canvas.DrawCircle(center, outer - 2, color, stroke + 1);
        canvas.DrawCircle(center, size / 5 + 1, color, stroke);
        break;
    }
    case Glyph::Terminal:
        Chevron(canvas, {cx - size / 4, cy - 1}, size / 2 + 2, 1, 0, color, stroke);
        canvas.FillRect(Rect{cx, cy + size / 4, size / 2, stroke}, color);
        break;
    case Glyph::Calculator:
        canvas.DrawRoundedRect(Rect{cx - size / 2, cy - size / 2 - 2, size, size + 4}, 3, color, stroke);
        canvas.FillRect(Rect{cx - size / 3, cy - size / 3, size * 2 / 3, 3}, color);
        for (std::int32_t row = 0; row < 2; ++row) {
            for (std::int32_t column = 0; column < 3; ++column) {
                canvas.FillRect(Rect{cx - size / 3 + column * (size / 3), cy + row * (size / 4),
                                     2, 2},
                                color);
            }
        }
        break;
    case Glyph::Chart:
        canvas.DrawLine({cx - size / 2, cy + size / 3}, {cx - size / 6, cy - size / 8}, color, stroke);
        canvas.DrawLine({cx - size / 6, cy - size / 8}, {cx + size / 8, cy + size / 8}, color, stroke);
        canvas.DrawLine({cx + size / 8, cy + size / 8}, {cx + size / 2, cy - size / 2}, color, stroke);
        canvas.FillRect(Rect{cx - size / 2, cy + size / 2, size + 1, stroke}, color);
        break;
    case Glyph::Image:
        canvas.DrawRoundedRect(Rect{cx - size / 2 - 1, cy - size / 2, size + 2, size}, 2, color, stroke);
        canvas.DrawLine({cx - size / 2 + 1, cy + size / 3}, {cx - size / 8, cy - size / 8}, color, stroke);
        canvas.DrawLine({cx - size / 8, cy - size / 8}, {cx + size / 2 - 1, cy + size / 3}, color, stroke);
        canvas.FillCircle({cx + size / 4, cy - size / 4}, 2, color);
        break;
    case Glyph::Music:
        canvas.FillCircle({cx - size / 4, cy + size / 3}, size / 4 + 1, color);
        canvas.FillRect(Rect{cx, cy - size / 2, stroke, size * 5 / 6}, color);
        canvas.DrawLine({cx, cy - size / 2}, {cx + size / 2, cy - size / 4}, color, stroke);
        break;
    case Glyph::Edit:
        canvas.DrawLine({cx - size / 2 + 1, cy + size / 2 - 1}, {cx + size / 2 - 2, cy - size / 2 + 2},
                        color, stroke + 2);
        canvas.FillRect(Rect{cx - size / 2, cy + size / 2 - 1, size / 4, 2}, color);
        break;
    case Glyph::Copy:
        canvas.DrawRoundedRect(Rect{cx - size / 2, cy - size / 2, size * 2 / 3, size * 2 / 3}, 2, color, 1);
        canvas.DrawRoundedRect(Rect{cx - size / 6, cy - size / 6, size * 2 / 3, size * 2 / 3}, 2, color, stroke);
        break;
    case Glyph::Paste:
        canvas.DrawRoundedRect(Rect{cx - size / 2, cy - size / 2 + 1, size, size}, 2, color, stroke);
        canvas.FillRoundedRect(Rect{cx - size / 4, cy - size / 2 - 1, size / 2, 4}, 1, color);
        break;
    case Glyph::Archive:
        canvas.DrawRoundedRect(Rect{cx - size / 2, cy - size / 3, size, size * 5 / 6}, 2, color, stroke);
        canvas.FillRect(Rect{cx - size / 2 - 1, cy - size / 2, size + 2, size / 5 + 1}, color);
        canvas.FillRect(Rect{cx - size / 8, cy - size / 8, size / 4, 2}, color);
        break;
    case Glyph::Save:
        canvas.DrawRoundedRect(Rect{cx - size / 2, cy - size / 2, size, size}, 2, color, stroke);
        canvas.FillRect(Rect{cx - size / 4, cy - size / 2, size / 2, size / 3}, color);
        canvas.FillRect(Rect{cx - size / 4, cy + size / 6, size / 2, 1}, color);
        break;
    case Glyph::Info:
        canvas.DrawCircle(center, size / 2 + 1, color, stroke);
        canvas.FillRect(Rect{cx - 1, cy - 1, 2, size / 3 + 1}, color);
        canvas.FillRect(Rect{cx - 1, cy - size / 4 - 1, 2, 2}, color);
        break;
    case Glyph::Up:
        Chevron(canvas, center, size, 0, -1, color, stroke);
        break;
    case Glyph::Down:
        Chevron(canvas, center, size, 0, 1, color, stroke);
        break;
    case Glyph::Left:
        Chevron(canvas, center, size, -1, 0, color, stroke);
        break;
    case Glyph::Right:
        Chevron(canvas, center, size, 1, 0, color, stroke);
        break;
    case Glyph::Apps:
        for (std::int32_t row = -1; row <= 1; ++row) {
            for (std::int32_t column = -1; column <= 1; ++column) {
                canvas.FillRoundedRect(Rect{cx + column * (size / 2) - 2, cy + row * (size / 2) - 2, 4, 4},
                                       1, color);
            }
        }
        break;
    case Glyph::Wrap:
        canvas.FillRect(Rect{cx - size / 2, cy - size / 2, size, stroke}, color);
        canvas.DrawLine({cx - size / 2, cy}, {cx + size / 3, cy}, color, stroke);
        canvas.DrawArc({cx + size / 3, cy + size / 6}, size / 6 + 1, 768, 1280, color, stroke);
        canvas.FillRect(Rect{cx - size / 2, cy + size / 2, size / 2, stroke}, color);
        break;
    case Glyph::None:
        break;
    }
}

void DrawApp(gfx::Canvas& canvas, Rect box, aura::kernel::lib::StringView app_id, const Theme& theme) {
    const AppStyle* style = StyleOf(app_id);
    const std::int32_t radius = box.width / 4;
    const gfx::Color top = style != nullptr ? style->top : theme.palette.accent_hover;
    const gfx::Color bottom = style != nullptr ? style->bottom : theme.palette.accent_active;
    canvas.FillRoundedRect(box, radius, top, bottom);
    // Reflet discret sur le haut de la tuile : donne du relief sans texture.
    canvas.FillRoundedRect(Rect{box.x + 1, box.y + 1, box.width - 2, box.height / 2}, radius,
                           gfx::Color::Rgba(255, 255, 255, 26), gfx::Color::Rgba(255, 255, 255, 0));
    const gfx::Color ink = gfx::Color::Rgb(0xFFFFFF);
    if (style != nullptr) {
        Draw(canvas, style->glyph, box.Inset(box.width / 5), ink);
        return;
    }
    char initial[2] = {app_id.Empty() ? '?' : app_id[0], '\0'};
    if (initial[0] >= 'a' && initial[0] <= 'z') initial[0] = static_cast<char>(initial[0] - 32);
    const std::int32_t scale = box.width >= 32 ? 2 : 1;
    const aura::kernel::lib::StringView letter{initial};
    canvas.DrawText(box.x + (box.width - gfx::Canvas::TextWidth(letter, scale)) / 2,
                    box.y + (box.height - gfx::Canvas::LineHeight(scale)) / 2, letter, ink, scale);
}

gfx::Color AppColor(aura::kernel::lib::StringView app_id, const Theme& theme) {
    const AppStyle* style = StyleOf(app_id);
    return style != nullptr ? style->top : theme.palette.accent;
}

void DrawLogo(gfx::Canvas& canvas, Rect box, const Theme& theme) {
    // Une aura : anneau lumineux autour d'un noyau, en degrade d'accent.
    const std::int32_t s = box.width < box.height ? box.width : box.height;
    const Point center{box.x + box.width / 2, box.y + box.height / 2};
    canvas.FillCircle(center, s / 2, theme.palette.accent_hover.WithAlpha(60));
    canvas.DrawCircle(center, s / 2 - 1, theme.palette.accent_hover, 2);
    canvas.FillRoundedRect(Rect{center.x - s / 4, center.y - s / 4, s / 2, s / 2}, s / 4,
                           gfx::Color::Rgb(0x9CE7FF), theme.palette.accent_active);
}

} /* namespace aura::ui::icons */
