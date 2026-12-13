#include "editor/doc_view.hpp"

#include "doc/metrics.hpp"
#include "gfx/font_system.hpp"
#include "runtime/clipboard.hpp"
#include "sys/abi.hpp"

namespace aura::editor {

    using aura::kernel::lib::String;
    using aura::kernel::lib::StringView;

    namespace {

        constexpr std::int32_t PAGE_GAP = 18;
        constexpr std::int32_t DESK_MARGIN = 20;
        constexpr std::uint64_t DOUBLE_CLICK_MS = 400;
        /// Taille totale approximative des instantanes conserves.
        constexpr std::size_t MAX_UNDO_BYTES = 24u * 1024u * 1024u;

        const char* const FONT_FILES[3] = {"DejaVuSans.ttf", "LinBiolinum_R.otf", "DejaVuSansMono.ttf"};
        constexpr doc::FontFamily FONT_FAMILIES[3] = {doc::FontFamily::Sans, doc::FontFamily::Serif,
                                                      doc::FontFamily::Mono};

        /**
         * Taille de rendu, pour mille de la taille du texte, qui donne aux
         * glyphes de `font` la largeur des metriques standard de `family`
         * (Helvetica, Times, Courier) qui placent les caracteres.
         *
         * La taille d'une police du systeme est la hauteur de sa ligne et non
         * son em : on compare donc les avances reelles des minuscules a leurs
         * largeurs standard plutot que de supposer un rapport fixe.
         */
        [[nodiscard]] std::int32_t CalibrateScale(gfx::Font& font, doc::FontFamily family) {
            constexpr std::int32_t PROBE = 200;          // pixels, sous FONT_MAX_SIZE
            constexpr doc::Cp PROBE_SIZE = 100 * doc::POINT;
            const doc::FontId standard = doc::FontFor(family, false, false);
            std::int64_t actual = 0;
            std::int64_t expected = 0;
            for (std::uint32_t codepoint = 'a'; codepoint <= 'z'; ++codepoint) {
                actual += font.Advance(static_cast<char32_t>(codepoint), PROBE);
                expected += doc::CharWidth(standard, codepoint, PROBE_SIZE);
            }
            if (actual <= 0 || expected <= 0) return 1000;
            const std::int64_t scale = PROBE * expected * 1000 / (PROBE_SIZE * actual);
            if (scale < 500 || scale > 2000) return 1000;
            return static_cast<std::int32_t>(scale);
        }

        [[nodiscard]] bool IsWordByte(char character) {
            const auto byte = static_cast<unsigned char>(character);
            return byte >= 0x80 || (byte >= '0' && byte <= '9') || (byte >= 'a' && byte <= 'z') ||
                   (byte >= 'A' && byte <= 'Z') || byte == '_';
        }

        [[nodiscard]] std::size_t ParagraphBytes(const doc::Paragraph& paragraph) {
            return paragraph.text.GetLength() * 2 + sizeof(doc::Paragraph);
        }

        [[nodiscard]] std::size_t SnapshotBytes(const doc::Document& document) {
            std::size_t bytes = document.styles.GetSize() * sizeof(doc::CharStyle);
            for (const doc::Block& block : document.blocks) {
                bytes += sizeof(doc::Block) + ParagraphBytes(block.paragraph);
                for (const doc::Paragraph& cell : block.table.cells) bytes += ParagraphBytes(cell);
            }
            return bytes;
        }

        [[nodiscard]] std::uint32_t Blend(std::uint32_t pixel, std::uint32_t rgb, std::uint32_t alpha) {
            const std::uint32_t inverse = 255 - alpha;
            const std::uint32_t r = (((pixel >> 16) & 0xFF) * inverse + ((rgb >> 16) & 0xFF) * alpha + 127) / 255;
            const std::uint32_t g = (((pixel >> 8) & 0xFF) * inverse + ((rgb >> 8) & 0xFF) * alpha + 127) / 255;
            const std::uint32_t b = ((pixel & 0xFF) * inverse + (rgb & 0xFF) * alpha + 127) / 255;
            return (r << 16) | (g << 8) | b;
        }

        [[nodiscard]] gfx::Color ColorOf(std::uint32_t rgba) {
            return gfx::Color::Rgba(static_cast<std::uint8_t>(rgba >> 24), static_cast<std::uint8_t>(rgba >> 16),
                                    static_cast<std::uint8_t>(rgba >> 8), static_cast<std::uint8_t>(rgba));
        }

        [[nodiscard]] std::int32_t Clamp32(std::int64_t value) {
            if (value > 0x3FFFFFFF) return 0x3FFFFFFF;
            if (value < -0x3FFFFFFF) return -0x3FFFFFFF;
            return static_cast<std::int32_t>(value);
        }

    } /* namespace */

    DocumentView::DocumentView() {
        m_focusable = true;
        m_layout.Build(m_document);
    }

    DocumentView::~DocumentView() {
        ClearStack(m_undo, m_undo_count);
        ClearStack(m_redo, m_redo_count);
        for (gfx::Font& font : m_fonts) font.Release();
    }

    // ------------------------------------------------------------------
    // Etat
    // ------------------------------------------------------------------

    void DocumentView::Loaded() {
        ClearStack(m_undo, m_undo_count);
        ClearStack(m_redo, m_redo_count);
        m_caret = m_anchor = m_document.Start();
        m_pending = false;
        m_goal_x = -1;
        m_last_edit = EditKind::None;
        m_scroll_y = 0;
        m_scroll_x = 0;
        m_modified = false;
        m_layout.Build(m_document);
        ++m_revision;
    }

    void DocumentView::Changed() {
        m_modified = true;
        m_layout.Build(m_document);
        m_caret = m_document.Clamp(m_caret);
        m_anchor = m_document.Clamp(m_anchor);
        m_goal_x = -1;
        m_follow_caret = true;
        ++m_revision;
    }

    void DocumentView::Moved(bool keep_goal) {
        m_pending = false;
        if (!keep_goal) m_goal_x = -1;
        m_last_edit = EditKind::None;
        m_follow_caret = true;
        ++m_revision;
    }

    void DocumentView::SetCaret(const doc::Position& position, bool extend) {
        m_caret = m_document.Clamp(position);
        if (!extend) m_anchor = m_caret;
        Moved();
    }

    void DocumentView::SelectAll() {
        m_anchor = m_document.Start();
        m_caret = m_document.End();
        Moved();
    }

