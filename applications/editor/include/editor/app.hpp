#pragma once

/**
 * @file app.hpp
 * @brief Application Editeur : code (Aura Shell, C, C++, texte) et documents.
 *
 * Disposition (bureau) :
 *
 *     +-------------------------------------------------------------+
 *     | File  Edit  View  Run  Help                    (menus)      |
 *     | [onglet 1] [onglet 2*] [+]                     (onglets)    |
 *     | outils de l'onglet (code ou mise en forme)                  |
 *     +-------------------------------------------+-----------------+
 *     | editeur de code / pages du document       | arborescence    |
 *     |                                           | du projet       |
 *     +-------------------------------------------+-----------------+
 *     | terminal Aura integre                                       |
 *     | barre d'etat                                                |
 *     +-------------------------------------------------------------+
 *
 * Les menus deroulants et les boites de dialogue sont dessines dans la couche
 * superieure (`DrawOverlay`) ; un seul widget a le focus clavier a la fois
 * (choisi au clic, voir `OnEvent`).
 */

#include <cstddef>
#include <cstdint>

#include "app/widget_application.hpp"
#include "editor/doc_view.hpp"
#include "editor/file_tree.hpp"
#include "editor/files.hpp"
#include "ui/terminal_view.hpp"
#include "ui/widgets/code_edit.hpp"
#include "ui/widgets/text_input.hpp"

namespace aura::editor {

    // ------------------------------------------------------------------
    // Commandes (menus, barre d'outils, raccourcis)
    // ------------------------------------------------------------------
    enum class Command : std::uint8_t {
        None,
        // File
        NewText, NewCode, NewDocument,
        Open, OpenFolder, Save, SaveAs, SaveAll, ExportPdf, PageSetup, DocumentTitle,
        CloseTab, RefreshTree,
        // Edit
        Undo, Redo, Cut, Copy, Paste, SelectAll, Indent, Dedent, Comment, Uncomment, ToggleComment,
        InsertSnippet,
        InsertTable, InsertImage, InsertContents, InsertPageBreak,
        RowAbove, RowBelow, ColumnLeft, ColumnRight, DeleteRow, DeleteColumn,
        // View
        Language, ToggleTree, ToggleTerminal, ToggleLineNumbers, ZoomIn, ZoomOut, ZoomReset, ZoomFit,
        // Run
        RunFile, RunSelection, CheckScript, CompileScript, ClearTerminal, FocusTerminal, FocusEditor,
        // Help
        Shortcuts, ShellHelp, LanguageGuide, About,
        // Mise en forme (documents)
        Bold, Italic, Underline, Strike, ClearFormat, ParagraphStyle, FontFamily, FontSize, FontGrow, FontShrink,
        TextColor, Highlight, AlignLeft, AlignCenter, AlignRight, AlignJustify, Bullets, Numbering,
        // Interne
        SelectTab, OpenMenu,
    };

    /// Entree d'un menu deroulant (ou d'une liste de la barre d'outils).
    struct MenuEntry {
        Command command = Command::None;
        std::int32_t argument = 0;
        aura::kernel::lib::BasicText<48> label{};
        const char* shortcut = nullptr;
        bool separator = false;
        bool checked = false;
        bool enabled = true;
        std::uint32_t swatch = 0;  ///< couleur RGBA affichee devant le libelle
    };

    /// Bouton de la barre d'outils (place a chaque dessin).
    struct ToolItem {
        Command command = Command::None;
        std::int32_t argument = 0;
        aura::kernel::lib::BasicText<24> label{};
        ui::Glyph glyph = ui::Glyph::None;
        gfx::Rect<std::int32_t> rect{};
        bool active = false;
        bool enabled = true;
        bool dropdown = false;  ///< ouvre une liste
        bool gap = false;       ///< separateur avant le bouton
        std::uint32_t swatch = 0;
        const char* tip = nullptr;
    };

    enum class TabKind : std::uint8_t { Code, Document };

    struct Tab {
        TabKind kind = TabKind::Code;
        PathText path{};  ///< vide : sans titre
        std::uint32_t number = 0;  ///< « Sans titre n »
        ui::CodeEdit* code = nullptr;
        DocumentView* document = nullptr;
        ~Tab();
        [[nodiscard]] ui::Widget& View() const;
        [[nodiscard]] bool Modified() const;
    };

    /// Modeles Aura Shell du menu Edition (syntaxe typee, templates, RAII).
    [[nodiscard]] std::size_t SnippetCount();
    [[nodiscard]] const char* SnippetLabel(std::size_t index);

