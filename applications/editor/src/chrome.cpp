/**
 * @file chrome.cpp
 * @brief Habillage de l'editeur : menus, onglets, barre d'outils, barre d'etat.
 *
 * Tout est dessine par des canevas de l'arbre (positions memorisees au dessin)
 * et par la couche superieure pour les menus deroulants. Les canevas recoivent
 * tous les evenements de leur conteneur : chacun verifie lui-meme que le
 * pointeur est dans ses bornes.
 */

#include "editor/app.hpp"

#include "doc/metrics.hpp"
#include "ui/code_syntax.hpp"
#include "ui/icons.hpp"

namespace aura::editor {

    using aura::kernel::lib::BasicText;

    namespace {

        constexpr const char* MENU_TITLES[5] = {"File", "Edit", "View", "Run", "Help"};
        constexpr std::size_t MENU_COUNT = 5;
        constexpr std::int32_t ENTRY_HEIGHT = 24;
        constexpr std::int32_t SEPARATOR_HEIGHT = 9;

        struct NamedColor {
            const char* name;
            std::uint32_t rgba;
        };
        constexpr NamedColor TEXT_COLORS[] = {
            {"Automatique", 0},           {"Noir", 0x000000FFu},  {"Gris fonce", 0x595959FFu},
            {"Rouge", 0xC00000FFu},       {"Orange", 0xE36C09FFu}, {"Vert", 0x00843DFFu},
            {"Bleu", 0x1F4E9AFFu},        {"Bleu clair", 0x2E75B6FFu}, {"Violet", 0x7030A0FFu},
        };
        constexpr NamedColor HIGHLIGHTS[] = {
            {"Aucun", 0},            {"Jaune", 0xFFF200FFu}, {"Vert", 0xB5E6A2FFu},
            {"Bleu", 0xBDD7EEFFu},   {"Rose", 0xF4B6D2FFu},  {"Gris", 0xD9D9D9FFu},
        };
        constexpr std::int32_t FONT_SIZES[] = {8, 9, 10, 11, 12, 14, 16, 18, 20, 24, 28, 32, 36, 48, 72};
        constexpr const char* KIND_LABELS[doc::PARAGRAPH_KIND_COUNT] = {"Normal",  "Titre",    "Titre 1", "Titre 2",
                                                                       "Titre 3", "Citation", "Code"};
        constexpr const char* FAMILY_LABELS[4] = {"Par defaut", "Sans (Helvetica)", "Serif (Times)", "Mono (Courier)"};
        constexpr const char* FAMILY_SHORT[4] = {"Police", "Sans", "Serif", "Mono"};

        [[nodiscard]] gfx::Color ColorOf(std::uint32_t rgba) {
            return gfx::Color::Rgba(static_cast<std::uint8_t>(rgba >> 24), static_cast<std::uint8_t>(rgba >> 16),
                                    static_cast<std::uint8_t>(rgba >> 8), 255);
        }

        [[nodiscard]] std::int32_t CenterText(std::int32_t top, std::int32_t height) {
            return top + (height - gfx::Canvas::LineHeight()) / 2;
        }

        /// Petits pictogrammes propres a la mise en forme (absents de ui::Glyph).
        void DrawFormatIcon(gfx::Canvas& canvas, Command command, gfx::Rect<std::int32_t> box, gfx::Color color) {
            const std::int32_t x = box.x + (box.width - 16) / 2;
            const std::int32_t y = box.y + (box.height - 14) / 2;
            const auto bar = [&](std::int32_t left, std::int32_t row, std::int32_t width) {
                canvas.FillRect(gfx::Rect<std::int32_t>{x + left, y + row, width, 2}, color);
            };
            switch (command) {
            case Command::AlignLeft:
                bar(0, 0, 16); bar(0, 4, 10); bar(0, 8, 16); bar(0, 12, 8);
                break;
            case Command::AlignCenter:
                bar(0, 0, 16); bar(3, 4, 10); bar(0, 8, 16); bar(4, 12, 8);
                break;
            case Command::AlignRight:
                bar(0, 0, 16); bar(6, 4, 10); bar(0, 8, 16); bar(8, 12, 8);
                break;
            case Command::AlignJustify:
                bar(0, 0, 16); bar(0, 4, 16); bar(0, 8, 16); bar(0, 12, 10);
                break;
            case Command::Bullets:
                for (std::int32_t row = 0; row < 3; ++row) {
                    canvas.FillRect(gfx::Rect<std::int32_t>{x, y + row * 5, 3, 3}, color);
                    bar(5, row * 5 + 1, 11);
                }
                break;
            case Command::Numbering:
                for (std::int32_t row = 0; row < 3; ++row) {
                    canvas.FillRect(gfx::Rect<std::int32_t>{x + 1, y + row * 5, 2, 4}, color);
                    bar(5, row * 5 + 1, 11);
                }
                break;
            case Command::InsertTable:
                canvas.DrawRect(gfx::Rect<std::int32_t>{x, y, 16, 14}, color);
                canvas.FillRect(gfx::Rect<std::int32_t>{x, y, 16, 4}, color);
                canvas.FillRect(gfx::Rect<std::int32_t>{x + 7, y, 1, 14}, color);
                canvas.FillRect(gfx::Rect<std::int32_t>{x, y + 8, 16, 1}, color);
                break;
            case Command::InsertContents:
                for (std::int32_t row = 0; row < 4; ++row) {
                    bar(row == 0 ? 0 : 2, row * 4, row == 0 ? 9 : 6);
                    if (row != 0) canvas.FillRect(gfx::Rect<std::int32_t>{x + 13, y + row * 4, 3, 2}, color);
                }
                break;
            case Command::InsertPageBreak:
                canvas.DrawRect(gfx::Rect<std::int32_t>{x + 2, y, 12, 5}, color);
                for (std::int32_t dash = 0; dash < 4; ++dash) {
                    canvas.FillRect(gfx::Rect<std::int32_t>{x + dash * 4, y + 7, 3, 1}, color);
                }
                canvas.DrawRect(gfx::Rect<std::int32_t>{x + 2, y + 9, 12, 5}, color);
                break;
            case Command::Undo:
            case Command::Redo: {
                // Fleche courbe : demi-cercle et pointe.
                const bool undo = command == Command::Undo;
                const gfx::Point<std::int32_t> center{x + 8, y + 8};
                canvas.DrawArc(center, 6, 512, 1024, color, 2);  // arc superieur (periode 1024)
                const std::int32_t tip_x = undo ? x + 2 : x + 14;
                canvas.DrawLine({tip_x, y + 8}, {tip_x - 3, y + 4}, color, 2);
                canvas.DrawLine({tip_x, y + 8}, {tip_x + 3, y + 4}, color, 2);
                break;
            }
            default: break;
            }
        }

    } /* namespace */

