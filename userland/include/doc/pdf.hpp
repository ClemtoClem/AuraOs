#pragma once

/**
 * @file pdf.hpp
 * @brief Export PDF 1.4 d'un document mis en page.
 *
 * - Texte en polices standard (Helvetica, Times, Courier et leurs variantes),
 *   encodage WinAnsi : rien a embarquer, tout lecteur PDF les connait.
 * - Justification par l'operateur `Tw` (espacement des mots).
 * - Images RGB 8 bits, transparence en masque `/SMask`, flux zlib.
 * - Signets hierarchiques (titres 1 a 3) et titre du document.
 */

#include "doc/document.hpp"
#include "doc/layout.hpp"
#include "lib/text.hpp"

namespace aura::doc {

    inline constexpr std::size_t MAX_PDF = 48u * 1024u * 1024u;

    /// Produit le PDF dans `out`. @returns faux (et `error`) si trop gros.
    bool ExportPdf(const Document& document, const Layout& layout, String& out, aura::kernel::lib::Text& error);

} /* namespace aura::doc */
