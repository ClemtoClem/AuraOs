// Généré depuis la table Unicode de Terminus (SIL OFL 1.1).
#pragma once

#include <cstdint>

namespace aura::gfx {

    struct UnicodeGlyph {
        std::uint16_t codepoint;
        std::uint8_t glyph;
    };

    /// Table triée par point de code, hors ASCII (traité directement).
    extern const UnicodeGlyph UNICODE_GLYPHS[];
    extern const std::uint32_t UNICODE_GLYPH_COUNT;

    /// Indice CP437 d'un point de code, ou 0 si absent.
    [[nodiscard]] std::uint8_t UnicodeToGlyph(std::uint32_t codepoint);

} /* namespace aura::gfx */
