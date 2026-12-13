#pragma once

/**
 * @file text_style.hpp
 * @brief Styles de texte du terminal et de la coloration syntaxique.
 *
 * Un style est un octet : le terminal en garde un par octet de texte, ce qui
 * colore une ligne sans structure supplementaire. Les styles « de sens »
 * (erreur, invite...) precedent les styles syntaxiques, qui reprennent
 * `shell::SyntaxStyle` decale de `SYNTAX_BASE`. La couleur depend du theme :
 * une palette pour fond sombre, une autre pour fond clair.
 */

#include <cstdint>

#include "gfx/color.hpp"
#include "shell/highlight.hpp"
#include "ui/theme.hpp"

namespace aura::ui {

    enum class TextStyle : std::uint8_t {
        Normal = 0,
        Dim,
        Prompt,
        Error,
        Success,
        Warning,
        Accent,
        Heading,
        SyntaxBase = 16,
    };

    [[nodiscard]] constexpr std::uint8_t StyleByte(TextStyle style) {
        return static_cast<std::uint8_t>(style);
    }

    [[nodiscard]] constexpr std::uint8_t StyleByte(shell::SyntaxStyle style) {
        return static_cast<std::uint8_t>(static_cast<std::uint8_t>(TextStyle::SyntaxBase) +
                                         static_cast<std::uint8_t>(style));
    }

    /// Vrai si le theme a un fond sombre.
    [[nodiscard]] bool IsDarkTheme(const Theme& theme);

    [[nodiscard]] gfx::Color StyleColor(const Theme& theme, std::uint8_t style);

} /* namespace aura::ui */
