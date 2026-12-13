#pragma once

/**
 * @file layout.hpp
 * @brief Mise en page d'un `Document` : lignes, pages, objets positionnes.
 *
 * La mise en page produit, page par page, ce qu'il faut dessiner — segments
 * de texte d'un meme style (`LaidRun`), rectangles (`LaidBox` : fonds,
 * bordures de cellules, soulignements), images (`LaidImage`) — et ce qu'il
 * faut pour editer : les lignes (`LaidLine`) relient chaque ligne affichee a
 * sa position dans le document. L'ecran et l'export PDF lisent le meme
 * resultat : ce qui est vu est ce qui est imprime.
 *
 * Coordonnees en centiemes de point depuis le coin haut gauche de la page.
 *
 * ## Regles
 * - Coupure gloutonne aux espaces ; un mot plus long que la ligne est coupe.
 * - Interligne de 115 % de la taille ; espacement avant/apres selon le type
 *   de paragraphe (l'espace avant est supprime en haut de page).
 * - Justification par espacement des mots, sauf la derniere ligne.
 * - Un tableau a des colonnes egales ; une ligne de tableau ne se coupe pas
 *   entre deux pages.
 * - Une image trop grande est reduite a la largeur (et a la hauteur) utiles.
 * - La table des matieres liste les titres 1 a `depth` avec leur page : elle
 *   demande deux passes (la seconde connait les numeros de page).
 */

#include <cstddef>
#include <cstdint>

#include "doc/document.hpp"
#include "doc/metrics.hpp"

namespace aura::doc {

    inline constexpr std::uint32_t NO_LINE = 0xFFFFFFFFu;
    inline constexpr std::size_t MAX_PAGES = 2000;

    struct LaidRun {
        Cp x = 0;
        Cp baseline = 0;
        Cp width = 0;
        std::uint32_t start = 0;  ///< octets dans le texte source
        std::uint32_t end = 0;
        std::uint32_t line = NO_LINE;  ///< ligne de la page ; NO_LINE : texte genere (`LaidPage::extra`)
        FontId font = 0;
        Cp size = 0;
        std::uint32_t color = 0x000000FFu;
        std::uint32_t highlight = 0;
        std::uint8_t decorations = 0;  ///< style::UNDERLINE | style::STRIKE
        Cp word_spacing = 0;           ///< ajout par espace (justification)
    };

    struct LaidLine {
        Position start{};            ///< bloc, cellule et premier octet
        std::uint32_t end = 0;       ///< fin (exclue), espaces de coupure compris
        std::uint32_t content_end = 0; ///< fin sans les espaces de coupure
        Cp x = 0;                    ///< debut du texte (alignement compris)
        Cp top = 0;
        Cp height = 0;
        Cp baseline = 0;
        Cp left = 0;                 ///< colonne disponible
        Cp right = 0;
        std::uint32_t first_run = 0;
        std::uint32_t run_count = 0;
        bool object = false;         ///< ligne d'un objet (image, saut, sommaire)
        bool last = true;            ///< derniere ligne du paragraphe
    };

    struct LaidBox {
        Cp x = 0;
        Cp y = 0;
        Cp width = 0;
        Cp height = 0;
        std::uint32_t fill = 0;    ///< RGBA ; 0 : pas de fond
        std::uint32_t stroke = 0;  ///< RGBA ; 0 : pas de trait
        Cp stroke_width = 0;
    };

    struct LaidImage {
        Cp x = 0;
        Cp y = 0;
        Cp width = 0;
        Cp height = 0;
        std::uint32_t picture = 0;
        std::uint32_t block = 0;
    };

    struct LaidPage {
        Vector<LaidLine> lines{};
        Vector<LaidRun> runs{};
        Vector<LaidBox> boxes{};
        Vector<LaidImage> images{};
        String extra{};  ///< texte genere : puces, numeros, sommaire
    };

    struct LaidHeading {
        std::uint32_t block = 0;
        std::uint8_t level = 1;
        std::uint32_t page = 0;
        Cp y = 0;
        String text{};
    };

    class Layout {
    public:
        void Build(const Document& document);

        [[nodiscard]] Cp PageWidth() const { return m_width; }
        [[nodiscard]] Cp PageHeight() const { return m_height; }
        [[nodiscard]] std::size_t PageCount() const { return pages.GetSize(); }

        Vector<LaidPage> pages{};
        Vector<LaidHeading> headings{};

        /// Texte d'un segment (paragraphe source ou texte genere).
        [[nodiscard]] StringView RunText(const Document& document, std::uint32_t page, const LaidRun& run) const;

        // --- Edition ---
        /// Ligne qui contient la position. @returns faux si introuvable.
        bool Find(const Position& position, std::uint32_t& page, std::uint32_t& line) const;
        /// Abscisse d'un decalage dans une ligne.
        [[nodiscard]] Cp OffsetX(const Document& document, std::uint32_t page, std::uint32_t line,
                                 std::uint32_t offset) const;
        /// Geometrie du curseur.
        bool Caret(const Document& document, const Position& position, std::uint32_t& page, Cp& x, Cp& top,
                   Cp& height) const;
        /// Position la plus proche d'un point de la page.
        [[nodiscard]] Position HitTest(const Document& document, std::uint32_t page, Cp x, Cp y) const;
        /// Position dans la ligne la plus proche de l'abscisse `x`.
        [[nodiscard]] Position InLine(const Document& document, std::uint32_t page, std::uint32_t line, Cp x) const;
        /// Ligne precedente / suivante a l'abscisse voulue (`moved` faux en butee).
        [[nodiscard]] Position Vertical(const Document& document, const Position& position, Cp goal_x, bool down,
                                        bool& moved) const;
        [[nodiscard]] Position LineStart(const Position& position) const;
        [[nodiscard]] Position LineEnd(const Position& position) const;

    private:
        Cp m_width = 0;
        Cp m_height = 0;
    };

} /* namespace aura::doc */