    // ------------------------------------------------------------------
    // Barre de menus
    // ------------------------------------------------------------------

    gfx::Rect<std::int32_t> EditorApplication::MenuTitleRect(std::size_t menu) const {
        std::int32_t x = m_menubar.x + 4;
        for (std::size_t index = 0; index < menu; ++index) {
            x += gfx::Canvas::TextWidth(StringView{MENU_TITLES[index]}) + 20;
        }
        return gfx::Rect<std::int32_t>{x, m_menubar.y, gfx::Canvas::TextWidth(StringView{MENU_TITLES[menu]}) + 20,
                                       m_menubar.height};
    }

    void EditorApplication::DrawMenuBar(void* context, gfx::Canvas& canvas, gfx::Rect<std::int32_t> bounds,
                                        const ui::Theme& theme) {
        auto* self = static_cast<EditorApplication*>(context);
        self->m_menubar = bounds;
        canvas.FillRect(bounds, theme.palette.surface);
        canvas.FillRect(gfx::Rect<std::int32_t>{bounds.x, bounds.y + bounds.height - 1, bounds.width, 1},
                        theme.palette.border);
        for (std::size_t menu = 0; menu < MENU_COUNT; ++menu) {
            const gfx::Rect<std::int32_t> title = self->MenuTitleRect(menu);
            const bool open = self->m_menu_open == static_cast<std::int32_t>(menu);
            if (open || self->m_title_hover == static_cast<std::int32_t>(menu)) {
                canvas.FillRoundedRect(gfx::Rect<std::int32_t>{title.x, title.y + 2, title.width, title.height - 4}, 4,
                                       open ? theme.palette.selection : theme.palette.surface_hover);
            }
            canvas.DrawText(title.x + 10, CenterText(title.y, title.height), StringView{MENU_TITLES[menu]},
                            theme.palette.text);
        }
        // Rappel du fichier courant, a droite.
        Tab* tab = self->Active();
        if (tab != nullptr && !self->Compact()) {
            BasicText<64> title;
            self->TabTitle(*tab, title);
            BasicText<200> path;
            path.Append(tab->path.Empty() ? title.View() : tab->path.View());
            const std::int32_t width = gfx::Canvas::TextWidth(path.View());
            const gfx::Rect<std::int32_t> last = self->MenuTitleRect(MENU_COUNT - 1);
            const std::int32_t x = bounds.x + bounds.width - width - 12;
            if (x > last.x + last.width + 20) {
                canvas.DrawText(x, CenterText(bounds.y, bounds.height), path.View(), theme.palette.text_dim);
            }
        }
    }

    bool EditorApplication::MenuBarEvent(void* context, const ui::Event& event) {
        auto* self = static_cast<EditorApplication*>(context);
        if (event.type != ui::EventType::MouseDown && event.type != ui::EventType::MouseMove) return false;
        if (!self->m_menubar.Contains(event.position)) {
            if (self->m_title_hover != -1 && event.type == ui::EventType::MouseMove) {
                self->m_title_hover = -1;
                self->Damage();
            }
            return false;
        }
        for (std::size_t menu = 0; menu < MENU_COUNT; ++menu) {
            if (!self->MenuTitleRect(menu).Contains(event.position)) continue;
            if (event.type == ui::EventType::MouseMove) {
                self->m_title_hover = static_cast<std::int32_t>(menu);
                self->Damage();
                return false;
            }
            self->OpenMenu(menu);
            return true;
        }
        self->m_title_hover = -1;
        return event.type == ui::EventType::MouseDown;
    }

    void EditorApplication::AddEntry(Command command, StringView label, const char* shortcut, std::int32_t argument) {
        if (m_entry_count >= MAX_MENU) return;
        MenuEntry& entry = m_entries[m_entry_count++];
        entry = MenuEntry{};
        entry.command = command;
        entry.argument = argument;
        entry.label.Assign(label);
        entry.shortcut = shortcut;
        entry.enabled = Enabled(command, argument);
        entry.checked = Checked(command, argument);
    }

    void EditorApplication::AddSeparator() {
        if (m_entry_count >= MAX_MENU || m_entry_count == 0 || m_entries[m_entry_count - 1].separator) return;
        MenuEntry& entry = m_entries[m_entry_count++];
        entry = MenuEntry{};
        entry.separator = true;
    }

