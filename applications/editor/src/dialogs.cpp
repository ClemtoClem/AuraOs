/**
 * @file dialogs.cpp
 * @brief Boites de dialogue de l'editeur et couche superieure.
 *
 * Une seule boite a la fois, dessinee par-dessus la fenetre assombrie. Elle
 * capture tous les evenements ; Echap annule, Entree valide. La saisie de
 * chemin complete avec Tab (repertoires suivis d'une barre oblique).
 */

#include "editor/app.hpp"

namespace aura::editor {

    using aura::kernel::lib::BasicText;

    namespace {

        enum Action : std::int32_t {
            ACTION_NONE = 0,
            ACTION_OK = 1,
            ACTION_CANCEL = 2,
            ACTION_SAVE = 3,
            ACTION_DISCARD = 4,
            ACTION_FORMAT = 10,      ///< + format
            ACTION_PORTRAIT = 20,
            ACTION_LANDSCAPE = 21,
            ACTION_MARGIN = 30,      ///< + cote * 2 (+1 : augmenter)
            ACTION_PRESET = 40,      ///< + preset
            ACTION_ROWS = 50,        ///< 50 moins, 51 plus
            ACTION_COLUMNS = 52,     ///< 52 moins, 53 plus
        };

        constexpr std::int32_t BUTTON_HEIGHT = 28;
        constexpr const char* SIDES[4] = {"Haut", "Bas", "Gauche", "Droite"};
        constexpr const char* PRESETS[3] = {"Normales", "Etroites", "Larges"};
        /// Marges predefinies en Cp : 2,54 cm, 1,27 cm, 3,81 cm.
        constexpr doc::Cp PRESET_MARGINS[3] = {7200, 3600, 10800};

        [[nodiscard]] std::int32_t ToMillimeters(doc::Cp value) {
            return static_cast<std::int32_t>((static_cast<std::int64_t>(value) * 254 + 36000) / 72000);
        }

        [[nodiscard]] doc::Cp FromMillimeters(std::int32_t millimeters) {
            return static_cast<doc::Cp>(static_cast<std::int64_t>(millimeters) * 72000 / 254);
        }

        [[nodiscard]] doc::Cp& Margin(doc::PageSetup& page, std::size_t side) {
            switch (side) {
            case 0: return page.margin_top;
            case 1: return page.margin_bottom;
            case 2: return page.margin_left;
            default: return page.margin_right;
            }
        }

        [[nodiscard]] std::int32_t CenterText(std::int32_t top, std::int32_t height) {
            return top + (height - gfx::Canvas::LineHeight()) / 2;
        }

    } /* namespace */

    // ------------------------------------------------------------------
    // Ouverture
    // ------------------------------------------------------------------

    void EditorApplication::Prompt(PromptAction action, StringView title, StringView value) {
        CloseMenu();
        m_dialog = DialogKind::Prompt;
        m_prompt_action = action;
        m_dialog_title.Assign(title);
        m_dialog_text.Clear();
        m_input.SetText(value);
        m_input.Buffer().SetCursor(m_input.Text().Size());
        m_input.SetPlaceholder(action == PromptAction::DocumentTitle ? StringView{"Titre"} : StringView{"/chemin/du/fichier"});
        FocusOnly(nullptr);
        m_input.SetFocus(true);
        Damage();
    }

    void EditorApplication::ShowPageSetup() {
        CloseMenu();
        DocumentView* document = ActiveDocument();
        if (document == nullptr) return;
        m_page_draft = document->Document().page;
        if (m_page_draft.format == doc::PageFormat::Custom) m_page_draft.format = doc::PageFormat::A4;
        m_dialog = DialogKind::PageSetup;
        m_dialog_title.Assign("Mise en page");
        Damage();
    }

    void EditorApplication::ShowTableDialog() {
        CloseMenu();
        m_dialog = DialogKind::Table;
        m_dialog_title.Assign("Inserer un tableau");
        Damage();
    }