    std::uint32_t DocumentView::CaretPage() const {
        std::uint32_t page = 0;
        std::uint32_t line = 0;
        return m_layout.Find(m_caret, page, line) ? page : 0;
    }

    void DocumentView::Ordered(doc::Position& from, doc::Position& to) const {
        from = m_anchor;
        to = m_caret;
        if (doc::Before(to, from)) {
            from = m_caret;
            to = m_anchor;
        }
    }

    // ------------------------------------------------------------------
    // Historique
    // ------------------------------------------------------------------

    DocumentView::Snapshot* DocumentView::Capture() const {
        auto* snapshot = new Snapshot{};
        if (snapshot == nullptr) return nullptr;
        snapshot->blocks = m_document.blocks;
        snapshot->styles = m_document.styles;
        snapshot->page = m_document.page;
        snapshot->title = m_document.title;
        snapshot->caret = m_caret;
        snapshot->anchor = m_anchor;
        return snapshot;
    }

    void DocumentView::Restore(Snapshot& snapshot) {
        m_document.blocks = static_cast<doc::Vector<doc::Block>&&>(snapshot.blocks);
        m_document.styles = static_cast<doc::Vector<doc::CharStyle>&&>(snapshot.styles);
        m_document.page = snapshot.page;
        m_document.title = static_cast<String&&>(snapshot.title);
        m_caret = snapshot.caret;
        m_anchor = snapshot.anchor;
    }

    void DocumentView::Push(Snapshot** stack, std::size_t& count, Snapshot* snapshot) {
        if (snapshot == nullptr) return;
        if (count == MAX_UNDO) {
            delete stack[0];
            for (std::size_t index = 1; index < count; ++index) stack[index - 1] = stack[index];
            --count;
        }
        stack[count++] = snapshot;
    }

    void DocumentView::ClearStack(Snapshot** stack, std::size_t& count) {
        for (std::size_t index = 0; index < count; ++index) {
            delete stack[index];
            stack[index] = nullptr;
        }
        count = 0;
    }

    void DocumentView::Checkpoint(EditKind kind) {
        const bool merge = kind != EditKind::Other && kind == m_last_edit && m_undo_count != 0;
        m_last_edit = kind;
        if (merge) return;
        ClearStack(m_redo, m_redo_count);
        // Un document volumineux garde moins d'etapes.
        const std::size_t bytes = SnapshotBytes(m_document);
        while (m_undo_count != 0 && bytes * (m_undo_count + 1) > MAX_UNDO_BYTES) {
            delete m_undo[0];
            for (std::size_t index = 1; index < m_undo_count; ++index) m_undo[index - 1] = m_undo[index];
            --m_undo_count;
        }
        if (bytes > MAX_UNDO_BYTES) return;
        Push(m_undo, m_undo_count, Capture());
    }

    bool DocumentView::Undo() {
        if (m_undo_count == 0) return false;
        Push(m_redo, m_redo_count, Capture());
        Snapshot* snapshot = m_undo[--m_undo_count];
        m_undo[m_undo_count] = nullptr;
        Restore(*snapshot);
        delete snapshot;
        m_last_edit = EditKind::None;
        m_pending = false;
        Changed();
        return true;
    }

    bool DocumentView::Redo() {
        if (m_redo_count == 0) return false;
        Push(m_undo, m_undo_count, Capture());
        Snapshot* snapshot = m_redo[--m_redo_count];
        m_redo[m_redo_count] = nullptr;
        Restore(*snapshot);
        delete snapshot;
        m_last_edit = EditKind::None;
        m_pending = false;
        Changed();
        return true;
    }

    // ------------------------------------------------------------------
    // Edition du texte
    // ------------------------------------------------------------------

    bool DocumentView::EraseSelection() {
        if (!HasSelection()) return false;
        doc::Position from;
        doc::Position to;
        Ordered(from, to);
        const bool erased = m_document.Erase(from, to);
        m_caret = m_anchor = from;
        return erased;
    }

    bool DocumentView::InsertText(StringView text) {
        if (text.Empty()) return false;
        Checkpoint(EditKind::Other);
        (void)EraseSelection();
        const std::uint8_t style = m_pending ? m_document.Intern(m_pending_style) : m_document.StyleBefore(m_caret);
        const bool inserted = m_document.InsertText(m_caret, text, style);
        m_anchor = m_caret;
        Changed();
        return inserted;
    }

    bool DocumentView::Type(std::uint32_t codepoint) {
        aura::kernel::lib::BasicText<8> encoded;
        encoded.AppendCodepoint(codepoint);
        // Un mot tape forme une etape d'annulation ; l'espace en ouvre une autre.
        Checkpoint(HasSelection() || codepoint == ' ' ? EditKind::Other : EditKind::Typing);
        if (codepoint == ' ') m_last_edit = EditKind::Typing;
        const bool had_pending = m_pending;
        const doc::CharStyle pending = m_pending_style;
        (void)EraseSelection();
        const std::uint8_t style = had_pending ? m_document.Intern(pending) : m_document.StyleBefore(m_caret);
        const bool inserted = m_document.InsertText(m_caret, encoded.View(), style);
        m_anchor = m_caret;
        m_pending = had_pending;
        m_pending_style = pending;
        const EditKind kind = m_last_edit;
        Changed();
        m_last_edit = kind;
        return inserted;
    }

    void DocumentView::Copy() const {
        if (!HasSelection()) return;
        doc::Position from = m_anchor;
        doc::Position to = m_caret;
        if (doc::Before(to, from)) {
            from = m_caret;
            to = m_anchor;
        }
        String text;
        m_document.PlainText(from, to, text);
        aura::runtime::Clipboard::Shared().Set(text.View());
    }

    bool DocumentView::Cut() {
        if (!HasSelection()) return false;
        Copy();
        Checkpoint(EditKind::Other);
        (void)EraseSelection();
        Changed();
        return true;
    }

    bool DocumentView::Paste() {
        const StringView text = aura::runtime::Clipboard::Shared().Get();
        return InsertText(text);
    }

    // ------------------------------------------------------------------
    // Mise en forme
    // ------------------------------------------------------------------

    doc::CharStyle DocumentView::CurrentStyle() const {
        if (m_pending) return m_pending_style;
        if (HasSelection()) {
            doc::Position from = doc::Before(m_caret, m_anchor) ? m_caret : m_anchor;
            const doc::Paragraph* paragraph = m_document.ParagraphAt(from);
            if (paragraph != nullptr && from.offset < paragraph->Size()) {
                return m_document.Style(paragraph->StyleAt(from.offset));
            }
        }
        return m_document.Style(m_document.StyleBefore(m_caret));
    }