    void EditorApplication::FillMenu(std::size_t menu) {
        m_entry_count = 0;
        const bool document = ActiveDocument() != nullptr;
        const bool code = ActiveCode() != nullptr;
        switch (menu) {
        case 0:
            AddEntry(Command::NewText, "Nouveau fichier de texte brute", "Ctrl+N");
            AddEntry(Command::NewCode, "Nouveau fichier de code", "Ctrl+Alt+N");
            AddEntry(Command::NewDocument, "Nouveau document", "Ctrl+Maj+N");
            AddSeparator();
            AddEntry(Command::Open, "Ouvrir un fichier...", "Ctrl+O");
            AddEntry(Command::OpenFolder, "Ouvrir un dossier (projet)...", "Ctrl+Maj+O");
            AddEntry(Command::RefreshTree, "Relire l'arborescence");
            AddSeparator();
            AddEntry(Command::Save, "Enregistrer", "Ctrl+S");
            AddEntry(Command::SaveAs, "Enregistrer sous...", "Ctrl+Maj+S");
            AddEntry(Command::SaveAll, "Tout enregistrer");
            AddSeparator();
            AddEntry(Command::ExportPdf, "Exporter en PDF...", "Ctrl+P");
            AddEntry(Command::PageSetup, "Mise en page...");
            AddEntry(Command::DocumentTitle, "Titre du document...");
            AddSeparator();
            AddEntry(Command::CloseTab, "Fermer l'onglet", "Ctrl+W");
            break;
        case 1:
            AddEntry(Command::Undo, "Annuler", "Ctrl+Z");
            AddEntry(Command::Redo, "Retablir", "Ctrl+Y");
            AddSeparator();
            AddEntry(Command::Cut, "Couper", "Ctrl+X");
            AddEntry(Command::Copy, "Copier", "Ctrl+C");
            AddEntry(Command::Paste, "Coller", "Ctrl+V");
            AddEntry(Command::SelectAll, "Tout selectionner", "Ctrl+A");
            if (!document) {
                AddSeparator();
                AddEntry(Command::Indent, "Ajouter une tabulation", "Tab");
                AddEntry(Command::Dedent, "Retirer une tabulation", "Maj+Tab");
                AddEntry(Command::Comment, "Commenter la selection");
                AddEntry(Command::Uncomment, "Decommenter la selection");
                AddEntry(Command::ToggleComment, "Basculer les commentaires", "Ctrl+/");
                const ui::CodeEdit* active = ActiveCode();
                if (active != nullptr && active->Language() == ui::CodeLanguage::AuraShell) {
                    AddSeparator();
                    for (std::size_t index = 0; index < SnippetCount(); ++index) {
                        aura::kernel::lib::BasicText<48> label;
                        label.Append("Modele : ");
                        label.Append(StringView{SnippetLabel(index)});
                        AddEntry(Command::InsertSnippet, label.View(), nullptr, static_cast<std::int32_t>(index));
                    }
                }
            } else {
                AddSeparator();
                AddEntry(Command::InsertTable, "Inserer un tableau...");
                AddEntry(Command::InsertImage, "Inserer une image...");
                AddEntry(Command::InsertContents, "Inserer la table des matieres");
                AddEntry(Command::InsertPageBreak, "Inserer un saut de page");
                AddSeparator();
                AddEntry(Command::RowAbove, "Ligne au-dessus");
                AddEntry(Command::RowBelow, "Ligne en dessous");
                AddEntry(Command::ColumnLeft, "Colonne a gauche");
                AddEntry(Command::ColumnRight, "Colonne a droite");
                AddEntry(Command::DeleteRow, "Supprimer la ligne");
                AddEntry(Command::DeleteColumn, "Supprimer la colonne");
            }
            break;
        case 2:
            if (code || !document) {
                AddEntry(Command::Language, "Langage : texte brut", nullptr, static_cast<std::int32_t>(ui::CodeLanguage::Text));
                AddEntry(Command::Language, "Langage : Aura Shell", nullptr, static_cast<std::int32_t>(ui::CodeLanguage::AuraShell));
                AddEntry(Command::Language, "Langage : C", nullptr, static_cast<std::int32_t>(ui::CodeLanguage::C));
                AddEntry(Command::Language, "Langage : C++", nullptr, static_cast<std::int32_t>(ui::CodeLanguage::Cpp));
                AddSeparator();
            }
            AddEntry(Command::ToggleTree, "Panneau des fichiers", "Ctrl+Maj+E");
            AddEntry(Command::ToggleTerminal, "Terminal integre", "Ctrl+`");
            if (!document) AddEntry(Command::ToggleLineNumbers, "Numeros de ligne");
            AddSeparator();
            AddEntry(Command::ZoomIn, "Zoom avant", "Ctrl+=");
            AddEntry(Command::ZoomOut, "Zoom arriere", "Ctrl+-");
            AddEntry(Command::ZoomReset, document ? "Zoom 100 %" : "Taille normale", "Ctrl+0");
            if (document) AddEntry(Command::ZoomFit, "Pleine largeur");
            break;
        case 3:
            AddEntry(Command::RunFile, "Executer le script", "F5");
            AddEntry(Command::RunSelection, "Executer la selection / la ligne", "Maj+F5");
            AddEntry(Command::CheckScript, "Verifier (analyse stricte)", "F6");
            AddEntry(Command::CompileScript, "Compiler en .auc", "Maj+F6");
            AddSeparator();
            AddEntry(Command::ClearTerminal, "Effacer le terminal");
            AddEntry(Command::FocusTerminal, "Aller au terminal");
            AddEntry(Command::FocusEditor, "Retour a l'editeur");
            break;
        default:
            AddEntry(Command::Shortcuts, "Raccourcis clavier");
            AddEntry(Command::ShellHelp, "Aide Aura Shell", "F1");
            AddEntry(Command::LanguageGuide, "Guide du langage Aura");
            AddSeparator();
            AddEntry(Command::About, "A propos de l'Editeur");
            break;
        }
    }

    void EditorApplication::OpenMenu(std::size_t menu) {
        if (menu >= MENU_COUNT) return;
        if (m_menu_open == static_cast<std::int32_t>(menu)) {
            CloseMenu();
            return;
        }
        FillMenu(menu);
        const gfx::Rect<std::int32_t> title = MenuTitleRect(menu);
        m_menu_open = static_cast<std::int32_t>(menu);
        m_menu_rect = gfx::Rect<std::int32_t>{title.x, title.y + title.height, 0, 0};
        m_menu_hover = -1;
        Damage();
    }

    void EditorApplication::OpenList(Command command, gfx::Rect<std::int32_t> anchor) {
        m_entry_count = 0;
        const DocumentView* document = ActiveDocument();
        switch (command) {
        case Command::ParagraphStyle:
            for (std::size_t kind = 0; kind < doc::PARAGRAPH_KIND_COUNT; ++kind) {
                AddEntry(Command::ParagraphStyle, StringView{KIND_LABELS[kind]}, nullptr, static_cast<std::int32_t>(kind));
                m_entries[m_entry_count - 1].checked =
                    document != nullptr && static_cast<std::size_t>(document->CurrentKind()) == kind;
            }
            break;
        case Command::FontFamily:
            for (std::size_t family = 0; family < 4; ++family) {
                AddEntry(Command::FontFamily, StringView{FAMILY_LABELS[family]}, nullptr, static_cast<std::int32_t>(family));
                m_entries[m_entry_count - 1].checked =
                    document != nullptr && static_cast<std::size_t>(document->CurrentStyle().font) == family;
            }
            break;
        case Command::FontSize:
            for (const std::int32_t size : FONT_SIZES) {
                BasicText<16> label;
                label.AppendUnsigned(static_cast<std::uint64_t>(size));
                label.Append(" pt");
                AddEntry(Command::FontSize, label.View(), nullptr, size);
                m_entries[m_entry_count - 1].checked =
                    document != nullptr && document->EffectiveSize() == size * doc::POINT;
            }
            break;
        case Command::TextColor:
            for (const NamedColor& color : TEXT_COLORS) {
                AddEntry(Command::TextColor, StringView{color.name}, nullptr, static_cast<std::int32_t>(color.rgba));
                m_entries[m_entry_count - 1].swatch = color.rgba == 0 ? 0x000000FFu : color.rgba;
            }
            break;
        case Command::Highlight:
            for (const NamedColor& color : HIGHLIGHTS) {
                AddEntry(Command::Highlight, StringView{color.name}, nullptr, static_cast<std::int32_t>(color.rgba));
                m_entries[m_entry_count - 1].swatch = color.rgba;
            }
            break;
        case Command::Language:
            AddEntry(Command::Language, "Texte brut", nullptr, static_cast<std::int32_t>(ui::CodeLanguage::Text));
            AddEntry(Command::Language, "Aura Shell", nullptr, static_cast<std::int32_t>(ui::CodeLanguage::AuraShell));
            AddEntry(Command::Language, "C", nullptr, static_cast<std::int32_t>(ui::CodeLanguage::C));
            AddEntry(Command::Language, "C++", nullptr, static_cast<std::int32_t>(ui::CodeLanguage::Cpp));
            break;
        default: return;
        }
        m_menu_open = -2;
        m_menu_rect = gfx::Rect<std::int32_t>{anchor.x, anchor.y + anchor.height + 2, 0, 0};
        m_menu_hover = -1;
        Damage();
    }