    enum class DialogKind : std::uint8_t {
        None, Prompt, PageSetup, Table, Confirm, Info,
    };

    /// Action differee d'une boite de saisie de chemin.
    enum class PromptAction : std::uint8_t {
        Open, OpenFolder, SaveAs, ExportPdf, InsertImage, DocumentTitle,
    };

    class EditorApplication final : public app::WidgetApp<20 * 1024> {
    public:
        static constexpr std::size_t MAX_TABS = 12;
        static constexpr std::size_t MAX_MENU = 34;
        static constexpr std::size_t MAX_TOOLS = 40;

        explicit EditorApplication(app::Context& context);
        ~EditorApplication() override;

        void OnMessage(const aura::kernel::proc::Message& message) override;
        bool OnEvent(const ui::Event& event) override;
        void OnTick(std::uint64_t uptime_ms) override;

    protected:
        void Build(ui::NodeBuilder& root) override;
        bool OnShortcut(const ui::Event& event) override;
        void DrawOverlay(gfx::Canvas& canvas) override;
        bool HandleOverlay(const ui::Event& event) override;

    private:
        // --- Onglets et fichiers (app.cpp) ---
        Tab* NewTab(TabKind kind);
        void Activate(std::size_t index);
        void CloseTab(std::size_t index, bool force);
        [[nodiscard]] Tab* Active() const { return m_tab_count == 0 ? nullptr : m_tabs[m_active]; }
        [[nodiscard]] ui::CodeEdit* ActiveCode() const;
        [[nodiscard]] DocumentView* ActiveDocument() const;
        [[nodiscard]] std::int32_t FindTab(StringView path) const;
        void OpenPath(StringView path);
        void OpenFolder(StringView path);
        bool SaveTab(Tab& tab, StringView path);
        void SaveActive(bool ask_path);
        void ExportPdf(StringView path);
        void InsertImage(StringView path);
        void TabTitle(const Tab& tab, aura::kernel::lib::BasicText<64>& out) const;
        void Status(StringView text, bool error = false);
        void FocusOnly(ui::Widget* widget);
        void FocusEditor();

        // --- Commandes (app.cpp) ---
        void Execute(Command command, std::int32_t argument = 0);
        [[nodiscard]] bool Enabled(Command command, std::int32_t argument) const;
        [[nodiscard]] bool Checked(Command command, std::int32_t argument) const;
        void RunActive(bool selection);
        /// `compile(script)` : analyse stricte, ou ecriture du `.auc` voisin.
        void CompileActive(bool write);
        /// Insere le modele Aura `index` (voir AURA_SNIPPETS dans app.cpp).
        void InsertSnippet(std::size_t index);
        /// Ctrl+Espace : complete le mot sous le curseur (shell::Complete).
        void CompleteCode();
        /// Noms declares dans le script ouvert, puis ceux de la session.
        static void ListFileSymbols(void* context, void (*add)(void*, StringView, int), void* add_context);
        void SubmitShell(StringView line);
        void EndOutputLine();
        void SendSecret(StringView secret, bool cancelled);
        static void OnSubmit(void* context, StringView line);
        static void OnSecret(void* context, StringView secret, bool cancelled);
        static void ListSymbols(void* context, void (*add)(void*, StringView, int), void* add_context);
        static bool ListDirectory(void* context, StringView directory, std::size_t index, String& name,
                                  bool& is_directory);
        static void OnTreeOpen(void* context, StringView path);

        // --- Menus, onglets, outils, barre d'etat (chrome.cpp) ---
        static void DrawMenuBar(void* context, gfx::Canvas& canvas, gfx::Rect<std::int32_t> bounds,
                                const ui::Theme& theme);
        static bool MenuBarEvent(void* context, const ui::Event& event);
        static void DrawTabs(void* context, gfx::Canvas& canvas, gfx::Rect<std::int32_t> bounds,
                             const ui::Theme& theme);
        static bool TabsEvent(void* context, const ui::Event& event);
        static void DrawTools(void* context, gfx::Canvas& canvas, gfx::Rect<std::int32_t> bounds,
                              const ui::Theme& theme);
        static bool ToolsEvent(void* context, const ui::Event& event);
        static void DrawStatus(void* context, gfx::Canvas& canvas, gfx::Rect<std::int32_t> bounds,
                               const ui::Theme& theme);
        static void DrawWelcome(void* context, gfx::Canvas& canvas, gfx::Rect<std::int32_t> bounds,
                                const ui::Theme& theme);
        static bool WelcomeEvent(void* context, const ui::Event& event);
        void FillMenu(std::size_t menu);
        void OpenMenu(std::size_t menu);
        void OpenList(Command command, gfx::Rect<std::int32_t> anchor);
        void AddEntry(Command command, StringView label, const char* shortcut = nullptr, std::int32_t argument = 0);
        void AddSeparator();
        void LayoutTools(gfx::Rect<std::int32_t> bounds);
        void CloseMenu();
        void DrawMenu(gfx::Canvas& canvas);
        bool HandleMenu(const ui::Event& event);
        [[nodiscard]] gfx::Rect<std::int32_t> MenuTitleRect(std::size_t menu) const;

