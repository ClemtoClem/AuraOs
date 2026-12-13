#pragma once

/**
 * @file doc_view.hpp
 * @brief Vue d'edition d'un document mis en page (texte stylise).
 *
 * Affiche les pages du `doc::Layout` sur fond gris, comme un traitement de
 * texte : ce qui est vu est ce que l'export PDF imprime (memes positions,
 * calculees avec les metriques des polices PDF standard). Les glyphes viennent
 * des polices embarquees (DejaVu Sans, DejaVu Sans Mono, Linux Biolinum) ; le
 * gras et l'italique sont synthetises.
 *
 * ## Edition
 * - Curseur et selection (clavier, souris, double clic : mot).
 * - Saisie avec le style en attente (Ctrl+B/I/U sans selection).
 * - Entree coupe le paragraphe ; Tab passe a la cellule suivante d'un
 *   tableau (et ajoute une ligne apres la derniere).
 * - Annuler/retablir par instantanes du document (100 etapes au plus) ; la
 *   frappe continue forme une seule etape jusqu'a l'espace suivant.
 * - Copier/couper/coller en texte brut par le presse-papiers.
 */

#include <cstddef>
#include <cstdint>

#include "doc/document.hpp"
#include "doc/layout.hpp"
#include "gfx/font.hpp"
#include "ui/widgets/base.hpp"

namespace aura::editor {

	class DocumentView : public ui::Widget {
	public:
		static constexpr std::size_t MAX_UNDO = 100;
		static constexpr std::int32_t MIN_ZOOM = 25;
		static constexpr std::int32_t MAX_ZOOM = 400;

		DocumentView();
		~DocumentView() override;

		[[nodiscard]] doc::Document& Document() { return m_document; }
		[[nodiscard]] const doc::Document& Document() const { return m_document; }
		[[nodiscard]] const doc::Layout& Layout() const { return m_layout; }

		/// Apres un remplacement complet du document (chargement, nouveau) :
		/// curseur au debut, historique vide, document non modifie.
		void Loaded();

		[[nodiscard]] bool IsModified() const { return m_modified; }
		void ClearModified() { m_modified = false; }
		/// Incremente a chaque changement visible (contenu, curseur, zoom).
		[[nodiscard]] std::uint32_t Revision() const { return m_revision; }

		// --- Curseur et selection ---
		[[nodiscard]] const doc::Position& Caret() const { return m_caret; }
		[[nodiscard]] const doc::Position& Anchor() const { return m_anchor; }
		[[nodiscard]] bool HasSelection() const { return !(m_caret == m_anchor); }
		void SetCaret(const doc::Position& position, bool extend = false);
		void SelectAll();
		/// Numero (base 0) de la page du curseur.
		[[nodiscard]] std::uint32_t CaretPage() const;

		// --- Historique ---
		[[nodiscard]] bool CanUndo() const { return m_undo_count != 0; }
		[[nodiscard]] bool CanRedo() const { return m_redo_count != 0; }
		bool Undo();
		bool Redo();

		// --- Presse-papiers (texte brut) ---
		void Copy() const;
		bool Cut();
		bool Paste();
		bool InsertText(aura::kernel::lib::StringView text);

		// --- Mise en forme des caracteres (selection ou style en attente) ---
		/// Style au curseur (le style en attente s'il y en a un).
		[[nodiscard]] doc::CharStyle CurrentStyle() const;
		[[nodiscard]] bool FlagActive(std::uint8_t flag) const;
		void ToggleFlag(std::uint8_t flag);
		void SetFontFamily(doc::FontFamily family);
		void SetPointSize(doc::Cp size);
		/// Taille effective au curseur (style ou paragraphe), en Cp.
		[[nodiscard]] doc::Cp EffectiveSize() const;
		void SetColor(std::uint32_t rgba);
		void SetHighlight(std::uint32_t rgba);
		void ClearFormatting();

		// --- Paragraphes ---
		[[nodiscard]] doc::ParagraphKind CurrentKind() const;
		[[nodiscard]] doc::Align CurrentAlign() const;
		[[nodiscard]] doc::ListKind CurrentList() const;
		void SetKind(doc::ParagraphKind kind);
		void SetAlign(doc::Align align);
		void ToggleList(doc::ListKind list);

		// --- Objets ---
		bool InsertTable(std::uint16_t rows, std::uint16_t columns);
		bool InsertPicture(std::uint32_t width, std::uint32_t height, std::uint8_t* rgba);
		bool InsertPageBreak();
		bool InsertContents();
		[[nodiscard]] bool InTable() const;
		bool AddRow(bool below);
		bool AddColumn(bool right);
		bool RemoveRow();
		bool RemoveColumn();
		void SetPage(const doc::PageSetup& page);
		void SetTitle(aura::kernel::lib::StringView title);