    void EditorApplication::CloseMenu() {
        m_menu_open = -1;
        m_menu_hover = -1;
        m_entry_count = 0;
        Damage();
    }

    void EditorApplication::DrawMenu(gfx::Canvas& canvas) {
        if (m_menu_open == -1 || m_entry_count == 0) return;
        const ui::Theme& theme = Theme();
        // Taille : libelle le plus large + raccourci.
        std::int32_t label_width = 0;
        std::int32_t shortcut_width = 0;
        std::int32_t height = 8;
        for (std::size_t index = 0; index < m_entry_count; ++index) {
            const MenuEntry& entry = m_entries[index];
            if (entry.separator) {
                height += SEPARATOR_HEIGHT;
                continue;
            }
            height += ENTRY_HEIGHT;
            const std::int32_t width = gfx::Canvas::TextWidth(entry.label.View());
            if (width > label_width) label_width = width;
            if (entry.shortcut != nullptr) {
                const std::int32_t shortcut = gfx::Canvas::TextWidth(StringView{entry.shortcut});
                if (shortcut > shortcut_width) shortcut_width = shortcut;
            }
        }
        const std::int32_t width = 34 + label_width + (shortcut_width > 0 ? shortcut_width + 30 : 16);
        gfx::Rect<std::int32_t> rect{m_menu_rect.x, m_menu_rect.y, width, height};
        const std::int32_t window_width = m_context.Width();
        const std::int32_t window_height = m_context.Height();
        if (rect.x + rect.width > window_width - 4) rect.x = window_width - 4 - rect.width;
        if (rect.x < 2) rect.x = 2;
        if (rect.y + rect.height > window_height - 4) rect.y = window_height - 4 - rect.height;
        if (rect.y < 2) rect.y = 2;
        m_menu_rect = rect;

        canvas.DrawShadow(rect, 6, 10, 3, theme.palette.shadow);
        canvas.FillRoundedRect(rect, 6, theme.palette.surface);
        canvas.DrawRoundedRect(rect, 6, theme.palette.border);
        std::int32_t y = rect.y + 4;
        for (std::size_t index = 0; index < m_entry_count; ++index) {
            const MenuEntry& entry = m_entries[index];
            if (entry.separator) {
                canvas.FillRect(gfx::Rect<std::int32_t>{rect.x + 8, y + SEPARATOR_HEIGHT / 2, rect.width - 16, 1},
                                theme.palette.border);
                y += SEPARATOR_HEIGHT;
                continue;
            }
            const gfx::Rect<std::int32_t> row{rect.x + 4, y, rect.width - 8, ENTRY_HEIGHT};
            if (static_cast<std::int32_t>(index) == m_menu_hover && entry.enabled) {
                canvas.FillRoundedRect(row, 4, theme.palette.selection);
            }
            const gfx::Color color = entry.enabled ? theme.palette.text : theme.palette.text_dim.WithAlpha(140);
            if (entry.checked) {
                ui::icons::Draw(canvas, ui::Glyph::Check, gfx::Rect<std::int32_t>{row.x + 4, y + 4, 16, 16},
                                theme.palette.accent);
            }
            if (entry.swatch != 0) {
                const gfx::Rect<std::int32_t> swatch{row.x + 6, y + 6, 12, 12};
                canvas.FillRect(swatch, ColorOf(entry.swatch));
                canvas.DrawRect(swatch, theme.palette.border);
            }
            canvas.DrawText(row.x + 26, CenterText(y, ENTRY_HEIGHT), entry.label.View(), color);
            if (entry.shortcut != nullptr) {
                const StringView shortcut{entry.shortcut};
                canvas.DrawText(row.x + row.width - 10 - gfx::Canvas::TextWidth(shortcut), CenterText(y, ENTRY_HEIGHT),
                                shortcut, theme.palette.text_dim);
            }
            y += ENTRY_HEIGHT;
        }
    }

    bool EditorApplication::HandleMenu(const ui::Event& event) {
        if (m_menu_open == -1) return false;
        const auto entry_at = [&](gfx::Point<std::int32_t> point) -> std::int32_t {
            if (!m_menu_rect.Contains(point)) return -1;
            std::int32_t y = m_menu_rect.y + 4;
            for (std::size_t index = 0; index < m_entry_count; ++index) {
                const std::int32_t height = m_entries[index].separator ? SEPARATOR_HEIGHT : ENTRY_HEIGHT;
                if (point.y >= y && point.y < y + height) {
                    return m_entries[index].separator ? -1 : static_cast<std::int32_t>(index);
                }
                y += height;
            }
            return -1;
        };
        const auto activate = [&](std::int32_t index) {
            if (index < 0 || static_cast<std::size_t>(index) >= m_entry_count) return;
            const MenuEntry entry = m_entries[index];
            if (!entry.enabled) return;
            CloseMenu();
            Execute(entry.command, entry.argument);
        };
        switch (event.type) {
        case ui::EventType::MouseMove: {
            m_menu_hover = entry_at(event.position);
            // Glisser d'un titre a l'autre change de menu.
            if (m_menu_open >= 0 && m_menubar.Contains(event.position)) {
                for (std::size_t menu = 0; menu < MENU_COUNT; ++menu) {
                    if (MenuTitleRect(menu).Contains(event.position) && m_menu_open != static_cast<std::int32_t>(menu)) {
                        OpenMenu(menu);
                        break;
                    }
                }
            }
            Damage();
            return true;
        }
        case ui::EventType::MouseDown: {
            const std::int32_t index = entry_at(event.position);
            if (index >= 0) {
                activate(index);
                return true;
            }
            if (m_menu_rect.Contains(event.position)) return true;
            const bool on_title = m_menu_open >= 0 && m_menubar.Contains(event.position);
            CloseMenu();
            if (on_title) {
                for (std::size_t menu = 0; menu < MENU_COUNT; ++menu) {
                    if (MenuTitleRect(menu).Contains(event.position)) return true;  // second clic : ferme
                }
            }
            // Clic ailleurs : le menu se ferme et le clic n'agit pas.
            return true;
        }
        case ui::EventType::MouseUp:
        case ui::EventType::Wheel: return true;
        case ui::EventType::KeyDown: {
            const auto key = static_cast<ui::Key>(event.key);
            const auto step = [&](std::int32_t direction) {
                if (m_entry_count == 0) return;
                std::int32_t index = m_menu_hover;
                for (std::size_t tries = 0; tries < m_entry_count; ++tries) {
                    index += direction;
                    if (index < 0) index = static_cast<std::int32_t>(m_entry_count) - 1;
                    if (index >= static_cast<std::int32_t>(m_entry_count)) index = 0;
                    const MenuEntry& entry = m_entries[index];
                    if (!entry.separator && entry.enabled) break;
                }
                m_menu_hover = index;
            };
            switch (key) {
            case ui::Key::Escape: CloseMenu(); return true;
            case ui::Key::Down: step(1); break;
            case ui::Key::Up: step(-1); break;
            case ui::Key::Left:
            case ui::Key::Right:
                if (m_menu_open >= 0) {
                    const std::int32_t menu =
                        (m_menu_open + (key == ui::Key::Right ? 1 : static_cast<std::int32_t>(MENU_COUNT) - 1)) %
                        static_cast<std::int32_t>(MENU_COUNT);
                    OpenMenu(static_cast<std::size_t>(menu));
                    step(1);
                }
                break;
            case ui::Key::Enter:
            case ui::Key::KP_Enter: activate(m_menu_hover); return true;
            default: break;
            }
            Damage();
            return true;
        }
        case ui::EventType::Text: return true;
        default: return false;
        }
    }

