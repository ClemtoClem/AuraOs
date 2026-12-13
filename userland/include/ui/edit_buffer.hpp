#pragma once

/**
 * @file edit_buffer.hpp
 * @brief Texte editable : curseur, selection, deplacements, presse-papiers.
 *
 * Le comportement d'un champ de saisie est le meme partout — terminal, champ
 * d'une ligne, editeur de code — et ne depend pas de la facon dont il est
 * dessine. `EditBuffer` porte ce comportement ; le widget ne fait que
 * dessiner, convertir un clic en position, et decider de ce que valent Entree
 * et Tab.
 *
 * ## Positions
 * Les positions sont des decalages en octets dans un texte UTF-8, toujours
 * places au debut d'un point de code : aucune operation ne coupe un caractere
 * en deux. La selection va de l'ancre au curseur, dans un sens ou dans
 * l'autre ; elle est vide quand les deux coincident.
 *
 * ## Touches reconnues (`HandleEvent`)
 * | Touche                         | Effet                                       |
 * | ------------------------------ | ------------------------------------------- |
 * | Gauche / Droite                | caractere precedent / suivant               |
 * | Ctrl + Gauche / Droite         | mot precedent / suivant                     |
 * | Debut / Fin                    | debut (premier non blanc, puis colonne 0) / fin de ligne |
 * | Ctrl + Debut / Fin             | debut / fin du texte                        |
 * | Haut / Bas (multiligne)        | ligne precedente / suivante, meme colonne   |
 * | Maj + deplacement              | etend la selection                          |
 * | Retour arriere / Suppr         | caractere (Ctrl : mot) ou selection         |
 * | Ctrl + A                       | tout selectionner                           |
 * | Ctrl + C / X / V               | copier / couper / coller                    |
 * | Ctrl + Z / Ctrl + Y (Maj+Z)    | annuler / retablir (historique active)      |
 *
 * Entree et Tab ne sont pas traitees : a l'appelant de choisir.
 *
 * ## Annuler / retablir
 * Desactive par defaut (un champ de mot de passe ne doit rien garder). Une
 * fois active par `SetUndoEnabled`, chaque modification enregistre le texte
 * retire et le texte insere ; la frappe continue d'un meme mot, les retours
 * arriere successifs et les suppressions successives sont fusionnes en une
 * seule etape. L'historique est borne (`MAX_UNDO` etapes, `MAX_UNDO_BYTES`
 * octets) : les plus anciennes etapes partent les premieres.
 */

#include <cstddef>
#include <cstdint>

#include "lib/string.hpp"
#include "lib/text.hpp"
#include "lib/vector.hpp"
#include "ui/event.hpp"

namespace aura::ui {

    class EditBuffer {
    public:
        enum class Outcome : std::uint8_t {
            Ignored,  ///< evenement non concerne
            Moved,    ///< curseur ou selection deplaces
            Changed,  ///< texte modifie
        };

        static constexpr std::size_t MAX_UNDO = 512;
        static constexpr std::size_t MAX_UNDO_BYTES = 2u * 1024u * 1024u;

        EditBuffer() = default;
        EditBuffer(const EditBuffer&) = delete;
        EditBuffer& operator=(const EditBuffer&) = delete;
        ~EditBuffer();

        /// Plusieurs lignes (`\n` conserve) ou une seule (`\n` devient espace).
        void SetMultiline(bool multiline) { m_multiline = multiline; }
        [[nodiscard]] bool Multiline() const { return m_multiline; }
        /// Longueur maximale en octets.
        void SetMaxLength(std::size_t length);
        [[nodiscard]] std::size_t MaxLength() const { return m_max_length; }
        /**
         * @brief Saisie masquee : pas de copie ni de coupe, tampon reserve
         *        d'emblee (aucune reallocation ne laisse de copie dans le tas)
         *        et efface a la destruction.
         */
        void SetSecret(bool secret);
        [[nodiscard]] bool Secret() const { return m_secret; }
        void SetReadOnly(bool read_only) { m_read_only = read_only; }
        [[nodiscard]] bool ReadOnly() const { return m_read_only; }