		// --- Affichage ---
		/// Zoom en pour cent ; 0 : pleine largeur.
		void SetZoom(std::int32_t percent);
		[[nodiscard]] std::int32_t Zoom() const { return m_fit ? 0 : m_zoom; }
		[[nodiscard]] std::int32_t EffectiveZoom() const { return m_zoom; }

		void Draw(gfx::Canvas& canvas, const ui::Theme& theme) override;
		bool OnEvent(const ui::Event& event) override;
		[[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;


	private:
		struct Snapshot {
			doc::Vector<doc::Block> blocks{};
			doc::Vector<doc::CharStyle> styles{};
			doc::PageSetup page{};
			doc::String title{};
			doc::Position caret{};
			doc::Position anchor{};
		};
		enum class EditKind : std::uint8_t { None, Typing, Erasing, Other };

		// Historique
		[[nodiscard]] Snapshot* Capture() const;
		void Restore(Snapshot& snapshot);
		void Checkpoint(EditKind kind);
		static void Push(Snapshot** stack, std::size_t& count, Snapshot* snapshot);
		static void ClearStack(Snapshot** stack, std::size_t& count);

		// Edition
		void Changed();
		bool EraseSelection();
		void Ordered(doc::Position& from, doc::Position& to) const;
		void Moved(bool keep_goal = false);
		void MoveVertical(bool down, bool extend);
		void MovePage(bool down, bool extend);
		void SelectWord(const doc::Position& position);
		bool NextCell(bool backward);
		bool Type(std::uint32_t codepoint);
		bool HandleKey(const ui::Event& event);

		// Geometrie ecran
		void UpdateZoom();
		[[nodiscard]] std::int64_t ToPx(doc::Cp value) const;
		[[nodiscard]] doc::Cp FromPx(std::int64_t pixels) const;
		[[nodiscard]] std::int32_t PageWidthPx() const;
		[[nodiscard]] std::int32_t PageHeightPx() const;
		[[nodiscard]] std::int32_t PageLeft() const;
		[[nodiscard]] std::int64_t PageTop(std::uint32_t page) const;
		[[nodiscard]] std::int64_t ContentHeight() const;
		void ClampScroll();
		void EnsureCaretVisible();
		[[nodiscard]] doc::Position HitTest(gfx::Point<std::int32_t> point) const;

		// Dessin
		void DrawPage(gfx::Canvas& canvas, std::uint32_t page, std::int32_t left, std::int32_t top);
		void DrawSelection(gfx::Canvas& canvas, std::uint32_t page, std::int32_t left, std::int32_t top);
		void DrawRun(gfx::Canvas& canvas, std::uint32_t page, const doc::LaidRun& run, std::int32_t left,
					 std::int32_t top);
		void DrawImage(gfx::Canvas& canvas, const doc::LaidImage& image, std::int32_t left, std::int32_t top);
		void DrawGlyph(gfx::Canvas& canvas, gfx::Font& font, std::uint32_t codepoint, std::int32_t size,
					   std::int32_t x, std::int32_t baseline, std::uint32_t rgba, bool bold, bool italic);
		[[nodiscard]] gfx::Font* FontFor(doc::FontFamily family);

		doc::Document m_document{};
		doc::Layout m_layout{};

		doc::Position m_caret{};
		doc::Position m_anchor{};
		doc::Cp m_goal_x = -1;
		bool m_pending = false;
		doc::CharStyle m_pending_style{};

		Snapshot* m_undo[MAX_UNDO]{};
		Snapshot* m_redo[MAX_UNDO]{};
		std::size_t m_undo_count = 0;
		std::size_t m_redo_count = 0;
		EditKind m_last_edit = EditKind::None;

		gfx::Font m_fonts[3];
		bool m_fonts_tried[3]{};
		/// Taille de rendu (pour mille de la taille du texte) qui donne aux
		/// glyphes la largeur des metriques standard : voir FontFor.
		std::int32_t m_font_scale[3]{1000, 1000, 1000};

		bool m_modified = false;
		std::uint32_t m_revision = 1;
		std::int32_t m_zoom = 100;
		bool m_fit = true;
		std::int64_t m_scroll_y = 0;
		std::int32_t m_scroll_x = 0;
		bool m_follow_caret = false;
		bool m_dragging = false;
		std::uint64_t m_last_click_ms = 0;
		gfx::Rect<std::int32_t> m_clip{};
	};

} /* namespace aura::editor */