    void EditorApplication::Confirm(StringView text, std::size_t tab) {
        CloseMenu();
        m_dialog = DialogKind::Confirm;
        m_dialog_title.Assign("Fichier modifie");
        m_dialog_text.Assign(text);
        m_confirm_tab = tab;
        Damage();
    }

    void EditorApplication::ShowInfo(StringView title, StringView text) {
        CloseMenu();
        m_dialog = DialogKind::Info;
        m_dialog_title.Assign(title);
        m_dialog_text.Assign(text);
        Damage();
    }

    void EditorApplication::CloseDialog() {
        if (m_dialog == DialogKind::Prompt) m_input.SetFocus(false);
        m_dialog = DialogKind::None;
        m_button_count = 0;
        FocusEditor();
        Damage();
    }

    void EditorApplication::OnPromptSubmit(void* context, StringView value) {
        (void)value;
        static_cast<EditorApplication*>(context)->AcceptPrompt();
    }

    void EditorApplication::AcceptPrompt() {
        // Copie : fermer la boite reutilise la saisie.
        PathText value;
        value.Assign(m_input.Text());
        value.Trim();
        const PromptAction action = m_prompt_action;
        if (action == PromptAction::DocumentTitle) {
            CloseDialog();
            if (DocumentView* document = ActiveDocument()) document->SetTitle(value.View());
            return;
        }
        if (value.Empty()) return;
        PathText path;
        if (value.View()[0] == '/') path = value;
        else JoinPath(m_tree.Root(), value.View(), path);
        if (path.IsTruncated()) {
            m_dialog_text.Assign("chemin trop long");
            Damage();
            return;
        }
        switch (action) {
        case PromptAction::Open:
            if (Stat(path.View()) == EntryKind::Missing && path.View()[path.Size() - 1] == '/') {
                m_dialog_text.Assign("repertoire introuvable");
                Damage();
                return;
            }
            CloseDialog();
            OpenPath(path.View());
            break;
        case PromptAction::OpenFolder:
            if (!IsDirectory(path.View())) {
                m_dialog_text.Assign("ce n'est pas un repertoire");
                Damage();
                return;
            }
            CloseDialog();
            OpenFolder(path.View());
            break;
        case PromptAction::SaveAs: {
            if (path.View()[path.Size() - 1] == '/' || IsDirectory(path.View())) {
                m_dialog_text.Assign("indiquez un nom de fichier");
                Damage();
                return;
            }
            CloseDialog();
            Tab* tab = Active();
            if (tab != nullptr && SaveTab(*tab, path.View()) && m_pending_close == tab) {
                m_pending_close = nullptr;
                CloseTab(m_active, true);
            }
            m_pending_close = nullptr;
            RequestRebuild();
            break;
        }
        case PromptAction::ExportPdf:
            CloseDialog();
            ExportPdf(path.View());
            break;
        case PromptAction::InsertImage:
            if (Stat(path.View()) != EntryKind::File) {
                m_dialog_text.Assign("fichier introuvable");
                Damage();
                return;
            }
            CloseDialog();
            InsertImage(path.View());
            break;
        case PromptAction::DocumentTitle: break;
        }
    }

