#pragma once

/**
 * @file metrics.hpp
 * @brief Metriques des 12 polices standard du PDF (Helvetica, Times, Courier).
 *
 * La mise en page d'un document se fait avec les largeurs AFM d'Adobe : ce
 * sont celles qu'emploie tout lecteur PDF pour les polices standard, que le
 * fichier n'a donc pas besoin d'embarquer. L'ecran place chaque caractere a
 * la position calculee ici (le dessin emprunte les glyphes DejaVu) : la page
 * affichee et le PDF exporte coupent les lignes aux memes endroits.
 *
 * Le texte est encode en WinAnsi (Latin-1 etendu de 0x80 a 0x9F : guillemets,
 * tirets, euro...). Un caractere hors de cet ensemble devient `?`.
 *
 * Tables reprises d'apps-lib (`foundation/pdf/src/fonts.cpp`).
 */

#include <cstddef>
#include <cstdint>

#include "doc/document.hpp"

namespace aura::doc {

    /// Police standard : famille * 4 + gras + 2 * italique.
    /// 0..3 Helvetica, 4..7 Times, 8..11 Courier.
    using FontId = std::uint8_t;
    inline constexpr std::size_t STANDARD_FONT_COUNT = 12;

    [[nodiscard]] FontId FontFor(FontFamily family, bool bold, bool italic);
    /// Nom PostScript : « Helvetica-BoldOblique », « Times-Italic »...
    [[nodiscard]] const char* FontName(FontId font);
    [[nodiscard]] bool FontBold(FontId font);
    [[nodiscard]] bool FontItalic(FontId font);
    /// Famille d'affichage (Sans, Serif, Mono).
    [[nodiscard]] FontFamily FontFamilyOf(FontId font);

    /// Octet WinAnsi d'un point de code ; 0 si absent.
    [[nodiscard]] std::uint8_t ToWinAnsi(std::uint32_t codepoint);
    /// Point de code d'un octet WinAnsi.
    [[nodiscard]] std::uint32_t FromWinAnsi(std::uint8_t byte);

    /// Largeur en milliemes d'em d'un octet WinAnsi.
    [[nodiscard]] std::uint16_t GlyphWidth(FontId font, std::uint8_t byte);
    /// Largeur d'un point de code a la taille `size` (Cp).
    [[nodiscard]] Cp CharWidth(FontId font, std::uint32_t codepoint, Cp size);
    /// Largeur d'un texte UTF-8.
    [[nodiscard]] Cp TextWidth(FontId font, StringView text, Cp size);
    /// Hausse et descente (positives) a la taille `size`.
    [[nodiscard]] Cp Ascent(FontId font, Cp size);
    [[nodiscard]] Cp Descent(FontId font, Cp size);

} /* namespace aura::doc */