        [[nodiscard]] aura::kernel::lib::StringView Text() const { return m_text.View(); }
        [[nodiscard]] std::size_t Size() const { return m_text.GetLength(); }
        [[nodiscard]] bool Empty() const { return m_text.IsEmpty(); }

        [[nodiscard]] std::size_t Cursor() const { return m_cursor; }
        [[nodiscard]] std::size_t Anchor() const { return m_anchor; }
        [[nodiscard]] bool HasSelection() const { return m_cursor != m_anchor; }
        [[nodiscard]] std::size_t SelectionStart() const { return m_cursor < m_anchor ? m_cursor : m_anchor; }
        [[nodiscard]] std::size_t SelectionEnd() const { return m_cursor < m_anchor ? m_anchor : m_cursor; }
        [[nodiscard]] aura::kernel::lib::StringView Selection() const;

        /// Remplace tout le texte ; curseur en fin, sans selection.
        void SetText(aura::kernel::lib::StringView text);
        void Clear();
        /// Met le tampon a zero puis vide le texte (mot de passe).
        void Wipe();

        /// Place le curseur ; `extend` garde l'ancre (selection).
        void SetCursor(std::size_t position, bool extend = false);
        void Select(std::size_t anchor, std::size_t cursor);
        void SelectAll();
        void ClearSelection() { m_anchor = m_cursor; }
        /// Selectionne le mot sous `position` (double clic).
        void SelectWordAt(std::size_t position);

        /// Insere a la place de la selection. Les caracteres de controle sont
        /// filtres, Tab devient des espaces. @returns `false` si rien n'entre.
        bool Insert(aura::kernel::lib::StringView text);
        bool InsertCodepoint(std::uint32_t codepoint);
        /// Supprime la selection, ou le caractere (mot) avant le curseur.
        bool Backspace(bool word = false);
        /// Supprime la selection, ou le caractere (mot) apres le curseur.
        bool Delete(bool word = false);
        bool DeleteSelection();

        void MoveLeft(bool extend, bool word = false);
        void MoveRight(bool extend, bool word = false);
        void MoveHome(bool extend);
        void MoveEnd(bool extend);
        /// @returns `false` si le curseur est deja sur la premiere ligne.
        bool MoveUp(bool extend);
        /// @returns `false` si le curseur est deja sur la derniere ligne.
        bool MoveDown(bool extend);

        // --- Geometrie des lignes (positions en octets, colonnes en caracteres) ---
        [[nodiscard]] std::size_t LineStart(std::size_t position) const;
        [[nodiscard]] std::size_t LineEnd(std::size_t position) const;
        [[nodiscard]] std::size_t LineIndex(std::size_t position) const;
        [[nodiscard]] std::size_t LineCount() const;
        /// Colonne (en points de code) de `position` dans sa ligne.
        [[nodiscard]] std::size_t Column(std::size_t position) const;
        /// Position de la colonne `column` de la ligne commencant a `line_start`.
        [[nodiscard]] std::size_t PositionInLine(std::size_t line_start, std::size_t column) const;
        /// Debut de la ligne numero `line` (0 = premiere).
        [[nodiscard]] std::size_t LineStartAt(std::size_t line) const;

        void Copy() const;
        bool Cut();
        bool Paste();

        // --- Annuler / retablir ---
        void SetUndoEnabled(bool enabled);
        [[nodiscard]] bool UndoEnabled() const { return m_undo_enabled; }
        [[nodiscard]] bool CanUndo() const { return !m_undo.IsEmpty(); }
        [[nodiscard]] bool CanRedo() const { return !m_redo.IsEmpty(); }
        bool Undo();
        bool Redo();
        void ClearHistory();
        /// La prochaine modification ouvre une nouvelle etape (pas de fusion).
        void BreakUndoGroup() { m_break_group = true; }