    void EditorApplication::CompletePath() {
        const StringView text = m_input.Text();
        std::size_t slash = text.Size();
        while (slash > 0 && text[slash - 1] != '/') --slash;
        PathText directory;
        if (slash == 0) directory.Assign(m_tree.Root());
        else directory.Assign(text.Sub(0, slash));
        const StringView prefix = text.Sub(slash, text.Size() - slash);
        PathText common;
        bool common_directory = false;
        std::size_t matches = 0;
        m_dialog_text.Clear();
        PathText name;
        bool is_directory = false;
        for (std::size_t index = 0; index < 512; ++index) {
            if (!ListEntry(directory.View(), index, name, is_directory)) break;
            if (!name.View().StartsWith(prefix) || name.View() == StringView{"."} || name.View() == StringView{".."}) continue;
            if (matches == 0) {
                common = name;
                common_directory = is_directory;
            } else {
                std::size_t length = 0;
                while (length < common.Size() && length < name.Size() && common.View()[length] == name.View()[length]) ++length;
                common.Truncate(length);
            }
            if (matches < 8) {
                if (!m_dialog_text.Empty()) m_dialog_text.Append("  ");
                m_dialog_text.Append(name.View());
                if (is_directory) m_dialog_text.Append("/");
            }
            ++matches;
        }
        if (matches == 0) {
            m_dialog_text.Assign("aucune correspondance");
            Damage();
            return;
        }
        if (matches > 8) m_dialog_text.Append("  ...");
        PathText completed;
        completed.Assign(text.Sub(0, slash));
        completed.Append(common.View());
        if (matches == 1) {
            if (common_directory) completed.Append('/');
            m_dialog_text.Clear();
        }
        if (!completed.IsTruncated()) {
            m_input.SetText(completed.View());
            m_input.Buffer().SetCursor(completed.Size());
        }
        Damage();
    }

    // ------------------------------------------------------------------
    // Dessin
    // ------------------------------------------------------------------

    void EditorApplication::DrawOverlay(gfx::Canvas& canvas) {
        const ui::Theme& theme = Theme();
        // Bulle d'aide de la barre d'outils.
        if (!m_tip.Empty() && m_menu_open == -1 && m_dialog == DialogKind::None) {
            canvas.FillRoundedRect(m_tip_rect, 4, theme.palette.text);
            canvas.DrawText(m_tip_rect.x + 6, CenterText(m_tip_rect.y, m_tip_rect.height), m_tip.View(),
                            theme.palette.background);
        }
        DrawMenu(canvas);
        if (m_dialog != DialogKind::None) DrawDialog(canvas);
    }

