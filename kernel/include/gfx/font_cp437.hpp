// Généré depuis Terminus (polices console *-Terminus{16,24x12,32x16}), licence SIL OFL 1.1.
// Ne pas modifier à la main : voir docs/FONTS.md (régénération).
#pragma once

/**
 * @file font_cp437.hpp
 * @brief Police bitmap intégrée du système (Terminus), en trois tailles.
 *
 * Les 658 glyphes sont communs aux trois tableaux : l'indice d'un caractère est le
 * même en 8x16, 12x24 et 16x32. Les 256 premiers suivent l'ordre CP437 (la
 * console et les anciens appelants indexent encore par octet CP437) ; les
 * suivants couvrent le reste d'Unicode disponible dans Terminus (latin étendu,
 * grec, cyrillique, hébreu, vietnamien, dessin de boîtes, symboles), triés par
 * premier point de code.
 *
 * `UNICODE_TO_GLYPH` associe chaque point de code (932 entrées, triées) à son
 * indice ; plusieurs caractères identiques à l'œil (A latin, А cyrillique, Α
 * grec) partagent le même glyphe.
 *
 * Format des lignes : 8x16 sur un octet (bit 7 = pixel de gauche) ; 12x24 et
 * 16x32 sur un mot de 16 bits (bit 15 = pixel de gauche).
 */

#include <cstdint>

namespace aura::kernel::gfx {

	inline constexpr std::uint32_t FONT_WIDTH  = 8;
	inline constexpr std::uint32_t FONT_HEIGHT = 16;
	inline constexpr std::uint32_t FONT_24_WIDTH  = 12;
	inline constexpr std::uint32_t FONT_24_HEIGHT = 24;
	inline constexpr std::uint32_t FONT_32_WIDTH  = 16;
	inline constexpr std::uint32_t FONT_32_HEIGHT = 32;
	/// Nombre de glyphes, identique pour les trois tailles.
	inline constexpr std::uint32_t FONT_GLYPHS = 658;

	/// Glyphe de remplacement pour un caractère absent.
	inline constexpr std::uint16_t GLYPH_REPLACEMENT = '?';
	/// Valeur renvoyée par FindGlyph pour un caractère absent.
	inline constexpr std::uint16_t GLYPH_MISSING = 0xFFFF;

	/// Octets d'un glyphe 8x16, ligne par ligne.
	extern const std::uint8_t FONT_DATA[FONT_GLYPHS][FONT_HEIGHT];
	/// Lignes d'un glyphe 12x24 (bits 15..4 utilisés).
	extern const std::uint16_t FONT_DATA_24[FONT_GLYPHS][FONT_24_HEIGHT];
	/// Lignes d'un glyphe 16x32.
	extern const std::uint16_t FONT_DATA_32[FONT_GLYPHS][FONT_32_HEIGHT];

	struct UnicodeGlyph {
		char32_t      codepoint;
		std::uint16_t glyph;
	};

	inline constexpr std::uint32_t UNICODE_GLYPH_COUNT = 932;
	/// Table triée par point de code : recherche dichotomique.
	extern const UnicodeGlyph UNICODE_TO_GLYPH[UNICODE_GLYPH_COUNT];

	/// Indice du glyphe de `codepoint`, ou GLYPH_MISSING s'il est absent.
	[[nodiscard]] std::uint16_t FindGlyph(char32_t codepoint);

	/// Indice du glyphe de `codepoint`, ou GLYPH_REPLACEMENT s'il est absent.
	[[nodiscard]] inline std::uint16_t GlyphIndex(char32_t codepoint) {
		const std::uint16_t glyph = FindGlyph(codepoint);
		return glyph == GLYPH_MISSING ? GLYPH_REPLACEMENT : glyph;
	}

	/// Point de code suivant d'une chaîne UTF-8 terminée par un nul. Une
	/// séquence invalide ou tronquée donne U+FFFD et avance d'un octet au
	/// moins, sans jamais lire au-delà du terminateur.
	[[nodiscard]] inline char32_t DecodeUtf8(const char*& text) {
		const auto lead = static_cast<std::uint8_t>(*text++);
		if (lead < 0x80) {
			return lead;
		}
		std::uint32_t length = 0;
		char32_t codepoint = 0;
		if ((lead & 0xE0) == 0xC0) {
			length = 1;
			codepoint = lead & 0x1Fu;
		} else if ((lead & 0xF0) == 0xE0) {
			length = 2;
			codepoint = lead & 0x0Fu;
		} else if ((lead & 0xF8) == 0xF0) {
			length = 3;
			codepoint = lead & 0x07u;
		} else {
			return 0xFFFD;
		}
		for (std::uint32_t part = 0; part < length; ++part) {
			const auto next = static_cast<std::uint8_t>(*text);
			if ((next & 0xC0) != 0x80) {
				return 0xFFFD;
			}
			codepoint = (codepoint << 6) | (next & 0x3Fu);
			++text;
		}
		return codepoint;
	}
}