        /**
         * @brief Remplace l'intervalle [start, end) par `text`, tel quel (sans
         *        filtrage), en une seule etape d'annulation. Le curseur se place
         *        apres le texte insere. @returns `false` si lecture seule ou si
         *        le resultat depasserait la longueur maximale.
         */
        bool Replace(std::size_t start, std::size_t end, aura::kernel::lib::StringView text);

        // --- Operations sur les lignes de la selection (ou du curseur) ---
        /// Premiere et derniere ligne touchees : [first, last) en octets, la
        /// derniere ligne sans son `\n`. Une selection qui finit en colonne 0
        /// n'inclut pas cette ligne.
        void SelectedLines(std::size_t& first, std::size_t& last) const;
        /// Ajoute `unit` en tete de chaque ligne non vide (toutes si une seule).
        bool IndentLines(aura::kernel::lib::StringView unit);
        /// Retire jusqu'a `width` espaces (ou une tabulation) en tete de ligne.
        bool DedentLines(std::size_t width);
        /// Met en commentaire avec `prefix` (ex. `//`, `#`) a l'indentation minimale.
        bool CommentLines(aura::kernel::lib::StringView prefix);
        /// Retire `prefix` (et l'espace qui le suit) des lignes qui le portent.
        bool UncommentLines(aura::kernel::lib::StringView prefix);
        /// Decommente si toutes les lignes non vides sont commentees, sinon commente.
        bool ToggleComment(aura::kernel::lib::StringView prefix);
        /// Vrai si toutes les lignes non vides de la selection commencent par `prefix`.
        [[nodiscard]] bool LinesCommented(aura::kernel::lib::StringView prefix) const;

        /// Gestion clavier standard (voir le tableau de l'en-tete).
        Outcome HandleEvent(const Event& event);

        /// Change a chaque modification du texte (cache de coloration...).
        [[nodiscard]] std::uint32_t Revision() const { return m_revision; }

    private:
        [[nodiscard]] std::size_t Previous(std::size_t position) const;
        [[nodiscard]] std::size_t Next(std::size_t position) const;
        [[nodiscard]] std::size_t PreviousWord(std::size_t position) const;
        [[nodiscard]] std::size_t NextWord(std::size_t position) const;
        [[nodiscard]] std::size_t Boundary(std::size_t position) const;
        void Changed();

        enum class EditKind : std::uint8_t { Other, Typing, Backspace, Delete };
        struct EditRecord {
            std::size_t position = 0;
            aura::kernel::lib::String removed{};
            aura::kernel::lib::String inserted{};
            std::size_t cursor_before = 0;
            std::size_t anchor_before = 0;
            EditKind kind = EditKind::Other;
        };
        /// Seule ecriture du texte : enregistre l'etape d'annulation.
        void Apply(std::size_t start, std::size_t length, aura::kernel::lib::StringView text, EditKind kind);
        void Record(std::size_t start, aura::kernel::lib::StringView removed,
                    aura::kernel::lib::StringView inserted, EditKind kind);
        void TrimHistory();
        /// Reecrit les lignes [first, last) par `transform(line, out)` en une etape.
        template <typename Transform>
        bool RewriteLines(Transform&& transform, bool keep_cursor_column);

        aura::kernel::lib::String m_text{};
        std::size_t m_cursor = 0;
        std::size_t m_anchor = 0;
        /// Colonne voulue pour Haut/Bas, conservee a travers les lignes courtes.
        std::size_t m_goal_column = 0;
        bool m_has_goal = false;
        std::size_t m_max_length = 4096;
        bool m_multiline = false;
        bool m_secret = false;
        bool m_read_only = false;
        std::uint32_t m_revision = 0;
        bool m_undo_enabled = false;
        bool m_break_group = true;
        std::size_t m_undo_bytes = 0;
        aura::kernel::lib::Vector<EditRecord> m_undo{};
        aura::kernel::lib::Vector<EditRecord> m_redo{};
    };

} /* namespace aura::ui */