    // ------------------------------------------------------------------
    // Onglets
    // ------------------------------------------------------------------

    void EditorApplication::DrawTabs(void* context, gfx::Canvas& canvas, gfx::Rect<std::int32_t> bounds,
                                     const ui::Theme& theme) {
        auto* self = static_cast<EditorApplication*>(context);
        self->m_tabs_bounds = bounds;
        canvas.FillRect(bounds, theme.palette.background_alt);
        canvas.FillRect(gfx::Rect<std::int32_t>{bounds.x, bounds.y + bounds.height - 1, bounds.width, 1},
                        theme.palette.border);
        std::int32_t x = bounds.x + 4;
        const std::int32_t right = bounds.x + bounds.width - 34;
        for (std::size_t index = 0; index < MAX_TABS; ++index) {
            self->m_tab_rects[index] = gfx::Rect<std::int32_t>{};
            self->m_tab_close[index] = gfx::Rect<std::int32_t>{};
        }
        for (std::size_t index = 0; index < self->m_tab_count; ++index) {
            const Tab& tab = *self->m_tabs[index];
            BasicText<64> title;
            self->TabTitle(tab, title);
            std::int32_t width = gfx::Canvas::TextWidth(title.View()) + 52;
            if (width > 200) width = 200;
            if (width < 90) width = 90;
            if (x + width > right) {
                width = right - x;
                if (width < 40) break;
            }
            const gfx::Rect<std::int32_t> rect{x, bounds.y + 3, width, bounds.height - 3};
            const bool active = index == self->m_active;
            const bool hover = static_cast<std::int32_t>(index) == self->m_tab_hover;
            canvas.FillRect(rect, active ? theme.palette.surface : (hover ? theme.palette.surface_hover
                                                                         : theme.palette.background_alt));
            if (active) {
                canvas.FillRect(gfx::Rect<std::int32_t>{rect.x, rect.y, rect.width, 2}, theme.palette.accent);
            }
            canvas.FillRect(gfx::Rect<std::int32_t>{rect.x + rect.width - 1, rect.y + 4, 1, rect.height - 8},
                            theme.palette.border);
            ui::icons::Draw(canvas, tab.kind == TabKind::Document ? ui::Glyph::Edit : ui::Glyph::File,
                            gfx::Rect<std::int32_t>{rect.x + 6, rect.y + (rect.height - 14) / 2, 14, 14},
                            tab.kind == TabKind::Document ? theme.palette.accent : theme.palette.text_dim);
            canvas.DrawTextClipped(gfx::Rect<std::int32_t>{rect.x + 24, rect.y, rect.width - 48, rect.height},
                                   rect.x + 24, CenterText(rect.y, rect.height), title.View(),
                                   active ? theme.palette.text : theme.palette.text_dim);
            const gfx::Rect<std::int32_t> close{rect.x + rect.width - 22, rect.y + (rect.height - 16) / 2, 16, 16};
            if (tab.Modified() && !hover) {
                canvas.FillCircle(gfx::Point<std::int32_t>{close.x + 8, close.y + 8}, 4, theme.palette.text_dim);
            } else {
                ui::icons::Draw(canvas, ui::Glyph::Close, close, theme.palette.text_dim);
            }
            self->m_tab_rects[index] = rect;
            self->m_tab_close[index] = close;
            x += width;
        }
        self->m_tab_new = gfx::Rect<std::int32_t>{x + 4, bounds.y + 5, 24, bounds.height - 9};
        canvas.FillRoundedRect(self->m_tab_new, 4, theme.palette.surface_alt);
        ui::icons::Draw(canvas, ui::Glyph::Plus, self->m_tab_new, theme.palette.text);
    }

    bool EditorApplication::TabsEvent(void* context, const ui::Event& event) {
        auto* self = static_cast<EditorApplication*>(context);
        if (event.type == ui::EventType::MouseMove) {
            std::int32_t hover = -1;
            for (std::size_t index = 0; index < self->m_tab_count; ++index) {
                if (self->m_tab_rects[index].Contains(event.position)) hover = static_cast<std::int32_t>(index);
            }
            if (hover != self->m_tab_hover) {
                self->m_tab_hover = hover;
                self->Damage();
            }
            return false;
        }
        if (event.type != ui::EventType::MouseDown || !self->m_tabs_bounds.Contains(event.position)) return false;
        if (self->m_tab_new.Contains(event.position)) {
            self->Execute(self->ActiveDocument() != nullptr ? Command::NewDocument : Command::NewText);
            return true;
        }
        for (std::size_t index = 0; index < self->m_tab_count; ++index) {
            if (self->m_tab_close[index].Contains(event.position)) {
                self->CloseTab(index, false);
                return true;
            }
            if (self->m_tab_rects[index].Contains(event.position)) {
                // Clic du milieu : fermeture, comme les navigateurs.
                if ((event.buttons & ui::MIDDLE) != 0) self->CloseTab(index, false);
                else if (index != self->m_active) self->Activate(index);
                else self->FocusEditor();
                return true;
            }
        }
        return true;
    }

    // ------------------------------------------------------------------
    // Barre d'outils
    // ------------------------------------------------------------------