    void EditorApplication::DrawDialog(gfx::Canvas& canvas) {
        const ui::Theme& theme = Theme();
        const std::int32_t window_width = m_context.Width();
        const std::int32_t window_height = m_context.Height();
        canvas.FillRectBlend(gfx::Rect<std::int32_t>{0, 0, window_width, window_height}, gfx::Color::Rgba(0, 0, 0, 90));
        const std::int32_t line = gfx::Canvas::LineHeight();

        // Hauteur selon le contenu.
        std::int32_t width = 460;
        std::int32_t height = 140;
        std::size_t text_lines = 0;
        std::int32_t text_width = 0;
        if (m_dialog == DialogKind::Info || m_dialog == DialogKind::Confirm) {
            const StringView text = m_dialog_text.View();
            std::size_t start = 0;
            for (std::size_t index = 0; index <= text.Size(); ++index) {
                if (index == text.Size() || text[index] == '\n') {
                    ++text_lines;
                    const std::int32_t measured = gfx::Canvas::TextWidth(text.Sub(start, index - start));
                    if (measured > text_width) text_width = measured;
                    start = index + 1;
                }
            }
            width = text_width + 48;
            if (width < 380) width = 380;
            height = 100 + static_cast<std::int32_t>(text_lines) * (line + 2);
        } else if (m_dialog == DialogKind::PageSetup) {
            width = 520;
            height = 330;
        } else if (m_dialog == DialogKind::Table) {
            width = 340;
            height = 190;
        } else if (m_dialog == DialogKind::Prompt) {
            width = 560;
            height = 160;
        }
        if (width > window_width - 20) width = window_width - 20;
        if (height > window_height - 20) height = window_height - 20;
        const gfx::Rect<std::int32_t> rect{(window_width - width) / 2, (window_height - height) / 3, width, height};
        m_dialog_rect = rect;
        canvas.DrawShadow(rect, 10, 16, 4, theme.palette.shadow);
        canvas.FillRoundedRect(rect, 10, theme.palette.surface);
        canvas.DrawRoundedRect(rect, 10, theme.palette.border);
        canvas.PushClip(rect);
        const std::int32_t left = rect.x + 20;
        std::int32_t y = rect.y + 16;
        canvas.DrawText(left, y, m_dialog_title.View(), theme.palette.text);
        canvas.DrawText(left + 1, y, m_dialog_title.View(), theme.palette.text);
        y += line + 14;

        m_button_count = 0;
        const auto button = [&](gfx::Rect<std::int32_t> box, std::int32_t action, StringView label, bool primary = false,
                                bool active = false) {
            if (m_button_count >= MAX_BUTTONS) return;
            DialogButton& entry = m_buttons[m_button_count++];
            entry.rect = box;
            entry.action = action;
            entry.label.Assign(label);
            entry.primary = primary;
            entry.active = active;
        };
        // Boutons de validation, en bas a droite.
        const auto footer = [&](std::size_t count, const std::int32_t* actions, const char* const* labels) {
            std::int32_t x = rect.x + rect.width - 20;
            for (std::size_t index = count; index != 0; --index) {
                const StringView label{labels[index - 1]};
                const std::int32_t button_width = gfx::Canvas::TextWidth(label) + 28;
                x -= button_width;
                button(gfx::Rect<std::int32_t>{x, rect.y + rect.height - BUTTON_HEIGHT - 16, button_width, BUTTON_HEIGHT},
                       actions[index - 1], label, index == 1);
                x -= 8;
            }
        };

        switch (m_dialog) {
        case DialogKind::Prompt: {
            const gfx::Rect<std::int32_t> input{left, y, rect.width - 40, 30};
            m_input.Arrange(input);
            m_input.Draw(canvas, theme);
            y += 38;
            if (!m_dialog_text.Empty()) {
                canvas.DrawTextClipped(gfx::Rect<std::int32_t>{left, y, rect.width - 40, line}, left, y,
                                       m_dialog_text.View(), theme.palette.text_dim);
            } else if (m_prompt_action != PromptAction::DocumentTitle) {
                canvas.DrawText(left, y, "Tab : completer le chemin   Entree : valider   Echap : annuler",
                                theme.palette.text_dim);
            }
            constexpr std::int32_t ACTIONS[2] = {ACTION_OK, ACTION_CANCEL};
            constexpr const char* LABELS[2] = {"Valider", "Annuler"};
            footer(2, ACTIONS, LABELS);
            break;
        }
        case DialogKind::PageSetup: {
            canvas.DrawText(left, y + 6, "Format", theme.palette.text_dim);
            std::int32_t x = left + 90;
            for (std::size_t format = 0; format < doc::PAGE_FORMAT_COUNT - 1; ++format) {
                const StringView name{doc::PageFormatName(static_cast<doc::PageFormat>(format))};
                const std::int32_t button_width = gfx::Canvas::TextWidth(name) + 22;
                button(gfx::Rect<std::int32_t>{x, y, button_width, BUTTON_HEIGHT}, ACTION_FORMAT + static_cast<std::int32_t>(format),
                       name, false, static_cast<std::size_t>(m_page_draft.format) == format);
                x += button_width + 6;
            }
            y += BUTTON_HEIGHT + 12;
            canvas.DrawText(left, y + 6, "Orientation", theme.palette.text_dim);
            button(gfx::Rect<std::int32_t>{left + 90, y, 90, BUTTON_HEIGHT}, ACTION_PORTRAIT, "Portrait", false,
                   !m_page_draft.landscape);
            button(gfx::Rect<std::int32_t>{left + 186, y, 90, BUTTON_HEIGHT}, ACTION_LANDSCAPE, "Paysage", false,
                   m_page_draft.landscape);
            y += BUTTON_HEIGHT + 12;
            canvas.DrawText(left, y + 6, "Marges", theme.palette.text_dim);
            x = left + 90;
            for (std::size_t preset = 0; preset < 3; ++preset) {
                const StringView name{PRESETS[preset]};
                const std::int32_t button_width = gfx::Canvas::TextWidth(name) + 22;
                const bool active = m_page_draft.margin_top == PRESET_MARGINS[preset] &&
                                    m_page_draft.margin_bottom == PRESET_MARGINS[preset] &&
                                    m_page_draft.margin_left == PRESET_MARGINS[preset] &&
                                    m_page_draft.margin_right == PRESET_MARGINS[preset];
                button(gfx::Rect<std::int32_t>{x, y, button_width, BUTTON_HEIGHT}, ACTION_PRESET + static_cast<std::int32_t>(preset),
                       name, false, active);
                x += button_width + 6;
            }
            y += BUTTON_HEIGHT + 10;
            for (std::size_t side = 0; side < 4; ++side) {
                const std::int32_t column = left + 90 + static_cast<std::int32_t>(side % 2) * 200;
                const std::int32_t row = y + static_cast<std::int32_t>(side / 2) * (BUTTON_HEIGHT + 6);
                canvas.DrawText(column, row + 6, StringView{SIDES[side]}, theme.palette.text);
                button(gfx::Rect<std::int32_t>{column + 60, row, 28, BUTTON_HEIGHT},
                       ACTION_MARGIN + static_cast<std::int32_t>(side) * 2, "-");
                BasicText<16> value;
                value.AppendUnsigned(static_cast<std::uint64_t>(ToMillimeters(Margin(m_page_draft, side))));
                value.Append(" mm");
                canvas.DrawText(column + 94, row + 6, value.View(), theme.palette.text);
                button(gfx::Rect<std::int32_t>{column + 150, row, 28, BUTTON_HEIGHT},
                       ACTION_MARGIN + static_cast<std::int32_t>(side) * 2 + 1, "+");
            }
            y += 2 * (BUTTON_HEIGHT + 6) + 4;
            doc::Cp page_width = 0;
            doc::Cp page_height = 0;
            doc::StandardPageSize(m_page_draft.format, page_width, page_height);
            if (m_page_draft.landscape) {
                const doc::Cp swap = page_width;
                page_width = page_height;
                page_height = swap;
            }
            BasicText<96> size;
            size.AppendUnsigned(static_cast<std::uint64_t>(ToMillimeters(page_width)));
            size.Append(" x ");
            size.AppendUnsigned(static_cast<std::uint64_t>(ToMillimeters(page_height)));
            size.Append(" mm");
            canvas.DrawText(left + 90, y, size.View(), theme.palette.text_dim);
            constexpr std::int32_t ACTIONS[2] = {ACTION_OK, ACTION_CANCEL};
            constexpr const char* LABELS[2] = {"Appliquer", "Annuler"};
            footer(2, ACTIONS, LABELS);
            break;
        }
        case DialogKind::Table: {
            const char* const names[2] = {"Lignes", "Colonnes"};
            const std::int32_t values[2] = {m_rows_draft, m_columns_draft};
            for (std::size_t index = 0; index < 2; ++index) {
                canvas.DrawText(left, y + 6, StringView{names[index]}, theme.palette.text);
                button(gfx::Rect<std::int32_t>{left + 110, y, 28, BUTTON_HEIGHT},
                       (index == 0 ? ACTION_ROWS : ACTION_COLUMNS), "-");
                BasicText<8> value;
                value.AppendUnsigned(static_cast<std::uint64_t>(values[index]));
                canvas.DrawText(left + 150, y + 6, value.View(), theme.palette.text);
                button(gfx::Rect<std::int32_t>{left + 184, y, 28, BUTTON_HEIGHT},
                       (index == 0 ? ACTION_ROWS : ACTION_COLUMNS) + 1, "+");
                y += BUTTON_HEIGHT + 8;
            }
            constexpr std::int32_t ACTIONS[2] = {ACTION_OK, ACTION_CANCEL};
            constexpr const char* LABELS[2] = {"Inserer", "Annuler"};
            footer(2, ACTIONS, LABELS);
            break;
        }
        case DialogKind::Confirm:
        case DialogKind::Info: {
            const StringView text = m_dialog_text.View();
            std::size_t start = 0;
            for (std::size_t index = 0; index <= text.Size(); ++index) {
                if (index == text.Size() || text[index] == '\n') {
                    canvas.DrawText(left, y, text.Sub(start, index - start), theme.palette.text);
                    y += line + 2;
                    start = index + 1;
                }
            }
            if (m_dialog == DialogKind::Confirm) {
                constexpr std::int32_t ACTIONS[3] = {ACTION_SAVE, ACTION_DISCARD, ACTION_CANCEL};
                constexpr const char* LABELS[3] = {"Enregistrer", "Ne pas enregistrer", "Annuler"};
                footer(3, ACTIONS, LABELS);
            } else {
                constexpr std::int32_t ACTIONS[1] = {ACTION_OK};
                constexpr const char* LABELS[1] = {"Fermer"};
                footer(1, ACTIONS, LABELS);
            }
            break;
        }
        case DialogKind::None: break;
        }

        for (std::size_t index = 0; index < m_button_count; ++index) {
            const DialogButton& entry = m_buttons[index];
            const gfx::Color fill = entry.primary ? theme.palette.accent
                                    : entry.active ? theme.palette.selection
                                                   : theme.palette.surface_alt;
            canvas.FillRoundedRect(entry.rect, 6, fill);
            if (!entry.primary) canvas.DrawRoundedRect(entry.rect, 6, entry.active ? theme.palette.accent : theme.palette.border);
            const std::int32_t label_width = gfx::Canvas::TextWidth(entry.label.View());
            canvas.DrawText(entry.rect.x + (entry.rect.width - label_width) / 2, CenterText(entry.rect.y, entry.rect.height),
                            entry.label.View(), entry.primary ? gfx::Color::Rgb(0xFFFFFF) : theme.palette.text);
        }
        canvas.PopClip();
    }