    bool DocumentView::FlagActive(std::uint8_t flag) const {
        if (m_pending || !HasSelection()) return (CurrentStyle().flags & flag) != 0;
        doc::Position from = doc::Before(m_caret, m_anchor) ? m_caret : m_anchor;
        doc::Position to = doc::Before(m_caret, m_anchor) ? m_anchor : m_caret;
        return m_document.RangeHasFlag(from, to, flag);
    }

    void DocumentView::ToggleFlag(std::uint8_t flag) {
        const bool active = FlagActive(flag);
        if (!HasSelection()) {
            m_pending_style = CurrentStyle();
            m_pending_style.flags = static_cast<std::uint8_t>(active ? (m_pending_style.flags & ~flag)
                                                                     : (m_pending_style.flags | flag));
            m_pending = true;
            ++m_revision;
            return;
        }
        Checkpoint(EditKind::Other);
        doc::Position from;
        doc::Position to;
        Ordered(from, to);
        m_document.ChangeStyle(from, to, [&](doc::CharStyle& style) {
            style.flags = static_cast<std::uint8_t>(active ? (style.flags & ~flag) : (style.flags | flag));
        });
        Changed();
    }

    void DocumentView::SetFontFamily(doc::FontFamily family) {
        if (!HasSelection()) {
            m_pending_style = CurrentStyle();
            m_pending_style.font = family;
            m_pending = true;
            ++m_revision;
            return;
        }
        Checkpoint(EditKind::Other);
        doc::Position from;
        doc::Position to;
        Ordered(from, to);
        m_document.ChangeStyle(from, to, [&](doc::CharStyle& style) { style.font = family; });
        Changed();
    }

    void DocumentView::SetPointSize(doc::Cp size) {
        if (size < 4 * doc::POINT) size = 4 * doc::POINT;
        if (size > 144 * doc::POINT) size = 144 * doc::POINT;
        if (!HasSelection()) {
            m_pending_style = CurrentStyle();
            m_pending_style.size = size;
            m_pending = true;
            ++m_revision;
            return;
        }
        Checkpoint(EditKind::Other);
        doc::Position from;
        doc::Position to;
        Ordered(from, to);
        m_document.ChangeStyle(from, to, [&](doc::CharStyle& style) { style.size = size; });
        Changed();
    }

    doc::Cp DocumentView::EffectiveSize() const {
        const doc::CharStyle style = CurrentStyle();
        if (style.size != 0) return style.size;
        return doc::LookOf(CurrentKind()).size;
    }

    void DocumentView::SetColor(std::uint32_t rgba) {
        if (!HasSelection()) {
            m_pending_style = CurrentStyle();
            m_pending_style.color = rgba;
            m_pending = true;
            ++m_revision;
            return;
        }
        Checkpoint(EditKind::Other);
        doc::Position from;
        doc::Position to;
        Ordered(from, to);
        m_document.ChangeStyle(from, to, [&](doc::CharStyle& style) { style.color = rgba; });
        Changed();
    }

    void DocumentView::SetHighlight(std::uint32_t rgba) {
        if (!HasSelection()) {
            m_pending_style = CurrentStyle();
            m_pending_style.highlight = rgba;
            m_pending = true;
            ++m_revision;
            return;
        }
        Checkpoint(EditKind::Other);
        doc::Position from;
        doc::Position to;
        Ordered(from, to);
        m_document.ChangeStyle(from, to, [&](doc::CharStyle& style) { style.highlight = rgba; });
        Changed();
    }

    void DocumentView::ClearFormatting() {
        if (!HasSelection()) {
            m_pending_style = doc::CharStyle{};
            m_pending = true;
            ++m_revision;
            return;
        }
        Checkpoint(EditKind::Other);
        doc::Position from;
        doc::Position to;
        Ordered(from, to);
        m_document.ChangeStyle(from, to, [](doc::CharStyle& style) { style = doc::CharStyle{}; });
        Changed();
    }

    doc::ParagraphKind DocumentView::CurrentKind() const {
        const doc::Paragraph* paragraph = m_document.ParagraphAt(m_caret);
        return paragraph != nullptr ? paragraph->kind : doc::ParagraphKind::Normal;
    }

    doc::Align DocumentView::CurrentAlign() const {
        const doc::Paragraph* paragraph = m_document.ParagraphAt(m_caret);
        return paragraph != nullptr ? paragraph->align : doc::Align::Left;
    }

    doc::ListKind DocumentView::CurrentList() const {
        const doc::Paragraph* paragraph = m_document.ParagraphAt(m_caret);
        return paragraph != nullptr ? paragraph->list : doc::ListKind::None;
    }

    void DocumentView::SetKind(doc::ParagraphKind kind) {
        Checkpoint(EditKind::Other);
        m_document.ChangeParagraphs(m_anchor, m_caret, [&](doc::Paragraph& paragraph) { paragraph.kind = kind; });
        Changed();
    }

    void DocumentView::SetAlign(doc::Align align) {
        Checkpoint(EditKind::Other);
        m_document.ChangeParagraphs(m_anchor, m_caret, [&](doc::Paragraph& paragraph) { paragraph.align = align; });
        Changed();
    }

    void DocumentView::ToggleList(doc::ListKind list) {
        const doc::ListKind target = CurrentList() == list ? doc::ListKind::None : list;
        Checkpoint(EditKind::Other);
        m_document.ChangeParagraphs(m_anchor, m_caret, [&](doc::Paragraph& paragraph) { paragraph.list = target; });
        Changed();
    }

    // ------------------------------------------------------------------
    // Objets
    // ------------------------------------------------------------------

    bool DocumentView::InsertTable(std::uint16_t rows, std::uint16_t columns) {
        Checkpoint(EditKind::Other);
        (void)EraseSelection();
        const bool inserted = m_document.InsertTable(m_caret, rows, columns);
        m_anchor = m_caret;
        Changed();
        return inserted;
    }

    bool DocumentView::InsertPicture(std::uint32_t width, std::uint32_t height, std::uint8_t* rgba) {
        Checkpoint(EditKind::Other);
        const std::uint32_t id = m_document.AddPicture(width, height, rgba);
        if (id == 0) return false;
        (void)EraseSelection();
        // 0,75 pt par pixel (96 points par pouce a l'ecran) ; la mise en page
        // reduit une image plus large que la colonne.
        const bool inserted = m_document.InsertPicture(m_caret, id, static_cast<doc::Cp>(width) * 75,
                                                       static_cast<doc::Cp>(height) * 75);
        m_anchor = m_caret;
        Changed();
        return inserted;
    }

