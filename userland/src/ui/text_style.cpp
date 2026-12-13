#include "ui/text_style.hpp"

namespace aura::ui {

namespace {

    struct SyntaxPalette {
        std::uint32_t colors[shell::SYNTAX_STYLE_COUNT];
    };

    // Ordre de shell::SyntaxStyle : Plain, Keyword, Literal, Number, String,
    // Comment, Namespace, Function, Type, Variable, Operator, Bracket, Error.
    // Plain vaut 0 : remplace par la couleur de texte du theme.
    constexpr SyntaxPalette DARK{{0, 0xC792EA, 0xF78C6C, 0xF78C6C, 0xC3E88D, 0x7F8C98, 0x82AAFF,
                                  0xFFCB6B, 0x89DDFF, 0xF07178, 0x89DDFF, 0xBFC7D5, 0xFF5370}};
    constexpr SyntaxPalette LIGHT{{0, 0x7C3AED, 0xB45309, 0xB45309, 0x15803D, 0x6B7280, 0x1D4ED8,
                                   0x9A6700, 0x0E7490, 0xBE123C, 0x0E7490, 0x475569, 0xDC2626}};

} /* namespace */

bool IsDarkTheme(const Theme& theme) {
    const gfx::Color background = theme.palette.background;
    const unsigned luminance = 299u * background.red + 587u * background.green + 114u * background.blue;
    return luminance < 128u * 1000u;
}

gfx::Color StyleColor(const Theme& theme, std::uint8_t style) {
    const gfx::Palette& palette = theme.palette;
    switch (static_cast<TextStyle>(style)) {
    case TextStyle::Normal: return palette.text;
    case TextStyle::Dim: return palette.text_dim;
    case TextStyle::Prompt: return palette.success;
    case TextStyle::Error: return palette.danger;
    case TextStyle::Success: return palette.success;
    case TextStyle::Warning: return palette.warning;
    case TextStyle::Accent: return palette.accent;
    case TextStyle::Heading: return palette.accent;
    default: break;
    }
    const std::uint8_t base = StyleByte(TextStyle::SyntaxBase);
    if (style < base || style >= base + shell::SYNTAX_STYLE_COUNT) return palette.text;
    const std::uint32_t color = (IsDarkTheme(theme) ? DARK : LIGHT).colors[style - base];
    return color == 0 ? palette.text : gfx::Color::Rgb(color);
}

} /* namespace aura::ui */