    void EditorApplication::LayoutTools(gfx::Rect<std::int32_t> bounds) {
        m_tool_count = 0;
        const auto add = [&](Command command, StringView label, ui::Glyph glyph, const char* tip, bool gap = false,
                             std::int32_t argument = 0) -> ToolItem* {
            if (m_tool_count >= MAX_TOOLS) return nullptr;
            ToolItem& item = m_tools[m_tool_count++];
            item = ToolItem{};
            item.command = command;
            item.argument = argument;
            item.label.Assign(label);
            item.glyph = glyph;
            item.tip = tip;
            item.gap = gap;
            item.enabled = Enabled(command, argument);
            return &item;
        };
        const ui::CodeEdit* code = ActiveCode();
        DocumentView* document = ActiveDocument();
        const bool compact = Compact();
        add(Command::Save, compact ? StringView{} : StringView{"Enregistrer"}, ui::Glyph::Save, "Enregistrer (Ctrl+S)");
        add(Command::Undo, StringView{}, ui::Glyph::None, "Annuler (Ctrl+Z)", true);
        add(Command::Redo, StringView{}, ui::Glyph::None, "Retablir (Ctrl+Y)");
        if (code != nullptr) {
            add(Command::Dedent, StringView{}, ui::Glyph::Left, "Retirer une tabulation (Maj+Tab)", true);
            add(Command::Indent, StringView{}, ui::Glyph::Right, "Ajouter une tabulation (Tab)");
            add(Command::ToggleComment, StringView{"//"}, ui::Glyph::None, "Commenter / decommenter (Ctrl+/)");
            ToolItem* language = add(Command::Language, StringView{ui::LanguageName(code->Language())}, ui::Glyph::None,
                                     "Langage", true);
            if (language != nullptr) language->dropdown = true;
            ToolItem* run = add(Command::RunFile, compact ? StringView{} : StringView{"Executer"}, ui::Glyph::Play,
                                "Executer le script (F5)", true);
            if (run != nullptr) run->active = m_shell_busy;
            add(Command::RunSelection, compact ? StringView{} : StringView{"Selection"}, ui::Glyph::Next,
                "Executer la selection (Maj+F5)");
            add(Command::ToggleTerminal, StringView{}, ui::Glyph::Terminal, "Terminal (Ctrl+`)", true);
            add(Command::ToggleTree, StringView{}, ui::Glyph::Folder, "Fichiers (Ctrl+Maj+E)");
        } else if (document != nullptr) {
            const doc::CharStyle style = document->CurrentStyle();
            ToolItem* kind = add(Command::ParagraphStyle,
                                 StringView{KIND_LABELS[static_cast<std::size_t>(document->CurrentKind())]},
                                 ui::Glyph::None, "Style de paragraphe", true);
            if (kind != nullptr) kind->dropdown = true;
            ToolItem* family = add(Command::FontFamily, StringView{FAMILY_SHORT[static_cast<std::size_t>(style.font)]},
                                   ui::Glyph::None, "Police");
            if (family != nullptr) family->dropdown = true;
            BasicText<16> size;
            size.AppendUnsigned(static_cast<std::uint64_t>((document->EffectiveSize() + doc::POINT / 2) / doc::POINT));
            ToolItem* sizes = add(Command::FontSize, size.View(), ui::Glyph::None, "Taille");
            if (sizes != nullptr) sizes->dropdown = true;
            struct Flag {
                Command command;
                const char* label;
                std::uint8_t flag;
                const char* tip;
            };
            constexpr Flag FLAGS[] = {{Command::Bold, "G", doc::style::BOLD, "Gras (Ctrl+B)"},
                                      {Command::Italic, "I", doc::style::ITALIC, "Italique (Ctrl+I)"},
                                      {Command::Underline, "S", doc::style::UNDERLINE, "Souligne (Ctrl+U)"},
                                      {Command::Strike, "B", doc::style::STRIKE, "Barre"}};
            for (std::size_t index = 0; index < 4; ++index) {
                ToolItem* item = add(FLAGS[index].command, StringView{FLAGS[index].label}, ui::Glyph::None, FLAGS[index].tip,
                                     index == 0);
                if (item != nullptr) item->active = document->FlagActive(FLAGS[index].flag);
            }
            ToolItem* color = add(Command::TextColor, StringView{"A"}, ui::Glyph::None, "Couleur du texte", true);
            if (color != nullptr) {
                color->dropdown = true;
                color->swatch = style.color == 0 ? 0x000000FFu : style.color;
            }
            ToolItem* highlight = add(Command::Highlight, StringView{"ab"}, ui::Glyph::None, "Surlignage");
            if (highlight != nullptr) {
                highlight->dropdown = true;
                highlight->swatch = style.highlight == 0 ? 0xFFF200FFu : style.highlight;
            }
            const doc::Align align = document->CurrentAlign();
            ToolItem* item = add(Command::AlignLeft, StringView{}, ui::Glyph::None, "Aligner a gauche (Ctrl+L)", true);
            if (item != nullptr) item->active = align == doc::Align::Left;
            item = add(Command::AlignCenter, StringView{}, ui::Glyph::None, "Centrer (Ctrl+E)");
            if (item != nullptr) item->active = align == doc::Align::Center;
            item = add(Command::AlignRight, StringView{}, ui::Glyph::None, "Aligner a droite (Ctrl+R)");
            if (item != nullptr) item->active = align == doc::Align::Right;
            item = add(Command::AlignJustify, StringView{}, ui::Glyph::None, "Justifier (Ctrl+J)");
            if (item != nullptr) item->active = align == doc::Align::Justify;
            item = add(Command::Bullets, StringView{}, ui::Glyph::None, "Liste a puces", true);
            if (item != nullptr) item->active = document->CurrentList() == doc::ListKind::Bullet;
            item = add(Command::Numbering, StringView{}, ui::Glyph::None, "Liste numerotee");
            if (item != nullptr) item->active = document->CurrentList() == doc::ListKind::Numbered;
            add(Command::InsertTable, StringView{}, ui::Glyph::None, "Inserer un tableau", true);
            add(Command::InsertImage, StringView{}, ui::Glyph::Image, "Inserer une image");
            add(Command::InsertContents, StringView{}, ui::Glyph::None, "Table des matieres");
            add(Command::InsertPageBreak, StringView{}, ui::Glyph::None, "Saut de page");
            if (document->InTable()) {
                add(Command::RowBelow, StringView{"+L"}, ui::Glyph::None, "Ajouter une ligne", true);
                add(Command::ColumnRight, StringView{"+C"}, ui::Glyph::None, "Ajouter une colonne");
                add(Command::DeleteRow, StringView{"-L"}, ui::Glyph::None, "Supprimer la ligne");
                add(Command::DeleteColumn, StringView{"-C"}, ui::Glyph::None, "Supprimer la colonne");
            }
            add(Command::PageSetup, compact ? StringView{} : StringView{"Page"}, ui::Glyph::File, "Mise en page", true);
            add(Command::ExportPdf, StringView{"PDF"}, ui::Glyph::None, "Exporter en PDF (Ctrl+P)");
        }
        // Placement de gauche a droite ; ce qui deborde est masque.
        std::int32_t x = bounds.x + 6;
        const std::int32_t height = bounds.height - 8;
        for (std::size_t index = 0; index < m_tool_count; ++index) {
            ToolItem& item = m_tools[index];
            if (item.gap) x += 9;
            std::int32_t width = 8;
            if (item.glyph != ui::Glyph::None || item.label.Empty()) width += 18;
            if (!item.label.Empty()) width += gfx::Canvas::TextWidth(item.label.View()) + (item.glyph != ui::Glyph::None ? 6 : 4);
            if (item.dropdown) width += 14;
            if (width < 28) width = 28;
            item.rect = gfx::Rect<std::int32_t>{x, bounds.y + 4, width, height};
            if (x + width > bounds.x + bounds.width - 4) {
                item.rect = gfx::Rect<std::int32_t>{};
                m_tool_count = index;
                break;
            }
            x += width + 3;
        }
    }