    bool DocumentView::InsertPageBreak() {
        Checkpoint(EditKind::Other);
        (void)EraseSelection();
        const bool inserted = m_document.InsertPageBreak(m_caret);
        m_anchor = m_caret;
        Changed();
        return inserted;
    }

    bool DocumentView::InsertContents() {
        Checkpoint(EditKind::Other);
        (void)EraseSelection();
        const bool inserted = m_document.InsertContents(m_caret);
        m_anchor = m_caret;
        Changed();
        return inserted;
    }

    bool DocumentView::InTable() const {
        return m_caret.block < m_document.blocks.GetSize() &&
               m_document.blocks[m_caret.block].kind == doc::BlockKind::Table;
    }

    bool DocumentView::AddRow(bool below) {
        if (!InTable()) return false;
        Checkpoint(EditKind::Other);
        const bool done = m_document.AddRow(m_caret, below);
        m_anchor = m_caret;
        Changed();
        return done;
    }

    bool DocumentView::AddColumn(bool right) {
        if (!InTable()) return false;
        Checkpoint(EditKind::Other);
        const bool done = m_document.AddColumn(m_caret, right);
        m_anchor = m_caret;
        Changed();
        return done;
    }

    bool DocumentView::RemoveRow() {
        if (!InTable()) return false;
        Checkpoint(EditKind::Other);
        const bool done = m_document.RemoveRow(m_caret);
        m_anchor = m_caret;
        Changed();
        return done;
    }

    bool DocumentView::RemoveColumn() {
        if (!InTable()) return false;
        Checkpoint(EditKind::Other);
        const bool done = m_document.RemoveColumn(m_caret);
        m_anchor = m_caret;
        Changed();
        return done;
    }

    void DocumentView::SetPage(const doc::PageSetup& page) {
        Checkpoint(EditKind::Other);
        m_document.page = page;
        Changed();
    }

    void DocumentView::SetTitle(StringView title) {
        if (m_document.title.View() == title) return;
        Checkpoint(EditKind::Other);
        m_document.title = String{title};
        Changed();
    }

    // ------------------------------------------------------------------
    // Deplacements
    // ------------------------------------------------------------------

    void DocumentView::MoveVertical(bool down, bool extend) {
        if (m_goal_x < 0) {
            std::uint32_t page = 0;
            doc::Cp x = 0;
            doc::Cp top = 0;
            doc::Cp height = 0;
            if (m_layout.Caret(m_document, m_caret, page, x, top, height)) m_goal_x = x;
        }
        bool moved = false;
        const doc::Position target = m_layout.Vertical(m_document, m_caret, m_goal_x < 0 ? 0 : m_goal_x, down, moved);
        if (!moved) {
            m_caret = down ? m_document.End() : m_document.Start();
            m_goal_x = -1;
        } else {
            m_caret = target;
        }
        if (!extend) m_anchor = m_caret;
        Moved(moved);
    }

    void DocumentView::MovePage(bool down, bool extend) {
        std::uint32_t page = 0;
        doc::Cp x = 0;
        doc::Cp top = 0;
        doc::Cp height = 0;
        if (!m_layout.Caret(m_document, m_caret, page, x, top, height)) return;
        const std::int64_t screen = PageTop(page) + ToPx(top);
        const std::int64_t step = m_bounds.height > 60 ? m_bounds.height - 40 : 20;
        const std::int64_t target = down ? screen + step : screen - step;
        m_scroll_y += down ? step : -step;
        ClampScroll();
        // Recherche de la page qui contient l'ordonnee visee.
        std::uint32_t target_page = 0;
        const std::size_t count = m_layout.PageCount();
        while (target_page + 1 < count && PageTop(target_page + 1) <= target) ++target_page;
        const doc::Cp y = FromPx(target - PageTop(target_page));
        m_caret = m_layout.HitTest(m_document, target_page, x, y);
        if (!extend) m_anchor = m_caret;
        Moved();
    }

    void DocumentView::SelectWord(const doc::Position& position) {
        const doc::Paragraph* paragraph = m_document.ParagraphAt(position);
        if (paragraph == nullptr) {
            SetCaret(position);
            return;
        }
        const StringView text = paragraph->text.View();
        std::size_t start = position.offset;
        std::size_t end = position.offset;
        while (start > 0 && IsWordByte(text[start - 1])) --start;
        while (end < text.Size() && IsWordByte(text[end])) ++end;
        if (start == end && end < text.Size()) ++end;
        while (end < text.Size() && doc::IsContinuation(text[end])) ++end;
        m_anchor = doc::Position{position.block, position.cell, static_cast<std::uint32_t>(start)};
        m_caret = doc::Position{position.block, position.cell, static_cast<std::uint32_t>(end)};
        Moved();
    }

    bool DocumentView::NextCell(bool backward) {
        if (!InTable()) return false;
        const doc::Table& table = m_document.blocks[m_caret.block].table;
        const std::uint32_t count = static_cast<std::uint32_t>(table.CellCount());
        if (backward) {
            if (m_caret.cell == 0) return true;
            m_caret = doc::Position{m_caret.block, m_caret.cell - 1, 0};
        } else if (m_caret.cell + 1 < count) {
            m_caret = doc::Position{m_caret.block, m_caret.cell + 1, 0};
        } else {
            // Derniere cellule : une ligne de plus, comme un traitement de texte.
            if (!AddRow(true)) return true;
            m_caret = m_document.Clamp(doc::Position{m_caret.block, count, 0});
        }
        const doc::Paragraph* paragraph = m_document.ParagraphAt(m_caret);
        // La cellule entiere est selectionnee, pour etre remplacee a la frappe.
        m_anchor = m_caret;
        if (paragraph != nullptr) m_caret.offset = static_cast<std::uint32_t>(paragraph->Size());
        Moved();
        return true;
    }

