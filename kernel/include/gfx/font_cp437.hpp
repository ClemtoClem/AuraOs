// Généré depuis Terminus (police console Lat38-Terminus16), licence SIL OFL 1.1.
// 256 glyphes CP437 de 8x16, un octet par ligne, bit 7 = pixel gauche.
#pragma once

#include <cstdint>

namespace kernel::gfx {

    inline constexpr std::uint32_t FONT_WIDTH  = 8;
    inline constexpr std::uint32_t FONT_HEIGHT = 16;
    inline constexpr std::uint32_t FONT_GLYPHS = 256;

    /// Octets d'un glyphe, ligne par ligne.
    extern const std::uint8_t FONT_DATA[FONT_GLYPHS][FONT_HEIGHT];
}