    void EditorApplication::DrawTools(void* context, gfx::Canvas& canvas, gfx::Rect<std::int32_t> bounds,
                                      const ui::Theme& theme) {
        auto* self = static_cast<EditorApplication*>(context);
        self->m_tools_bounds = bounds;
        canvas.FillRect(bounds, theme.palette.surface);
        canvas.FillRect(gfx::Rect<std::int32_t>{bounds.x, bounds.y + bounds.height - 1, bounds.width, 1},
                        theme.palette.border);
        self->LayoutTools(bounds);
        for (std::size_t index = 0; index < self->m_tool_count; ++index) {
            const ToolItem& item = self->m_tools[index];
            if (item.gap && index != 0) {
                canvas.FillRect(gfx::Rect<std::int32_t>{item.rect.x - 6, item.rect.y + 4, 1, item.rect.height - 8},
                                theme.palette.border);
            }
            const bool hover = static_cast<std::int32_t>(index) == self->m_tool_hover && item.enabled;
            if (item.active || hover) {
                canvas.FillRoundedRect(item.rect, 5, item.active ? theme.palette.selection : theme.palette.surface_hover);
            }
            if (item.dropdown) canvas.DrawRoundedRect(item.rect, 5, theme.palette.border);
            const gfx::Color color = item.enabled ? theme.palette.text : theme.palette.text_dim.WithAlpha(120);
            std::int32_t x = item.rect.x + 4;
            if (item.glyph != ui::Glyph::None) {
                ui::icons::Draw(canvas, item.glyph, gfx::Rect<std::int32_t>{x, item.rect.y + (item.rect.height - 18) / 2, 18, 18},
                                item.command == Command::RunFile && item.enabled ? theme.palette.success : color);
                x += 22;
            } else if (item.label.Empty()) {
                DrawFormatIcon(canvas, item.command, gfx::Rect<std::int32_t>{x, item.rect.y, 18, item.rect.height}, color);
                x += 22;
            }
            if (!item.label.Empty()) {
                const std::int32_t y = CenterText(item.rect.y, item.rect.height);
                const bool bold = item.command == Command::Bold;
                canvas.DrawText(x, y, item.label.View(), color);
                if (bold) canvas.DrawText(x + 1, y, item.label.View(), color);
                const std::int32_t width = gfx::Canvas::TextWidth(item.label.View());
                if (item.command == Command::Italic) {
                    // Italique figure : trait oblique sous la lettre.
                    canvas.DrawLine({x + width, y + 3}, {x - 1, y + gfx::Canvas::LineHeight() - 3}, color);
                }
                if (item.command == Command::Underline) {
                    canvas.FillRect(gfx::Rect<std::int32_t>{x, y + gfx::Canvas::LineHeight() - 2, width, 1}, color);
                }
                if (item.command == Command::Strike) {
                    canvas.FillRect(gfx::Rect<std::int32_t>{x - 1, y + gfx::Canvas::LineHeight() / 2, width + 2, 1}, color);
                }
                if (item.swatch != 0) {
                    canvas.FillRect(gfx::Rect<std::int32_t>{x - 2, item.rect.y + item.rect.height - 6, width + 4, 3},
                                    ColorOf(item.swatch));
                }
                x += width + 4;
            }
            if (item.dropdown) {
                ui::icons::Draw(canvas, ui::Glyph::Down,
                                gfx::Rect<std::int32_t>{item.rect.x + item.rect.width - 15, item.rect.y + (item.rect.height - 10) / 2, 10, 10},
                                theme.palette.text_dim);
            }
        }
        // Bulle d'aide de l'outil survole.
        if (self->m_tool_hover >= 0 && static_cast<std::size_t>(self->m_tool_hover) < self->m_tool_count &&
            self->m_menu_open == -1) {
            const ToolItem& item = self->m_tools[self->m_tool_hover];
            if (item.tip != nullptr) {
                const StringView tip{item.tip};
                const std::int32_t width = gfx::Canvas::TextWidth(tip) + 12;
                const std::int32_t right = bounds.x + bounds.width - 4;
                std::int32_t x = item.rect.x;
                if (x + width > right) x = right - width;
                self->m_tip_rect = gfx::Rect<std::int32_t>{x, item.rect.y + item.rect.height + 6, width, 22};
                self->m_tip.Assign(tip);
            }
        } else {
            self->m_tip.Clear();
        }
    }

    bool EditorApplication::ToolsEvent(void* context, const ui::Event& event) {
        auto* self = static_cast<EditorApplication*>(context);
        if (event.type == ui::EventType::MouseMove) {
            std::int32_t hover = -1;
            if (self->m_tools_bounds.Contains(event.position)) {
                for (std::size_t index = 0; index < self->m_tool_count; ++index) {
                    if (self->m_tools[index].rect.Contains(event.position)) hover = static_cast<std::int32_t>(index);
                }
            }
            if (hover != self->m_tool_hover) {
                self->m_tool_hover = hover;
                self->Damage();
            }
            return false;
        }
        if (event.type != ui::EventType::MouseDown || !self->m_tools_bounds.Contains(event.position)) return false;
        for (std::size_t index = 0; index < self->m_tool_count; ++index) {
            const ToolItem& item = self->m_tools[index];
            if (!item.rect.Contains(event.position)) continue;
            if (!item.enabled) return true;
            self->m_tool_hover = -1;
            if (item.dropdown) {
                self->OpenList(item.command, item.rect);
            } else {
                self->Execute(item.command, item.argument);
                // L'editeur garde le focus apres un clic d'outil.
                if (item.command != Command::ToggleTerminal) self->FocusEditor();
            }
            return true;
        }
        return true;
    }