    bool DocumentView::HandleKey(const ui::Event& event) {
        const auto key = static_cast<ui::Key>(event.key);
        const bool shift = event.shift;
        if (event.control && !event.alt) {
            switch (event.key) {
            case 'z':
                if (shift) return Redo() || true;
                return Undo() || true;
            case 'y': return Redo() || true;
            case 'a': SelectAll(); return true;
            case 'c': Copy(); return true;
            case 'x': (void)Cut(); return true;
            case 'v': (void)Paste(); return true;
            case 'b': ToggleFlag(doc::style::BOLD); return true;
            case 'i': ToggleFlag(doc::style::ITALIC); return true;
            case 'u': ToggleFlag(doc::style::UNDERLINE); return true;
            case 'l': SetAlign(doc::Align::Left); return true;
            case 'e': SetAlign(doc::Align::Center); return true;
            case 'r': SetAlign(doc::Align::Right); return true;
            case 'j': SetAlign(doc::Align::Justify); return true;
            default: break;
            }
        }
        switch (key) {
        case ui::Key::Left:
            if (HasSelection() && !shift) {
                doc::Position from;
                doc::Position to;
                Ordered(from, to);
                SetCaret(from);
                return true;
            }
            m_caret = event.control ? m_document.PreviousWord(m_caret) : m_document.Previous(m_caret);
            if (!shift) m_anchor = m_caret;
            Moved();
            return true;
        case ui::Key::Right:
            if (HasSelection() && !shift) {
                doc::Position from;
                doc::Position to;
                Ordered(from, to);
                SetCaret(to);
                return true;
            }
            m_caret = event.control ? m_document.NextWord(m_caret) : m_document.Next(m_caret);
            if (!shift) m_anchor = m_caret;
            Moved();
            return true;
        case ui::Key::Up: MoveVertical(false, shift); return true;
        case ui::Key::Down: MoveVertical(true, shift); return true;
        case ui::Key::Home:
            m_caret = event.control ? m_document.Start() : m_layout.LineStart(m_caret);
            if (!shift) m_anchor = m_caret;
            Moved();
            return true;
        case ui::Key::End:
            m_caret = event.control ? m_document.End() : m_layout.LineEnd(m_caret);
            if (!shift) m_anchor = m_caret;
            Moved();
            return true;
        case ui::Key::PageUp: MovePage(false, shift); return true;
        case ui::Key::PageDown: MovePage(true, shift); return true;
        case ui::Key::Backspace:
            Checkpoint(HasSelection() ? EditKind::Other : EditKind::Erasing);
            {
                const EditKind kind = m_last_edit;
                if (!EraseSelection()) {
                    if (event.control) {
                        doc::Position from = m_document.PreviousWord(m_caret);
                        (void)m_document.Erase(from, m_caret);
                        m_caret = from;
                    } else {
                        (void)m_document.Backspace(m_caret);
                    }
                }
                m_anchor = m_caret;
                Changed();
                m_last_edit = kind;
            }
            return true;
        case ui::Key::Delete:
            Checkpoint(HasSelection() ? EditKind::Other : EditKind::Erasing);
            {
                const EditKind kind = m_last_edit;
                if (!EraseSelection()) {
                    if (event.control) {
                        doc::Position from = m_caret;
                        (void)m_document.Erase(from, m_document.NextWord(m_caret));
                        m_caret = from;
                    } else {
                        (void)m_document.Delete(m_caret);
                    }
                }
                m_anchor = m_caret;
                Changed();
                m_last_edit = kind;
            }
            return true;
        case ui::Key::Enter:
        case ui::Key::KP_Enter:
            Checkpoint(EditKind::Other);
            (void)EraseSelection();
            (void)m_document.Split(m_caret);
            m_anchor = m_caret;
            Changed();
            return true;
        case ui::Key::Tab:
            if (InTable()) return NextCell(shift);
            if (shift) return true;
            return InsertText(StringView{"\t"});
        case ui::Key::Escape:
            if (HasSelection()) {
                m_anchor = m_caret;
                Moved();
                return true;
            }
            return false;
        default: break;
        }
        return false;
    }

    // ------------------------------------------------------------------
    // Geometrie
    // ------------------------------------------------------------------

    void DocumentView::SetZoom(std::int32_t percent) {
        if (percent <= 0) {
            m_fit = true;
        } else {
            m_fit = false;
            m_zoom = percent < MIN_ZOOM ? MIN_ZOOM : (percent > MAX_ZOOM ? MAX_ZOOM : percent);
        }
        UpdateZoom();
        m_follow_caret = true;
        ++m_revision;
    }

    void DocumentView::UpdateZoom() {
        if (!m_fit || m_bounds.width <= 0) return;
        const std::int64_t width = m_layout.PageWidth() > 0 ? m_layout.PageWidth() : 59528;
        const std::int64_t usable = m_bounds.width - 2 * DESK_MARGIN - 12;
        std::int64_t zoom = usable * 30000 / (width * 4);
        if (zoom > 150) zoom = 150;
        if (zoom < MIN_ZOOM) zoom = MIN_ZOOM;
        m_zoom = static_cast<std::int32_t>(zoom);
    }

    std::int64_t DocumentView::ToPx(doc::Cp value) const {
        // 1 pt = 4/3 px a 100 %.
        return static_cast<std::int64_t>(value) * m_zoom * 4 / 30000;
    }

    doc::Cp DocumentView::FromPx(std::int64_t pixels) const {
        return static_cast<doc::Cp>(pixels * 30000 / (static_cast<std::int64_t>(m_zoom) * 4));
    }

    std::int32_t DocumentView::PageWidthPx() const { return Clamp32(ToPx(m_layout.PageWidth())); }
    std::int32_t DocumentView::PageHeightPx() const { return Clamp32(ToPx(m_layout.PageHeight())); }

    std::int32_t DocumentView::PageLeft() const {
        const std::int32_t width = PageWidthPx();
        const std::int32_t space = m_bounds.width - 12 - width;
        const std::int32_t left = space > 2 * DESK_MARGIN ? space / 2 : DESK_MARGIN;
        return m_bounds.x + left - m_scroll_x;
    }

    std::int64_t DocumentView::PageTop(std::uint32_t page) const {
        return static_cast<std::int64_t>(m_bounds.y) + DESK_MARGIN +
               static_cast<std::int64_t>(page) * (PageHeightPx() + PAGE_GAP) - m_scroll_y;
    }

    std::int64_t DocumentView::ContentHeight() const {
        const auto pages = static_cast<std::int64_t>(m_layout.PageCount());
        return 2 * DESK_MARGIN + pages * PageHeightPx() + (pages > 0 ? pages - 1 : 0) * PAGE_GAP;
    }

    void DocumentView::ClampScroll() {
        const std::int64_t maximum = ContentHeight() - m_bounds.height;
        if (m_scroll_y > maximum) m_scroll_y = maximum;
        if (m_scroll_y < 0) m_scroll_y = 0;
        const std::int32_t overflow = PageWidthPx() + 2 * DESK_MARGIN + 12 - m_bounds.width;
        if (m_scroll_x > overflow) m_scroll_x = overflow;
        if (m_scroll_x < 0) m_scroll_x = 0;
    }