        // --- Boites de dialogue (dialogs.cpp) ---
        void Prompt(PromptAction action, StringView title, StringView value);
        void AcceptPrompt();
        void ShowPageSetup();
        void ShowTableDialog();
        void Confirm(StringView text, std::size_t tab);
        void ShowInfo(StringView title, StringView text);
        void CloseDialog();
        void DrawDialog(gfx::Canvas& canvas);
        bool HandleDialog(const ui::Event& event);
        void CompletePath();
        static void OnPromptSubmit(void* context, StringView value);

        // --- Etat ---
        Tab* m_tabs[MAX_TABS]{};
        std::size_t m_tab_count = 0;
        std::size_t m_active = 0;
        std::uint32_t m_untitled = 0;
        Tab* m_closing[MAX_TABS]{};  ///< fermes, detruits a la reconstruction
        std::size_t m_closing_count = 0;
        std::size_t m_tab_scroll = 0;
        gfx::Rect<std::int32_t> m_tab_rects[MAX_TABS]{};
        gfx::Rect<std::int32_t> m_tab_close[MAX_TABS]{};
        gfx::Rect<std::int32_t> m_tab_new{};
        gfx::Rect<std::int32_t> m_tabs_bounds{};
        gfx::Rect<std::int32_t> m_welcome_buttons[4]{};
        std::int32_t m_welcome_hover = -1;
        std::int32_t m_tab_hover = -1;

        ui::TerminalView m_terminal;
        FileTree m_tree;
        bool m_show_tree = true;
        bool m_show_terminal = true;
        bool m_line_numbers = true;
        std::int32_t m_code_scale = 1;

        // Menus
        gfx::Rect<std::int32_t> m_menubar{};
        std::int32_t m_menu_open = -1;  ///< menu de la barre ; -2 : liste d'outil
        std::int32_t m_menu_hover = -1;
        std::int32_t m_title_hover = -1;
        gfx::Rect<std::int32_t> m_menu_rect{};
        MenuEntry m_entries[MAX_MENU]{};
        std::size_t m_entry_count = 0;

        // Barre d'outils
        gfx::Rect<std::int32_t> m_tools_bounds{};
        ToolItem m_tools[MAX_TOOLS]{};
        std::size_t m_tool_count = 0;
        std::int32_t m_tool_hover = -1;
        std::uint32_t m_tools_revision = 0;
        aura::kernel::lib::BasicText<64> m_tip{};
        gfx::Rect<std::int32_t> m_tip_rect{};

        // Boites de dialogue
        DialogKind m_dialog = DialogKind::None;
        PromptAction m_prompt_action = PromptAction::Open;
        aura::kernel::lib::BasicText<64> m_dialog_title{};
        aura::kernel::lib::BasicText<512> m_dialog_text{};
        ui::TextInput m_input;
        gfx::Rect<std::int32_t> m_dialog_rect{};
        doc::PageSetup m_page_draft{};
        std::int32_t m_rows_draft = 3;
        std::int32_t m_columns_draft = 3;
        std::size_t m_confirm_tab = 0;
        Tab* m_pending_close = nullptr;  ///< a fermer apres « Enregistrer sous »
        struct DialogButton {
            gfx::Rect<std::int32_t> rect{};
            std::int32_t action = 0;
            aura::kernel::lib::BasicText<32> label{};
            bool primary = false;
            bool active = false;
        };
        static constexpr std::size_t MAX_BUTTONS = 24;
        DialogButton m_buttons[MAX_BUTTONS]{};
        std::size_t m_button_count = 0;

        // Barre d'etat
        aura::kernel::lib::BasicText<160> m_status{};
        bool m_status_error = false;
        std::uint64_t m_status_time = 0;
        std::uint64_t m_now = 0;
        bool m_shell_busy = false;
    };

} /* namespace aura::editor */