    // ------------------------------------------------------------------
    // Barre d'etat
    // ------------------------------------------------------------------

    void EditorApplication::DrawStatus(void* context, gfx::Canvas& canvas, gfx::Rect<std::int32_t> bounds,
                                       const ui::Theme& theme) {
        auto* self = static_cast<EditorApplication*>(context);
        canvas.FillRect(bounds, theme.palette.surface_alt);
        canvas.FillRect(gfx::Rect<std::int32_t>{bounds.x, bounds.y, bounds.width, 1}, theme.palette.border);
        const std::int32_t y = CenterText(bounds.y, bounds.height);
        // A droite : position et informations de l'onglet.
        BasicText<160> info;
        if (const ui::CodeEdit* code = self->ActiveCode()) {
            info.Append("Ln ");
            info.AppendUnsigned(code->CursorLine());
            info.Append(", Col ");
            info.AppendUnsigned(code->CursorColumn());
            if (code->Buffer().HasSelection()) {
                info.Append(" (");
                info.AppendUnsigned(code->Buffer().SelectionEnd() - code->Buffer().SelectionStart());
                info.Append(" sel.)");
            }
            info.Append("   ");
            info.AppendUnsigned(code->LineCount());
            info.Append(code->LineCount() > 1 ? " lignes   " : " ligne   ");
            info.Append(ui::LanguageName(code->Language()));
            info.Append("   UTF-8");
        } else if (const DocumentView* document = self->ActiveDocument()) {
            const doc::Document& model = document->Document();
            info.Append("Page ");
            info.AppendUnsigned(document->CaretPage() + 1);
            info.Append("/");
            info.AppendUnsigned(document->Layout().PageCount());
            info.Append("   ");
            info.AppendUnsigned(model.WordCount());
            info.Append(" mots   ");
            info.Append(doc::PageFormatName(model.page.format));
            info.Append(model.page.landscape ? " paysage   " : " portrait   ");
            info.AppendUnsigned(static_cast<std::uint64_t>(document->EffectiveZoom()));
            info.Append(" %");
        }
        const std::int32_t info_width = gfx::Canvas::TextWidth(info.View());
        canvas.DrawText(bounds.x + bounds.width - info_width - 10, y, info.View(), theme.palette.text_dim);
        // A gauche : message, ou etat du fichier.
        BasicText<200> left;
        gfx::Color color = theme.palette.text_dim;
        if (!self->m_status.Empty()) {
            left.Append(self->m_status.View());
            color = self->m_status_error ? theme.palette.danger : theme.palette.text;
        } else if (Tab* tab = self->Active()) {
            left.Append(tab->Modified() ? "Modifie" : (tab->path.Empty() ? "Non enregistre" : "Enregistre"));
            if (self->m_shell_busy) left.Append("   - execution en cours...");
        } else {
            left.Append("Pret");
        }
        canvas.DrawTextClipped(gfx::Rect<std::int32_t>{bounds.x + 8, bounds.y, bounds.width - info_width - 28, bounds.height},
                               bounds.x + 10, y, left.View(), color);
    }

    // ------------------------------------------------------------------
    // Accueil (aucun onglet)
    // ------------------------------------------------------------------

    void EditorApplication::DrawWelcome(void* context, gfx::Canvas& canvas, gfx::Rect<std::int32_t> bounds,
                                        const ui::Theme& theme) {
        auto* self = static_cast<EditorApplication*>(context);
        canvas.FillRect(bounds, theme.palette.background);
        const std::int32_t width = bounds.width < 360 ? bounds.width - 20 : 340;
        const std::int32_t x = bounds.x + (bounds.width - width) / 2;
        std::int32_t y = bounds.y + bounds.height / 2 - 150;
        if (y < bounds.y + 10) y = bounds.y + 10;
        canvas.DrawText(x, y, "Editeur", theme.palette.text, 2);
        y += gfx::Canvas::LineHeight(2) + 6;
        canvas.DrawText(x, y, "Code Aura Shell, C, C++ et documents mis en page", theme.palette.text_dim);
        y += gfx::Canvas::LineHeight() + 18;
        struct Choice {
            ui::Glyph glyph;
            const char* label;
            const char* shortcut;
        };
        constexpr Choice CHOICES[5] = {{ui::Glyph::File, "Nouveau fichier de texte brute", "Ctrl+N"},
                                       {ui::Glyph::Code, "Nouveau fichier de code", "Ctrl+Alt+N"},
                                       {ui::Glyph::Edit, "Nouveau document (.docdb)", "Ctrl+Maj+N"},
                                       {ui::Glyph::Search, "Ouvrir un fichier...", "Ctrl+O"},
                                       {ui::Glyph::Folder, "Ouvrir un dossier (projet)...", "Ctrl+Maj+O"}};
        for (std::size_t index = 0; index < 4; ++index) {
            const gfx::Rect<std::int32_t> rect{x, y, width, 38};
            self->m_welcome_buttons[index] = rect;
            const bool hover = static_cast<std::int32_t>(index) == self->m_welcome_hover;
            canvas.FillRoundedRect(rect, 8, hover ? theme.palette.surface_hover : theme.palette.surface);
            canvas.DrawRoundedRect(rect, 8, theme.palette.border);
            ui::icons::Draw(canvas, CHOICES[index].glyph, gfx::Rect<std::int32_t>{rect.x + 12, rect.y + 10, 18, 18},
                            theme.palette.accent);
            canvas.DrawText(rect.x + 40, CenterText(rect.y, rect.height), StringView{CHOICES[index].label},
                            theme.palette.text);
            const StringView shortcut{CHOICES[index].shortcut};
            canvas.DrawText(rect.x + rect.width - 12 - gfx::Canvas::TextWidth(shortcut), CenterText(rect.y, rect.height),
                            shortcut, theme.palette.text_dim);
            y += 46;
        }
    }

    bool EditorApplication::WelcomeEvent(void* context, const ui::Event& event) {
        auto* self = static_cast<EditorApplication*>(context);
        if (event.type != ui::EventType::MouseDown && event.type != ui::EventType::MouseMove) return false;
        std::int32_t index = -1;
        for (std::size_t choice = 0; choice < 4; ++choice) {
            if (self->m_welcome_buttons[choice].Contains(event.position)) index = static_cast<std::int32_t>(choice);
        }
        if (event.type == ui::EventType::MouseMove) {
            if (index != self->m_welcome_hover) {
                self->m_welcome_hover = index;
                self->Damage();
            }
            return false;
        }
        constexpr Command COMMANDS[5] = {Command::NewText, Command::NewCode, Command::NewDocument, Command::Open, Command::OpenFolder};
        if (index < 0) return false;
        self->Execute(COMMANDS[index]);
        return true;
    }

} /* namespace aura::editor */