    void DocumentView::EnsureCaretVisible() {
        std::uint32_t page = 0;
        doc::Cp x = 0;
        doc::Cp top = 0;
        doc::Cp height = 0;
        if (!m_layout.Caret(m_document, m_caret, page, x, top, height)) return;
        const std::int64_t caret_top = PageTop(page) + ToPx(top);
        const std::int64_t caret_bottom = caret_top + ToPx(height);
        const std::int64_t view_top = m_bounds.y + 8;
        const std::int64_t view_bottom = m_bounds.y + m_bounds.height - 8;
        if (caret_top < view_top) m_scroll_y -= view_top - caret_top;
        else if (caret_bottom > view_bottom) m_scroll_y += caret_bottom - view_bottom;
        const std::int64_t caret_x = PageLeft() + ToPx(x);
        if (caret_x < m_bounds.x + 8) m_scroll_x -= Clamp32(m_bounds.x + 8 - caret_x);
        else if (caret_x > m_bounds.x + m_bounds.width - 20) m_scroll_x += Clamp32(caret_x - (m_bounds.x + m_bounds.width - 20));
        ClampScroll();
    }

    doc::Position DocumentView::HitTest(gfx::Point<std::int32_t> point) const {
        const std::size_t count = m_layout.PageCount();
        if (count == 0) return doc::Position{};
        std::uint32_t page = 0;
        while (page + 1 < count && PageTop(page + 1) - PAGE_GAP / 2 <= point.y) ++page;
        const doc::Cp x = FromPx(point.x - PageLeft());
        const doc::Cp y = FromPx(point.y - PageTop(page));
        return m_layout.HitTest(m_document, page, x, y);
    }

    gfx::Size<std::int32_t> DocumentView::Measure(gfx::Size<std::int32_t> available) const {
        return gfx::Size<std::int32_t>{available.width, available.height > 120 ? available.height : 120};
    }

    // ------------------------------------------------------------------
    // Evenements
    // ------------------------------------------------------------------

    bool DocumentView::OnEvent(const ui::Event& event) {
        if (!m_visible || !m_enabled) return false;
        switch (event.type) {
        case ui::EventType::Wheel:
            if (!m_bounds.Contains(event.position)) return false;
            if (event.control) {
                SetZoom(m_zoom + (event.wheel > 0 ? 10 : -10));
                return true;
            }
            if (event.shift) {
                m_scroll_x -= event.wheel * 48;
            } else {
                m_scroll_y -= event.wheel * 60;
            }
            m_follow_caret = false;
            ClampScroll();
            ++m_revision;
            return true;
        case ui::EventType::MouseDown: {
            if ((event.buttons & ui::LEFT) == 0 || !m_bounds.Contains(event.position)) return false;
            SetFocus(true);
            const doc::Position position = HitTest(event.position);
            const auto now = static_cast<std::uint64_t>(aura::kernel::sys::UptimeMs().value);
            if (!event.shift && now - m_last_click_ms < DOUBLE_CLICK_MS) {
                m_last_click_ms = 0;
                SelectWord(position);
                m_follow_caret = false;
                return true;
            }
            m_last_click_ms = now;
            SetCaret(position, event.shift);
            m_follow_caret = false;
            m_dragging = true;
            return true;
        }
        case ui::EventType::MouseMove:
            if (!m_dragging) return false;
            if ((event.buttons & ui::LEFT) == 0) {
                m_dragging = false;
                return false;
            }
            m_caret = HitTest(event.position);
            if (event.position.y < m_bounds.y) m_scroll_y -= 20;
            if (event.position.y > m_bounds.y + m_bounds.height) m_scroll_y += 20;
            ClampScroll();
            Moved();
            m_follow_caret = false;
            return true;
        case ui::EventType::MouseUp:
            if (!m_dragging) return false;
            m_dragging = false;
            return true;
        case ui::EventType::KeyDown:
            if (!m_focused) return false;
            return HandleKey(event);
        case ui::EventType::Text:
            if (!m_focused || event.control) return false;
            if (event.codepoint < 0x20 || event.codepoint == 0x7F || event.codepoint > 0x10FFFF) return false;
            return Type(event.codepoint);
        default: return false;
        }
    }

    // ------------------------------------------------------------------
    // Dessin
    // ------------------------------------------------------------------

    gfx::Font* DocumentView::FontFor(doc::FontFamily family) {
        std::size_t index = 0;
        if (family == doc::FontFamily::Serif) index = 1;
        if (family == doc::FontFamily::Mono) index = 2;
        if (!m_fonts_tried[index]) {
            m_fonts_tried[index] = true;
            (void)gfx::OpenFont(StringView{FONT_FILES[index]}, m_fonts[index]);
            if (m_fonts[index].IsValid()) m_font_scale[index] = CalibrateScale(m_fonts[index], FONT_FAMILIES[index]);
        }
        if (m_fonts[index].IsValid()) return &m_fonts[index];
        if (index != 0) return FontFor(doc::FontFamily::Sans);
        return nullptr;
    }

    void DocumentView::DrawGlyph(gfx::Canvas& canvas, gfx::Font& font, std::uint32_t codepoint, std::int32_t size,
                                 std::int32_t x, std::int32_t baseline, std::uint32_t rgba, bool bold, bool italic) {
        gfx::GlyphImage image;
        if (!font.Render(static_cast<char32_t>(codepoint), size, image)) return;
        if (image.coverage == nullptr || image.width <= 0 || image.height <= 0) return;
        const std::int32_t top = baseline - font.Baseline(size) + image.top;
        const std::int32_t left = x + image.left;
        const std::int32_t origin_x = canvas.HasViewport() ? canvas.Viewport().x : 0;
        const std::int32_t origin_y = canvas.HasViewport() ? canvas.Viewport().y : 0;
        std::uint32_t* pixels = canvas.Pixels();
        const std::int32_t stride = canvas.Stride();
        const std::uint32_t rgb = rgba >> 8;
        const std::uint32_t opacity = rgba & 0xFF;
        const std::int32_t glyph_baseline = baseline;
        for (std::int32_t row = 0; row < image.height; ++row) {
            const std::int32_t y = top + row;
            if (y < m_clip.y || y >= m_clip.y + m_clip.height) continue;
            // Italique : inclinaison de 1/5 au-dessus de la ligne de base.
            const std::int32_t shear = italic ? (glyph_baseline - y) / 5 : 0;
            const std::uint8_t* line = image.coverage + static_cast<std::size_t>(row) * static_cast<std::size_t>(image.width);
            std::uint32_t* out = pixels + static_cast<std::ptrdiff_t>(y + origin_y) * stride + origin_x;
            const std::int32_t passes = bold ? 2 : 1;
            for (std::int32_t pass = 0; pass < passes; ++pass) {
                for (std::int32_t column = 0; column < image.width; ++column) {
                    const std::uint32_t coverage = line[column];
                    if (coverage == 0) continue;
                    const std::int32_t px = left + column + shear + pass;
                    if (px < m_clip.x || px >= m_clip.x + m_clip.width) continue;
                    const std::uint32_t alpha = coverage * opacity / 255;
                    out[px] = Blend(out[px], rgb, alpha);
                }
            }
        }
    }

