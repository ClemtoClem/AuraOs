#pragma once

/**
 * @file help_browser.hpp
 * @brief Aide interactive du terminal (`help()`) : liste, recherche, fiches.
 *
 * Une interface en mode texte, dessinee dans la grille du terminal :
 *
 * ```
 *  Aide Aura Shell                                        42 / 160 commandes
 *  Rechercher : file_
 * ──────────────────────────────┬──────────────────────────────────────────
 *  Fichiers                     │ file.read(chemin [, debut [, taille]])
 *  > file.read                  │
 *    file.write                 │ Lit le contenu d'un fichier
 *    ...                        │ Parametres
 *                               │   chemin  fichier a lire
 * ──────────────────────────────┴──────────────────────────────────────────
 *  Haut/Bas choisir  Entree inserer  Echap fermer
 * ```
 *
 * Le modele (filtre, selection, defilement) est separe du dessin : les tests
 * le pilotent sans canevas.
 */

#include <cstddef>
#include <cstdint>

#include "gfx/canvas.hpp"
#include "lib/string.hpp"
#include "shell/catalog.hpp"
#include "ui/edit_buffer.hpp"
#include "ui/event.hpp"
#include "ui/theme.hpp"

namespace aura::ui {

    class HelpBrowser {
    public:
        enum class Action : std::uint8_t {
            None,     ///< evenement traite, rien a faire
            Ignored,  ///< evenement non concerne
            Close,    ///< fermer sans rien inserer
            Insert,   ///< fermer et inserer `Insertion()` dans la saisie
        };

        static constexpr std::size_t MAX_ROWS = 400;

        HelpBrowser();

        /// Ouvre sur une recherche (vide : tout le catalogue).
        void Open(aura::kernel::lib::StringView query);
        [[nodiscard]] aura::kernel::lib::StringView Query() const { return m_query.Text(); }
        void SetQuery(aura::kernel::lib::StringView query);

        /// Nombre de commandes affichees apres filtrage.
        [[nodiscard]] std::size_t MatchCount() const { return m_match_count; }
        /// Commande selectionnee, `nullptr` si le filtre ne garde rien.
        [[nodiscard]] const shell::CommandInfo* Selected() const;
        void SelectNext(std::int32_t delta);
        /// Texte a inserer pour la commande choisie : `file.read(`, `for `,
        /// l'exemple d'un guide.
        [[nodiscard]] aura::kernel::lib::StringView Insertion() const { return m_insertion.View(); }

        Action HandleEvent(const Event& event);
        void Draw(gfx::Canvas& canvas, const Theme& theme, gfx::Rect<std::int32_t> area,
                  std::int32_t cell_width, std::int32_t cell_height);

    private:
        struct Row {
            std::uint16_t command = 0;
            bool header = false;
        };

        void Refilter();
        void EnsureVisible();
        void PrepareInsertion();
        [[nodiscard]] std::int32_t RowAt(gfx::Point<std::int32_t> point) const;

        EditBuffer m_query{};
        Row m_rows[MAX_ROWS]{};
        std::size_t m_row_count = 0;
        std::size_t m_match_count = 0;
        std::size_t m_selected_row = 0;  ///< index dans m_rows (jamais un titre)
        std::size_t m_list_scroll = 0;
        std::size_t m_detail_scroll = 0;
        aura::kernel::lib::String m_insertion{};

        // Geometrie du dernier dessin, pour la souris et le defilement.
        gfx::Rect<std::int32_t> m_list_area{};
        gfx::Rect<std::int32_t> m_detail_area{};
        std::int32_t m_cell_height = 16;
        std::size_t m_list_rows = 1;
        std::size_t m_detail_rows = 1;
        std::size_t m_detail_lines = 0;
    };

} /* namespace aura::ui */