    // ------------------------------------------------------------------
    // Evenements
    // ------------------------------------------------------------------

    bool EditorApplication::HandleOverlay(const ui::Event& event) {
        if (m_dialog != DialogKind::None) return HandleDialog(event);
        if (m_menu_open != -1) return HandleMenu(event);
        if (event.type == ui::EventType::MouseDown) m_tip.Clear();
        return false;
    }

    bool EditorApplication::HandleDialog(const ui::Event& event) {
        const auto run = [&](std::int32_t action) {
            switch (m_dialog) {
            case DialogKind::Prompt:
                if (action == ACTION_OK) AcceptPrompt();
                else if (action == ACTION_CANCEL) {
                    m_pending_close = nullptr;
                    CloseDialog();
                }
                break;
            case DialogKind::PageSetup:
                if (action == ACTION_OK) {
                    DocumentView* document = ActiveDocument();
                    const doc::PageSetup page = m_page_draft;
                    CloseDialog();
                    if (document != nullptr) document->SetPage(page);
                } else if (action == ACTION_CANCEL) {
                    CloseDialog();
                } else if (action >= ACTION_FORMAT && action < ACTION_FORMAT + 5) {
                    m_page_draft.format = static_cast<doc::PageFormat>(action - ACTION_FORMAT);
                } else if (action == ACTION_PORTRAIT || action == ACTION_LANDSCAPE) {
                    m_page_draft.landscape = action == ACTION_LANDSCAPE;
                } else if (action >= ACTION_PRESET && action < ACTION_PRESET + 3) {
                    const doc::Cp margin = PRESET_MARGINS[action - ACTION_PRESET];
                    m_page_draft.margin_top = m_page_draft.margin_bottom = margin;
                    m_page_draft.margin_left = m_page_draft.margin_right = margin;
                } else if (action >= ACTION_MARGIN && action < ACTION_MARGIN + 8) {
                    const auto side = static_cast<std::size_t>((action - ACTION_MARGIN) / 2);
                    const bool grow = ((action - ACTION_MARGIN) % 2) == 1;
                    std::int32_t millimeters = ToMillimeters(Margin(m_page_draft, side));
                    millimeters = grow ? millimeters + 5 - millimeters % 5 : (millimeters % 5 != 0 ? millimeters - millimeters % 5 : millimeters - 5);
                    if (millimeters < 0) millimeters = 0;
                    if (millimeters > 80) millimeters = 80;
                    Margin(m_page_draft, side) = FromMillimeters(millimeters);
                }
                break;
            case DialogKind::Table:
                if (action == ACTION_OK) {
                    const auto rows = static_cast<std::uint16_t>(m_rows_draft);
                    const auto columns = static_cast<std::uint16_t>(m_columns_draft);
                    CloseDialog();
                    if (DocumentView* document = ActiveDocument()) (void)document->InsertTable(rows, columns);
                } else if (action == ACTION_CANCEL) {
                    CloseDialog();
                } else if (action == ACTION_ROWS || action == ACTION_ROWS + 1) {
                    m_rows_draft += action == ACTION_ROWS ? -1 : 1;
                    if (m_rows_draft < 1) m_rows_draft = 1;
                    if (m_rows_draft > 50) m_rows_draft = 50;
                } else if (action == ACTION_COLUMNS || action == ACTION_COLUMNS + 1) {
                    m_columns_draft += action == ACTION_COLUMNS ? -1 : 1;
                    if (m_columns_draft < 1) m_columns_draft = 1;
                    if (m_columns_draft > doc::MAX_TABLE_COLUMNS) m_columns_draft = doc::MAX_TABLE_COLUMNS;
                }
                break;
            case DialogKind::Confirm: {
                const std::size_t index = m_confirm_tab;
                if (action == ACTION_CANCEL) {
                    CloseDialog();
                } else if (action == ACTION_DISCARD) {
                    CloseDialog();
                    CloseTab(index, true);
                } else if (action == ACTION_SAVE && index < m_tab_count) {
                    CloseDialog();
                    Tab* tab = m_tabs[index];
                    if (tab->path.Empty()) {
                        // Sans nom : la boite « Enregistrer sous » puis la fermeture.
                        Activate(index);
                        m_pending_close = tab;
                        SaveActive(true);
                    } else if (SaveTab(*tab, tab->path.View())) {
                        CloseTab(index, true);
                    }
                }
                break;
            }
            case DialogKind::Info:
                if (action == ACTION_OK) CloseDialog();
                break;
            case DialogKind::None: break;
            }
            Damage();
        };

        switch (event.type) {
        case ui::EventType::KeyDown: {
            const auto key = static_cast<ui::Key>(event.key);
            if (key == ui::Key::Escape) {
                run(m_dialog == DialogKind::Info ? ACTION_OK : ACTION_CANCEL);
                return true;
            }
            if (m_dialog == DialogKind::Prompt) {
                if (key == ui::Key::Tab) {
                    if (m_prompt_action != PromptAction::DocumentTitle) CompletePath();
                    return true;
                }
                m_dialog_text.Clear();
                (void)m_input.OnEvent(event);
                Damage();
                return true;
            }
            if (key == ui::Key::Enter || key == ui::Key::KP_Enter) {
                run(m_dialog == DialogKind::Confirm ? ACTION_SAVE : ACTION_OK);
            }
            return true;
        }
        case ui::EventType::Text:
            if (m_dialog == DialogKind::Prompt) {
                (void)m_input.OnEvent(event);
                Damage();
            }
            return true;
        case ui::EventType::MouseDown: {
            for (std::size_t index = 0; index < m_button_count; ++index) {
                if (m_buttons[index].rect.Contains(event.position)) {
                    run(m_buttons[index].action);
                    return true;
                }
            }
            if (m_dialog == DialogKind::Prompt) {
                m_input.SetFocus(true);
                (void)m_input.OnEvent(event);
                Damage();
            }
            return true;
        }
        case ui::EventType::MouseMove:
        case ui::EventType::MouseUp:
            if (m_dialog == DialogKind::Prompt) {
                (void)m_input.OnEvent(event);
                Damage();
            }
            return true;
        case ui::EventType::Wheel:
        case ui::EventType::KeyUp: return true;
        default: return false;
        }
    }

} /* namespace aura::editor */