    void DocumentView::DrawRun(gfx::Canvas& canvas, std::uint32_t page, const doc::LaidRun& run, std::int32_t left,
                               std::int32_t top) {
        const StringView text = m_layout.RunText(m_document, page, run);
        if (text.Empty()) return;
        const doc::FontFamily family = doc::FontFamilyOf(run.font);
        gfx::Font* font = FontFor(family);
        const std::int64_t nominal = ToPx(run.size);
        std::int64_t size = nominal;
        if (font != nullptr) size = nominal * m_font_scale[static_cast<std::size_t>(font - m_fonts)] / 1000;
        const std::int32_t baseline = top + Clamp32(ToPx(run.baseline));
        if (font == nullptr || size < gfx::FONT_MIN_SIZE) {
            // Trop petit pour etre lu : un trait grise tient lieu de texte.
            const std::int32_t x0 = left + Clamp32(ToPx(run.x));
            const std::int32_t width = Clamp32(ToPx(run.width));
            const std::int32_t height = nominal / 3 > 1 ? static_cast<std::int32_t>(nominal / 3) : 1;
            canvas.FillRectBlend(gfx::Rect<std::int32_t>{x0, baseline - height, width, height},
                                 ColorOf(run.color).WithAlpha(90));
            return;
        }
        if (size > gfx::FONT_MAX_SIZE) size = gfx::FONT_MAX_SIZE;
        const bool bold = doc::FontBold(run.font);
        const bool italic = doc::FontItalic(run.font);
        doc::Cp x = run.x;
        std::size_t index = 0;
        while (index < text.Size()) {
            const std::uint32_t codepoint = doc::DecodeUtf8(text, index);
            const std::int32_t screen_x = left + Clamp32(ToPx(x));
            if (screen_x > m_clip.x + m_clip.width) break;
            if (codepoint > ' ') {
                DrawGlyph(canvas, *font, codepoint, static_cast<std::int32_t>(size), screen_x, baseline, run.color,
                          bold, italic);
            }
            x += doc::CharWidth(run.font, codepoint, run.size) + (codepoint == ' ' ? run.word_spacing : 0);
        }
    }

    void DocumentView::DrawImage(gfx::Canvas& canvas, const doc::LaidImage& image, std::int32_t left,
                                 std::int32_t top) {
        const doc::Picture* picture = m_document.FindPicture(image.picture);
        const gfx::Rect<std::int32_t> box{left + Clamp32(ToPx(image.x)), top + Clamp32(ToPx(image.y)),
                                          Clamp32(ToPx(image.width)), Clamp32(ToPx(image.height))};
        if (box.width <= 0 || box.height <= 0) return;
        if (picture == nullptr || picture->Rgba() == nullptr) {
            canvas.FillRect(box, gfx::Color::Rgb(0xE0E0E0));
            canvas.DrawRect(box, gfx::Color::Rgb(0x909090));
            return;
        }
        const gfx::Rect<std::int32_t> visible = gfx::Rect<std::int32_t>::Intersection(box, m_clip);
        if (visible.Empty()) return;
        const std::int32_t origin_x = canvas.HasViewport() ? canvas.Viewport().x : 0;
        const std::int32_t origin_y = canvas.HasViewport() ? canvas.Viewport().y : 0;
        std::uint32_t* pixels = canvas.Pixels();
        const std::int32_t stride = canvas.Stride();
        const std::uint8_t* rgba = picture->Rgba();
        const std::int64_t width = picture->Width();
        const std::int64_t height = picture->Height();
        for (std::int32_t y = visible.y; y < visible.y + visible.height; ++y) {
            const std::int64_t source_y = (static_cast<std::int64_t>(y - box.y) * height) / box.height;
            std::uint32_t* out = pixels + static_cast<std::ptrdiff_t>(y + origin_y) * stride + origin_x;
            for (std::int32_t x = visible.x; x < visible.x + visible.width; ++x) {
                const std::int64_t source_x = (static_cast<std::int64_t>(x - box.x) * width) / box.width;
                const std::uint8_t* pixel = rgba + (source_y * width + source_x) * 4;
                const std::uint32_t rgb = (static_cast<std::uint32_t>(pixel[0]) << 16) |
                                          (static_cast<std::uint32_t>(pixel[1]) << 8) | pixel[2];
                const std::uint32_t alpha = pixel[3];
                if (alpha == 255) out[x] = rgb;
                else if (alpha != 0) out[x] = Blend(out[x], rgb, alpha);
            }
        }
    }

    void DocumentView::DrawSelection(gfx::Canvas& canvas, std::uint32_t page, std::int32_t left, std::int32_t top) {
        if (!HasSelection()) return;
        doc::Position from;
        doc::Position to;
        Ordered(from, to);
        const doc::LaidPage& laid = m_layout.pages[page];
        const gfx::Color color = gfx::Color::Rgba(0x33, 0x88, 0xFF, 80);
        for (std::size_t index = 0; index < laid.lines.GetSize(); ++index) {
            const doc::LaidLine& line = laid.lines[index];
            const doc::Position start = line.start;
            const doc::Position end{start.block, start.cell, line.object ? start.offset + 1 : line.end};
            // Hors de la selection : la ligne finit avant `from` ou commence apres `to`.
            if (!doc::Before(from, end) && !(line.object && from == start)) continue;
            if (!doc::Before(start, to)) continue;
            doc::Cp x0 = line.x;
            doc::Cp x1 = line.right;
            if (!line.object) {
                const auto line_index = static_cast<std::uint32_t>(index);
                const std::uint32_t first = (from.block == start.block && from.cell == start.cell && from.offset > start.offset)
                                                ? from.offset
                                                : start.offset;
                const bool ends_inside = to.block == start.block && to.cell == start.cell && to.offset <= line.end;
                x0 = m_layout.OffsetX(m_document, page, line_index, first);
                x1 = ends_inside ? m_layout.OffsetX(m_document, page, line_index, to.offset)
                                 : m_layout.OffsetX(m_document, page, line_index, line.content_end) + 300;
                if (x1 <= x0) continue;
            } else {
                x0 = line.left;
            }
            const gfx::Rect<std::int32_t> box{left + Clamp32(ToPx(x0)), top + Clamp32(ToPx(line.top)),
                                              Clamp32(ToPx(x1 - x0)) + 1, Clamp32(ToPx(line.height)) + 1};
            canvas.FillRectBlend(box, color);
        }
    }

    void DocumentView::DrawPage(gfx::Canvas& canvas, std::uint32_t page, std::int32_t left, std::int32_t top) {
        const doc::LaidPage& laid = m_layout.pages[page];
        const gfx::Rect<std::int32_t> sheet{left, top, PageWidthPx(), PageHeightPx()};
        canvas.FillRect(gfx::Rect<std::int32_t>{sheet.x + 3, sheet.y + 3, sheet.width, sheet.height},
                        gfx::Color::Rgba(0, 0, 0, 60));
        canvas.FillRect(sheet, gfx::Color::Rgb(0xFFFFFF));
        canvas.DrawRect(sheet, gfx::Color::Rgb(0xB8BEC8));
        // Marges : coins discrets, comme les traitements de texte.
        const doc::PageSetup& setup = m_document.page;
        const std::int32_t ml = left + Clamp32(ToPx(setup.margin_left));
        const std::int32_t mt = top + Clamp32(ToPx(setup.margin_top));
        const std::int32_t mr = left + Clamp32(ToPx(m_layout.PageWidth() - setup.margin_right));
        const std::int32_t mb = top + Clamp32(ToPx(m_layout.PageHeight() - setup.margin_bottom));
        const gfx::Color corner = gfx::Color::Rgb(0xC8CDD5);
        const std::int32_t tick = 10;
        canvas.DrawLine({ml - tick, mt}, {ml - 2, mt}, corner);
        canvas.DrawLine({ml, mt - tick}, {ml, mt - 2}, corner);
        canvas.DrawLine({mr + 2, mt}, {mr + tick, mt}, corner);
        canvas.DrawLine({mr, mt - tick}, {mr, mt - 2}, corner);
        canvas.DrawLine({ml - tick, mb}, {ml - 2, mb}, corner);
        canvas.DrawLine({ml, mb + 2}, {ml, mb + tick}, corner);
        canvas.DrawLine({mr + 2, mb}, {mr + tick, mb}, corner);
        canvas.DrawLine({mr, mb + 2}, {mr, mb + tick}, corner);

        for (const doc::LaidBox& box : laid.boxes) {
            const gfx::Rect<std::int32_t> rect{left + Clamp32(ToPx(box.x)), top + Clamp32(ToPx(box.y)),
                                               Clamp32(ToPx(box.width)), Clamp32(ToPx(box.height))};
            if (box.fill != 0) {
                gfx::Rect<std::int32_t> fill = rect;
                if (fill.width <= 0) fill.width = 1;
                if (fill.height <= 0) fill.height = 1;
                canvas.FillRectBlend(fill, ColorOf(box.fill));
            }
            if (box.stroke != 0) {
                gfx::Rect<std::int32_t> stroke = rect;
                stroke.width += 1;
                stroke.height += 1;
                canvas.DrawRect(stroke, ColorOf(box.stroke));
            }
        }
        for (const doc::LaidImage& image : laid.images) DrawImage(canvas, image, left, top);
        for (const doc::LaidRun& run : laid.runs) {
            const std::int32_t y = top + Clamp32(ToPx(run.baseline));
            if (y + 64 < m_clip.y || y - 200 > m_clip.y + m_clip.height) continue;
            DrawRun(canvas, page, run, left, top);
        }
        DrawSelection(canvas, page, left, top);
    }

    void DocumentView::Draw(gfx::Canvas& canvas, const ui::Theme& theme) {
        if (!m_visible) return;
        UpdateZoom();
        if (m_follow_caret) {
            m_follow_caret = false;
            EnsureCaretVisible();
        }
        ClampScroll();
        canvas.PushClip(m_bounds);
        canvas.FillRect(m_bounds, theme.palette.background_alt);
        const gfx::Rect<std::int32_t> canvas_rect{0, 0, canvas.Width(), canvas.Height()};
        m_clip = gfx::Rect<std::int32_t>::Intersection(m_bounds, canvas_rect);
        const std::int32_t left = PageLeft();
        const std::int64_t height = PageHeightPx();
        for (std::uint32_t page = 0; page < m_layout.PageCount(); ++page) {
            const std::int64_t top = PageTop(page);
            if (top > m_bounds.y + m_bounds.height) break;
            if (top + height < m_bounds.y) continue;
            DrawPage(canvas, page, left, Clamp32(top));
        }
        // Curseur.
        std::uint32_t page = 0;
        doc::Cp x = 0;
        doc::Cp top = 0;
        doc::Cp caret_height = 0;
        if (m_focused && m_layout.Caret(m_document, m_caret, page, x, top, caret_height)) {
            const std::int32_t cx = left + Clamp32(ToPx(x));
            const std::int32_t cy = Clamp32(PageTop(page) + ToPx(top));
            const std::int32_t ch = Clamp32(ToPx(caret_height));
            canvas.FillRect(gfx::Rect<std::int32_t>{cx, cy, 2, ch > 4 ? ch : 4}, gfx::Color::Rgb(0x1A1A1A));
        }
        // Barre de defilement.
        const std::int64_t content = ContentHeight();
        if (content > m_bounds.height && m_bounds.height > 20) {
            const std::int32_t track = m_bounds.height - 4;
            std::int32_t thumb = static_cast<std::int32_t>(static_cast<std::int64_t>(track) * m_bounds.height / content);
            if (thumb < 24) thumb = 24;
            const std::int32_t position =
                static_cast<std::int32_t>(static_cast<std::int64_t>(track - thumb) * m_scroll_y /
                                          (content - m_bounds.height));
            canvas.FillRect(gfx::Rect<std::int32_t>{m_bounds.x + m_bounds.width - 8, m_bounds.y + 2 + position, 5, thumb},
                            theme.palette.text_dim.WithAlpha(150));
        }
        canvas.PopClip();
    }

} /* namespace aura::editor */
