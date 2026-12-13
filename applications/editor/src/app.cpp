#include "editor/app.hpp"

#include "doc/docdb.hpp"
#include "doc/pdf.hpp"
#include "doc/image.hpp"
#include "kernel/memory.hpp"
#include "runtime/clipboard.hpp"
#include "runtime/shell_state.hpp"
#include "shell/catalog.hpp"
#include "shell/completion.hpp"
#include "service/protocol.hpp"
#include "sys/abi.hpp"

namespace aura::editor {

    using aura::kernel::lib::BasicText;
    using aura::kernel::lib::SmallText;

    namespace {

        struct Snippet {
            const char* label;
            const char* text;
        };

        // Modeles inseres au curseur ; chaque ligne apres la premiere reprend
        // l'indentation de la ligne courante.
        constexpr Snippet AURA_SNIPPETS[] = {
            {"fonction typee", "fn nom(a: int, b: int) -> int {\n    return a + b\n}\n"},
            {"fonction template",
             "fn plus_grand<T: comparable>(a: T, b: T) -> T {\n    if a > b { return a }\n    return b\n}\n"},
            {"classe template", "class Boite<T> {\n    let valeur: T = nil\n    fn init(v: T) { this.valeur = v }\n}\n"},
            {"classe RAII (own, drop)",
             "class Ressource {\n    fn init() { echo(\"ouverte\") }\n    fn drop() { echo(\"liberee\") }\n}\n"
             "fn utiliser() {\n    let _r = own new Ressource()\n}\n"},
            {"pointeurs share et weak",
             "let a = share [1, 2, 3]\nlet w = weak a\nif alive(w) { echo(count(*lock(w))) }\n"},
            {"enum @text", "@text enum Etat { Actif, Inactif }\necho(Etat.from(\"Actif\"))\n"},
            {"nombres", "let octet: uint8 = 255\nlet x: float32 = 1.5\necho(int16(octet) + 1, x * 2)\n"},
        };

        constexpr std::size_t SNIPPET_COUNT = sizeof(AURA_SNIPPETS) / sizeof(AURA_SNIPPETS[0]);

    } /* namespace */

    std::size_t SnippetCount() { return SNIPPET_COUNT; }

    const char* SnippetLabel(std::size_t index) { return index < SNIPPET_COUNT ? AURA_SNIPPETS[index].label : ""; }

    // ------------------------------------------------------------------
    // Onglets
    // ------------------------------------------------------------------

    Tab::~Tab() {
        delete code;
        delete document;
    }

    ui::Widget& Tab::View() const {
        if (kind == TabKind::Document) return *document;
        return *code;
    }

    bool Tab::Modified() const {
        return kind == TabKind::Document ? document->IsModified() : code->IsModified();
    }

    EditorApplication::EditorApplication(app::Context& context) : WidgetApp(context) {
        m_terminal.SetPrompt("aura> ");
        m_terminal.SetSubmitCallback(&EditorApplication::OnSubmit, this);
        m_terminal.SetSecretCallback(&EditorApplication::OnSecret, this);
        m_terminal.SetWrap(true);
        shell::CompletionSources sources;
        sources.symbols = &EditorApplication::ListSymbols;
        sources.list_directory = &EditorApplication::ListDirectory;
        sources.context = this;
        m_terminal.SetCompletionSources(sources);
        m_terminal.WriteLine("Terminal Aura integre - F5 : executer, F6 : verifier, F1 : aide du mot sous le curseur",
                             ui::TextStyle::Dim);

        m_tree.SetOpenCallback(&EditorApplication::OnTreeOpen, this);
        m_input.SetSubmitCallback(&EditorApplication::OnPromptSubmit, this);
        m_input.SetMaxLength(MAX_PATH - 8);

        const StringView argument = context.Argument();
        if (argument.Empty()) {
            m_tree.SetRoot(StringView{"/"});
        } else if (IsDirectory(argument)) {
            OpenFolder(argument);
        } else {
            m_tree.SetRoot(DirName(argument));
            OpenPath(argument);
        }
        if (context.Compact()) {
            m_show_tree = false;
            m_show_terminal = false;
        }
    }

    EditorApplication::~EditorApplication() {
        for (std::size_t index = 0; index < m_tab_count; ++index) delete m_tabs[index];
        m_tab_count = 0;
        m_input.Wipe();
    }

    Tab* EditorApplication::NewTab(TabKind kind) {
        if (m_tab_count == MAX_TABS) {
            Status("12 onglets au plus : fermez-en un", true);
            return nullptr;
        }
        auto* tab = new Tab{};
        if (tab == nullptr) {
            Status("memoire insuffisante", true);
            return nullptr;
        }
        tab->kind = kind;
        if (kind == TabKind::Document) {
            tab->document = new DocumentView{};
        } else {
            tab->code = new ui::CodeEdit{};
        }
        if ((kind == TabKind::Document && tab->document == nullptr) || (kind == TabKind::Code && tab->code == nullptr)) {
            delete tab;
            Status("memoire insuffisante", true);
            return nullptr;
        }
        if (tab->code != nullptr) {
            tab->code->SetLineNumbers(m_line_numbers);
            tab->code->SetScale(m_code_scale);
        }
        m_tabs[m_tab_count++] = tab;
        Activate(m_tab_count - 1);
        return tab;
    }

    void EditorApplication::Activate(std::size_t index) {
        if (index >= m_tab_count) return;
        m_active = index;
        FocusOnly(&m_tabs[index]->View());
        m_tools_revision = 0;
        RequestRebuild();
    }

    void EditorApplication::CloseTab(std::size_t index, bool force) {
        if (index >= m_tab_count) return;
        Tab* tab = m_tabs[index];
        if (!force && tab->Modified()) {
            BasicText<64> title;
            TabTitle(*tab, title);
            BasicText<160> text;
            text.Append("\"");
            text.Append(title.View());
            text.Append("\" a ete modifie. Enregistrer avant de fermer ?");
            Confirm(text.View(), index);
            return;
        }
        // Le widget est encore dans l'arbre : il est detruit apres la
        // reconstruction (voir Build), jamais pendant la distribution.
        tab->View().SetVisible(false);
        for (std::size_t position = index + 1; position < m_tab_count; ++position) m_tabs[position - 1] = m_tabs[position];
        m_tabs[--m_tab_count] = nullptr;
        m_closing[m_closing_count++] = tab;
        if (m_active >= m_tab_count) m_active = m_tab_count == 0 ? 0 : m_tab_count - 1;
        else if (m_active > index) --m_active;
        if (m_tab_count != 0) FocusOnly(&m_tabs[m_active]->View());
        m_tools_revision = 0;
        RequestRebuild();
    }

    ui::CodeEdit* EditorApplication::ActiveCode() const {
        Tab* tab = Active();
        return tab != nullptr && tab->kind == TabKind::Code ? tab->code : nullptr;
    }

    DocumentView* EditorApplication::ActiveDocument() const {
        Tab* tab = Active();
        return tab != nullptr && tab->kind == TabKind::Document ? tab->document : nullptr;
    }

    std::int32_t EditorApplication::FindTab(StringView path) const {
        for (std::size_t index = 0; index < m_tab_count; ++index) {
            if (!m_tabs[index]->path.Empty() && m_tabs[index]->path.View() == path) return static_cast<std::int32_t>(index);
        }
        return -1;
    }

    void EditorApplication::TabTitle(const Tab& tab, BasicText<64>& out) const {
        out.Clear();
        if (!tab.path.Empty()) {
            out.Append(BaseName(tab.path.View()));
            return;
        }
        out.Append(tab.kind == TabKind::Document ? "Document " : "Sans titre ");
        out.AppendUnsigned(tab.number);
    }

    void EditorApplication::Status(StringView text, bool error) {
        m_status.Assign(text);
        m_status_error = error;
        m_status_time = m_now;
        Damage();
    }

    void EditorApplication::FocusOnly(ui::Widget* widget) {
        for (std::size_t index = 0; index < m_tab_count; ++index) {
            ui::Widget& view = m_tabs[index]->View();
            if (&view != widget && view.HasFocus()) view.SetFocus(false);
        }
        if (&m_tree != widget && m_tree.HasFocus()) m_tree.SetFocus(false);
        if (&m_terminal != widget && m_terminal.HasFocus()) m_terminal.SetFocus(false);
        if (widget != nullptr) widget->SetFocus(true);
    }

    void EditorApplication::FocusEditor() {
        Tab* tab = Active();
        FocusOnly(tab != nullptr ? &tab->View() : nullptr);
    }

    // ------------------------------------------------------------------
    // Fichiers
    // ------------------------------------------------------------------

    void EditorApplication::OpenFolder(StringView path) {
        if (!IsDirectory(path)) {
            Status("repertoire introuvable", true);
            return;
        }
        PathText root;
        root.Assign(path);
        while (root.Size() > 1 && root.View()[root.Size() - 1] == '/') root.Truncate(root.Size() - 1);
        m_tree.SetRoot(root.View());
        m_show_tree = true;
        BasicText<160> text;
        text.Append("Projet : ");
        text.Append(root.View());
        Status(text.View());
        RequestRebuild();
    }

    void EditorApplication::OpenPath(StringView path) {
        if (path.Empty()) return;
        const std::int32_t existing = FindTab(path);
        if (existing >= 0) {
            Activate(static_cast<std::size_t>(existing));
            return;
        }
        if (IsDirectory(path)) {
            OpenFolder(path);
            return;
        }
        if (path.Size() >= MAX_PATH - 8) {
            Status("chemin trop long", true);
            return;
        }
        // Un onglet vide et intact est remplace par le fichier ouvert.
        Tab* previous = Active();
        const bool replace = previous != nullptr && previous->path.Empty() && !previous->Modified() &&
                             (previous->kind == TabKind::Code ? previous->code->Text().Empty()
                                                              : previous->document->Document().TextSize() <= 1);
        const std::size_t previous_index = m_active;
        const bool document = EqualsNoCase(Extension(path), StringView{"docdb"});
        const bool exists = Stat(path) == EntryKind::File;
        String data;
        SmallText error;
        if (exists && !ReadFile(path, data, error)) {
            Status(error.View(), true);
            return;
        }
        if (!document && data.GetLength() > ui::CodeEdit::MAX_LENGTH) {
            Status("fichier trop grand pour l'editeur (256 Kio au plus)", true);
            return;
        }
        if (!document) {
            for (std::size_t index = 0; index < data.GetLength(); ++index) {
                if (data[index] == 0) {
                    Status("fichier binaire : ouverture refusee", true);
                    return;
                }
            }
        }
        Tab* tab = NewTab(document ? TabKind::Document : TabKind::Code);
        if (tab == nullptr) return;
        tab->path.Assign(path);
        if (document) {
            doc::Document& model = tab->document->Document();
            if (exists && !data.IsEmpty()) {
                aura::kernel::lib::Text load_error;
                if (!doc::LoadDocDb(reinterpret_cast<const std::uint8_t*>(data.ToCStr()), data.GetLength(), model,
                                    load_error)) {
                    model.Reset();
                    CloseTab(m_active, true);
                    BasicText<160> text;
                    text.Append("document illisible : ");
                    text.Append(load_error.View());
                    Status(text.View(), true);
                    return;
                }
            }
            tab->document->Loaded();
        } else {
            (void)tab->code->SetText(data.View());
            tab->code->SetLanguage(ui::LanguageFromPath(path));
            tab->code->ClearModified();
        }
        data.Wipe();
        if (replace && previous_index < m_tab_count && m_tabs[previous_index] == previous) {
            CloseTab(previous_index, true);
            const std::int32_t index = FindTab(path);
            if (index >= 0) Activate(static_cast<std::size_t>(index));
        }
        m_tree.Reveal(path);
        BasicText<160> text;
        text.Append(exists ? "Ouvert : " : "Nouveau fichier : ");
        text.Append(path);
        Status(text.View());
    }

    bool EditorApplication::SaveTab(Tab& tab, StringView path) {
        PathText target;
        if (tab.kind == TabKind::Document && !EqualsNoCase(Extension(path), StringView{"docdb"})) {
            WithExtension(path, StringView{"docdb"}, target);
        } else {
            target.Assign(path);
        }
        if (target.IsTruncated() || target.Empty()) {
            Status("chemin invalide", true);
            return false;
        }
        const std::int32_t other = FindTab(target.View());
        if (other >= 0 && m_tabs[other] != &tab) {
            Status("ce fichier est ouvert dans un autre onglet", true);
            return false;
        }
        SmallText error;
        bool saved = false;
        if (tab.kind == TabKind::Document) {
            DocumentView& view = *tab.document;
            if (view.Document().title.IsEmpty()) {
                view.Document().title = String{BaseName(target.View()).Sub(0, BaseName(target.View()).Size() - 6)};
            }
            String bytes;
            aura::kernel::lib::Text encode_error;
            if (!doc::SaveDocDb(view.Document(), bytes, encode_error)) {
                error.Assign(encode_error.View());
            } else {
                saved = WriteFile(target.View(), bytes.View(), error);
            }
            if (saved) view.ClearModified();
        } else {
            saved = WriteFile(target.View(), tab.code->Text(), error);
            if (saved) {
                tab.code->ClearModified();
                if (tab.code->Language() == ui::CodeLanguage::Text) {
                    tab.code->SetLanguage(ui::LanguageFromPath(target.View()));
                }
            }
        }
        if (!saved) {
            BasicText<160> text;
            text.Append("enregistrement impossible : ");
            text.Append(error.View());
            Status(text.View(), true);
            return false;
        }
        tab.path = target;
        m_tree.Refresh();
        m_tree.Reveal(target.View());
        BasicText<160> text;
        text.Append("Enregistre : ");
        text.Append(target.View());
        Status(text.View());
        return true;
    }

    void EditorApplication::SaveActive(bool ask_path) {
        Tab* tab = Active();
        if (tab == nullptr) return;
        if (ask_path || tab->path.Empty()) {
            PathText proposal;
            if (!tab->path.Empty()) {
                proposal = tab->path;
            } else {
                JoinPath(m_tree.SelectedDirectory(), tab->kind == TabKind::Document ? StringView{"document.docdb"}
                                                                                       : StringView{"nouveau.aura"},
                         proposal);
            }
            Prompt(PromptAction::SaveAs, StringView{"Enregistrer sous"}, proposal.View());
            return;
        }
        (void)SaveTab(*tab, tab->path.View());
    }

    void EditorApplication::ExportPdf(StringView path) {
        DocumentView* view = ActiveDocument();
        if (view == nullptr) return;
        PathText target;
        if (EqualsNoCase(Extension(path), StringView{"pdf"})) target.Assign(path);
        else WithExtension(path, StringView{"pdf"}, target);
        String bytes;
        aura::kernel::lib::Text error;
        if (!doc::ExportPdf(view->Document(), view->Layout(), bytes, error)) {
            BasicText<160> text;
            text.Append("export PDF impossible : ");
            text.Append(error.View());
            Status(text.View(), true);
            return;
        }
        SmallText write_error;
        if (!WriteFile(target.View(), bytes.View(), write_error)) {
            BasicText<160> text;
            text.Append("export PDF impossible : ");
            text.Append(write_error.View());
            Status(text.View(), true);
            return;
        }
        m_tree.Refresh();
        BasicText<160> text;
        text.Append("PDF exporte : ");
        text.Append(target.View());
        text.Append(" (");
        text.AppendUnsigned(view->Layout().PageCount());
        text.Append(view->Layout().PageCount() > 1 ? " pages)" : " page)");
        Status(text.View());
    }

    void EditorApplication::InsertImage(StringView path) {
        DocumentView* view = ActiveDocument();
        if (view == nullptr) return;
        String data;
        SmallText error;
        if (!ReadFile(path, data, error)) {
            Status(error.View(), true);
            return;
        }
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::uint8_t* rgba = nullptr;
        if (!doc::DecodeImage(reinterpret_cast<const std::uint8_t*>(data.ToCStr()), data.GetLength(), width, height, rgba,
                         error)) {
            Status(error.View(), true);
            return;
        }
        if (!view->InsertPicture(width, height, rgba)) {
            Status("image refusee (64 images, 2048 px de cote au plus)", true);
            return;
        }
        BasicText<96> text;
        text.Append("Image inseree : ");
        text.AppendUnsigned(width);
        text.Append(" x ");
        text.AppendUnsigned(height);
        text.Append(" px");
        Status(text.View());
    }

    void EditorApplication::OnTreeOpen(void* context, StringView path) {
        auto* self = static_cast<EditorApplication*>(context);
        self->OpenPath(path);
    }

    // ------------------------------------------------------------------
    // Terminal integre (meme cablage que l'application Terminal)
    // ------------------------------------------------------------------

    void EditorApplication::OnSubmit(void* context, StringView line) {
        static_cast<EditorApplication*>(context)->SubmitShell(line);
    }

    void EditorApplication::OnSecret(void* context, StringView secret, bool cancelled) {
        static_cast<EditorApplication*>(context)->SendSecret(secret, cancelled);
    }

    void EditorApplication::ListSymbols(void* context, void (*add)(void*, StringView, int), void* add_context) {
        (void)context;
        struct Forward {
            void (*add)(void*, StringView, int);
            void* context;
        } forward{add, add_context};
        aura::runtime::ShellSymbols::Shared().ForEach(
            [](void* target, StringView name, aura::runtime::SymbolKind kind) {
                auto* state = static_cast<Forward*>(target);
                state->add(state->context, name, static_cast<int>(kind));
            },
            &forward);
    }

    bool EditorApplication::ListDirectory(void* context, StringView directory, std::size_t index, String& name,
                                          bool& is_directory) {
        (void)context;
        PathText entry;
        if (!ListEntry(directory, index, entry, is_directory)) return false;
        name = String{entry.View()};
        return true;
    }

    void EditorApplication::SubmitShell(StringView line) {
        std::size_t offset = 0;
        bool sent = true;
        do {
            const std::size_t length = aura::service::NextCommandChunk(line, offset);
            const bool last = offset + length >= line.Size();
            sent = m_context.SendShell(aura::service::MakeCommandPart(line.Sub(offset, length), true, last));
            offset += length;
            if (last || length == 0) break;
        } while (sent);
        if (!sent) {
            m_terminal.WriteLine("editeur : shell indisponible", ui::TextStyle::Error);
            return;
        }
        m_terminal.SetBusy(true);
        m_shell_busy = true;
        Damage();
    }

    void EditorApplication::EndOutputLine() {
        const std::size_t lines = m_terminal.LineCount();
        if (lines != 0 && !m_terminal.Line(lines - 1).Empty()) m_terminal.Write("\n");
    }

    void EditorApplication::SendSecret(StringView secret, bool cancelled) {
        aura::kernel::proc::Message message = aura::service::MakeSecretMessage(secret, cancelled);
        const bool sent = m_context.SendShell(message);
        volatile char* text = message.text;
        for (std::size_t index = 0; index < aura::kernel::proc::MESSAGE_TEXT; ++index) text[index] = 0;
        if (!sent) m_terminal.WriteLine("editeur : shell indisponible");
        m_terminal.SetBusy(sent);
        Damage();
    }

    void EditorApplication::OnMessage(const aura::kernel::proc::Message& message) {
        if (message.kind != aura::kernel::proc::MessageKind::Response) return;
        if ((message.b & aura::service::SHELL_SECRET) != 0) {
            m_terminal.Write(StringView{message.text});
            m_terminal.SetBusy(false);
            m_terminal.BeginSecret("mot de passe> ");
            if (!m_show_terminal) {
                m_show_terminal = true;
                RequestRebuild();
            }
            FocusOnly(&m_terminal);
            Damage();
            return;
        }
        if ((message.b & aura::service::SHELL_HELP) != 0) {
            m_terminal.OpenHelp(StringView{message.text});
            Damage();
            return;
        }
        if (m_terminal.SecretMode()) m_terminal.AbortSecret();
        if ((message.b & aura::service::SHELL_CLEAR) != 0) m_terminal.Clear();
        const bool error = (message.b & aura::service::SHELL_ERROR) != 0;
        m_terminal.Write(StringView{message.text}, error ? ui::TextStyle::Error : ui::TextStyle::Normal);
        if ((message.b & aura::service::SHELL_FINAL) != 0) {
            m_terminal.SetBusy(false);
            m_shell_busy = false;
            EndOutputLine();
            // Un script peut avoir cree ou modifie des fichiers.
            m_tree.Refresh();
        }
        Damage();
    }

    void EditorApplication::RunActive(bool selection) {
        ui::CodeEdit* code = ActiveCode();
        if (code == nullptr) {
            Status("rien a executer : ouvrez un script Aura (.aura)", true);
            return;
        }
        const ui::CodeLanguage language = code->Language();
        if (language == ui::CodeLanguage::C || language == ui::CodeLanguage::Cpp) {
            Status("pas de compilateur C ou C++ dans AuraOS : seul le shell Aura s'execute", true);
            return;
        }
        if (m_shell_busy) {
            Status("le shell execute deja une commande", true);
            return;
        }
        if (!m_show_terminal) {
            m_show_terminal = true;
            RequestRebuild();
        }
        String command;
        const ui::EditBuffer& buffer = code->Buffer();
        if (selection) {
            if (buffer.HasSelection()) {
                command = String{buffer.Selection()};
            } else {
                const std::size_t start = buffer.LineStart(buffer.Cursor());
                const std::size_t end = buffer.LineEnd(buffer.Cursor());
                command = String{buffer.Text().Sub(start, end - start)};
            }
        } else {
            Tab* tab = Active();
            if (tab->path.Empty()) {
                // Script jamais enregistre : son texte part tel quel.
                command = String{buffer.Text()};
            } else {
                if (code->IsModified() && !SaveTab(*tab, tab->path.View())) return;
                command = String{"run(\""};
                command.Append(tab->path.View());
                command.Append("\")");
            }
        }
        // Fin de lignes superflues : le shell n'attend pas de ligne vide.
        while (!command.IsEmpty() && (command[command.GetLength() - 1] == '\n' || command[command.GetLength() - 1] == ' ')) {
            command.Truncate(command.GetLength() - 1);
        }
        if (command.IsEmpty()) {
            Status("selection vide", true);
            return;
        }
        m_terminal.Write(m_terminal.Prompt(), ui::TextStyle::Prompt);
        m_terminal.WriteCode(command.View());
        m_terminal.Write("\n");
        SubmitShell(command.View());
    }

    void EditorApplication::CompileActive(bool write) {
        ui::CodeEdit* code = ActiveCode();
        Tab* tab = Active();
        if (code == nullptr || tab == nullptr || code->Language() != ui::CodeLanguage::AuraShell) {
            Status("rien a compiler : ouvrez un script Aura (.aura)", true);
            return;
        }
        if (tab->path.Empty()) {
            Status("enregistrez d'abord le script : compile() lit un fichier", true);
            return;
        }
        if (m_shell_busy) {
            Status("le shell execute deja une commande", true);
            return;
        }
        if (code->IsModified() && !SaveTab(*tab, tab->path.View())) return;
        if (!m_show_terminal) {
            m_show_terminal = true;
            RequestRebuild();
        }
        // compile("s.aura") : rapport seul ; compile("s.aura", "s.auc") : fichier.
        const StringView path = tab->path.View();
        String command{StringView{"compile(\""}};
        command.Append(path);
        command.Append("\"");
        if (write) {
            std::size_t stem = path.Size();
            std::size_t dot = path.Size();
            while (stem > 0 && path[stem - 1] != '/') {
                if (path[stem - 1] == '.' && dot == path.Size()) dot = stem - 1;
                --stem;
            }
            if (dot == stem) dot = path.Size();  // `.profil` : pas d'extension
            command.Append(", \"");
            command.Append(path.Sub(0, dot));
            command.Append(".auc\"");
        }
        command.Append(")");
        m_terminal.Write(m_terminal.Prompt(), ui::TextStyle::Prompt);
        m_terminal.WriteCode(command.View());
        m_terminal.Write("\n");
        SubmitShell(command.View());
    }

    void EditorApplication::ListFileSymbols(void* context, void (*add)(void*, StringView, int),
                                            void* add_context) {
        auto* self = static_cast<EditorApplication*>(context);
        const ui::CodeEdit* code = self->ActiveCode();
        if (code != nullptr) {
            // Le nom qui suit fn, class, let... ; chaines et commentaires sautes.
            const StringView text = code->Text();
            const auto letter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; };
            const auto word_char = [&](char c) { return letter(c) || (c >= '0' && c <= '9') || c == '-'; };
            int pending = -1;  // genre du prochain nom : 0 variable, 1 fonction, 2 classe
            std::size_t index = 0;
            while (index < text.Size()) {
                const char c = text[index];
                if (c == '#' || (c == '/' && index + 1 < text.Size() && text[index + 1] == '/')) {
                    while (index < text.Size() && text[index] != '\n') ++index;
                    continue;
                }
                if (c == '"' || c == '\'') {
                    ++index;
                    while (index < text.Size() && text[index] != c && text[index] != '\n') {
                        index += text[index] == '\\' ? 2u : 1u;
                    }
                    ++index;
                    pending = -1;
                    continue;
                }
                if (!letter(c)) {
                    if (c != ' ' && c != '\t') pending = -1;
                    ++index;
                    continue;
                }
                const std::size_t start = index;
                while (index < text.Size() && word_char(text[index])) ++index;
                const StringView word = text.Sub(start, index - start);
                if (pending >= 0) {
                    add(add_context, word, pending);
                    pending = -1;
                } else if (word == StringView{"fn"} || word == StringView{"func"}) {
                    pending = 1;
                } else if (word == StringView{"class"} || word == StringView{"enum"} ||
                           word == StringView{"namespace"}) {
                    pending = 2;
                } else if (word == StringView{"let"} || word == StringView{"var"} || word == StringView{"const"} ||
                           word == StringView{"for"}) {
                    pending = 0;
                }
            }
        }
        ListSymbols(context, add, add_context);
    }

    void EditorApplication::CompleteCode() {
        ui::CodeEdit* code = ActiveCode();
        if (code == nullptr) return;
        ui::EditBuffer& buffer = code->Buffer();
        shell::CompletionSources sources;
        sources.symbols = &EditorApplication::ListFileSymbols;
        sources.list_directory = &EditorApplication::ListDirectory;
        sources.context = this;
        const Tab* tab = Active();
        PathText directory;
        if (tab != nullptr && !tab->path.Empty()) {
            directory.Assign(DirName(tab->path.View()));
            sources.working_directory = directory.View();
        }
        shell::Completion result;
        shell::Complete(buffer.Text(), buffer.Cursor(), sources, result);
        const std::size_t count = result.candidates.GetSize();
        if (count == 0) {
            Status(result.indent ? StringView{"rien a completer sous le curseur"} : StringView{"aucune completion"});
            return;
        }
        const StringView replacement = count == 1 ? result.candidates[0].replacement.View() : result.common.View();
        const StringView typed = buffer.Text().Sub(result.start, result.end - result.start);
        if (replacement.Size() > typed.Size() || (count == 1 && !(replacement == typed))) {
            buffer.Select(result.start, result.end);
            (void)code->InsertText(replacement);
        }
        if (count > 1) {
            // Les candidats dans la barre d'etat : la ligne reste lisible.
            BasicText<160> list;
            list.AppendUnsigned(count);
            list.Append(" choix : ");
            for (std::size_t index = 0; index < count && list.Size() < 140; ++index) {
                if (index != 0) list.Append("  ");
                list.Append(result.candidates[index].label.View());
            }
            if (list.Size() >= 140) list.Append(" ...");
            Status(list.View());
        }
    }

    void EditorApplication::InsertSnippet(std::size_t index) {
        ui::CodeEdit* code = ActiveCode();
        if (code == nullptr || index >= SNIPPET_COUNT) return;
        // Indentation de la ligne du curseur, reportee sur les lignes suivantes.
        const ui::EditBuffer& buffer = code->Buffer();
        const StringView text = buffer.Text();
        const std::size_t line = buffer.LineStart(buffer.Cursor());
        std::size_t indent = line;
        while (indent < buffer.Cursor() && (text[indent] == ' ' || text[indent] == '\t')) ++indent;
        const StringView margin = text.Sub(line, indent - line);
        String snippet;
        const StringView source{AURA_SNIPPETS[index].text};
        for (std::size_t at = 0; at < source.Size(); ++at) {
            snippet.PushBack(source[at]);
            if (source[at] == '\n' && at + 1 < source.Size()) snippet.Append(margin);
        }
        if (code->InsertText(snippet.View())) {
            FocusEditor();
            Status(StringView{"modele insere : F5 pour l'executer, F1 sur un mot pour son aide"});
        }
    }

    // ------------------------------------------------------------------
    // Interface
    // ------------------------------------------------------------------

    void EditorApplication::Build(ui::NodeBuilder& root) {
        // Onglets fermes : leurs widgets ne sont plus dans l'arbre.
        for (std::size_t index = 0; index < m_closing_count; ++index) {
            delete m_closing[index];
            m_closing[index] = nullptr;
        }
        m_closing_count = 0;

        root.Add(ui::factory::Canvas(&EditorApplication::DrawMenuBar, &EditorApplication::MenuBarEvent, this).Height(26).MinHeight(26));
        root.Add(ui::factory::Canvas(&EditorApplication::DrawTabs, &EditorApplication::TabsEvent, this).Height(30).MinHeight(30));
        Tab* tab = Active();
        if (tab != nullptr) {
            root.Add(ui::factory::Canvas(&EditorApplication::DrawTools, &EditorApplication::ToolsEvent, this).Height(34).MinHeight(34));
        }
        // Base nulle : la zone centrale prend tout l'espace laisse par les barres.
        ui::NodeBuilder body = ui::Row().Height(0).Grow(1).MinHeight(120);
        if (tab != nullptr) {
            tab->View().SetVisible(true);
            body.Add(ui::NodeBuilder(tab->View(), m_ui).Grow(1));
        } else {
            body.Add(ui::factory::Canvas(&EditorApplication::DrawWelcome, &EditorApplication::WelcomeEvent, this).Grow(1));
        }
        m_tree.SetVisible(m_show_tree);
        if (m_show_tree) body.Add(ui::NodeBuilder(m_tree, m_ui).Width(Compact() ? 170 : 240));
        root.Add(body);
        m_terminal.SetVisible(m_show_terminal);
        if (m_show_terminal) root.Add(ui::NodeBuilder(m_terminal, m_ui).Height(Compact() ? 150 : 210).MinHeight(90));
        root.Add(ui::factory::Canvas(&EditorApplication::DrawStatus, nullptr, this).Height(22).MinHeight(22));
    }

    bool EditorApplication::OnEvent(const ui::Event& event) {
        // Focus exclusif : le widget clique le prend, les autres le perdent.
        if (event.type == ui::EventType::MouseDown && m_dialog == DialogKind::None && m_menu_open == -1) {
            ui::Widget* target = nullptr;
            Tab* tab = Active();
            if (tab != nullptr && tab->View().Bounds().Contains(event.position)) target = &tab->View();
            if (m_show_tree && m_tree.Bounds().Contains(event.position)) target = &m_tree;
            if (m_show_terminal && m_terminal.Bounds().Contains(event.position)) target = &m_terminal;
            if (target != nullptr) FocusOnly(target);
        }
        const bool handled = WidgetApplication::OnEvent(event);
        if (handled || event.type == ui::EventType::MouseMove) Damage();
        return handled;
    }

    void EditorApplication::OnTick(std::uint64_t uptime_ms) {
        m_now = uptime_ms;
        // Les messages d'etat s'effacent apres 8 secondes.
        if (!m_status.Empty() && m_status_time != 0 && uptime_ms > m_status_time + 8000) {
            m_status.Clear();
            m_status_time = 0;
            Damage();
        }
        if (m_status_time == 0 && !m_status.Empty()) m_status_time = uptime_ms;
    }

    bool EditorApplication::OnShortcut(const ui::Event& event) {
        const std::uint32_t key = event.key;
        const auto named = static_cast<ui::Key>(key);
        if (event.altgr && !event.control) {
            const char* const keys = "fevrh";
            for (std::size_t menu = 0; menu < 5; ++menu) {
                if (key == static_cast<std::uint32_t>(keys[menu])) {
                    OpenMenu(menu);
                    return true;
                }
            }
        }
        if (named == ui::Key::F1) {
            Execute(Command::ShellHelp);
            return true;
        }
        if (named == ui::Key::F5) {
            Execute(event.shift ? Command::RunSelection : Command::RunFile);
            return true;
        }
        if (named == ui::Key::F6) {
            Execute(event.shift ? Command::CompileScript : Command::CheckScript);
            return true;
        }
        if (!event.control) return false;
        const bool shift = event.shift;
        if (key == ' ' && !shift) {
            const ui::CodeEdit* code = ActiveCode();
            if (code != nullptr && code->Language() == ui::CodeLanguage::AuraShell) {
                CompleteCode();
                return true;
            }
        }
        switch (key) {
        case 'n': Execute(shift ? Command::NewDocument : Command::NewText); return true;
        case 'o': Execute(shift ? Command::OpenFolder : Command::Open); return true;
        case 's': Execute(shift ? Command::SaveAs : Command::Save); return true;
        case 'w': Execute(Command::CloseTab); return true;
        case 'p': Execute(Command::ExportPdf); return true;
        case '`': Execute(Command::ToggleTerminal); return true;
        case '=':
        case '+': Execute(Command::ZoomIn); return true;
        case '-': Execute(Command::ZoomOut); return true;
        case '0': Execute(Command::ZoomReset); return true;
        default: break;
        }
        if (shift && key == 'e') {
            Execute(Command::ToggleTree);
            return true;
        }
        if (named == ui::Key::Tab && m_tab_count > 1) {
            Activate(shift ? (m_active + m_tab_count - 1) % m_tab_count : (m_active + 1) % m_tab_count);
            return true;
        }
        if (named == ui::Key::PageDown && m_tab_count > 1) {
            Activate((m_active + 1) % m_tab_count);
            return true;
        }
        if (named == ui::Key::PageUp && m_tab_count > 1) {
            Activate((m_active + m_tab_count - 1) % m_tab_count);
            return true;
        }
        return false;
    }

    // ------------------------------------------------------------------
    // Commandes
    // ------------------------------------------------------------------

    bool EditorApplication::Enabled(Command command, std::int32_t argument) const {
        (void)argument;
        const ui::CodeEdit* code = ActiveCode();
        const DocumentView* document = ActiveDocument();
        const bool any = Active() != nullptr;
        switch (command) {
        case Command::Save:
        case Command::SaveAs:
        case Command::CloseTab:
        case Command::Cut:
        case Command::Copy:
        case Command::Paste:
        case Command::SelectAll:
        case Command::ZoomIn:
        case Command::ZoomOut:
        case Command::ZoomReset: return any;
        case Command::Undo: return code != nullptr ? code->Buffer().CanUndo() : (document != nullptr && document->CanUndo());
        case Command::Redo: return code != nullptr ? code->Buffer().CanRedo() : (document != nullptr && document->CanRedo());
        case Command::Indent:
        case Command::Dedent:
        case Command::Comment:
        case Command::Uncomment:
        case Command::ToggleComment:
        case Command::Language:
        case Command::ToggleLineNumbers: return code != nullptr;
        case Command::RunFile:
        case Command::RunSelection:
            return code != nullptr && code->Language() != ui::CodeLanguage::C && code->Language() != ui::CodeLanguage::Cpp;
        case Command::CheckScript:
        case Command::CompileScript:
        case Command::InsertSnippet: return code != nullptr && code->Language() == ui::CodeLanguage::AuraShell;
        case Command::ExportPdf:
        case Command::PageSetup:
        case Command::DocumentTitle:
        case Command::InsertTable:
        case Command::InsertImage:
        case Command::InsertContents:
        case Command::InsertPageBreak:
        case Command::ZoomFit: return document != nullptr;
        case Command::RowAbove:
        case Command::RowBelow:
        case Command::ColumnLeft:
        case Command::ColumnRight:
        case Command::DeleteRow:
        case Command::DeleteColumn: return document != nullptr && document->InTable();
        default: return true;
        }
    }

    bool EditorApplication::Checked(Command command, std::int32_t argument) const {
        const ui::CodeEdit* code = ActiveCode();
        const DocumentView* document = ActiveDocument();
        switch (command) {
        case Command::Language: return code != nullptr && static_cast<std::int32_t>(code->Language()) == argument;
        case Command::ToggleTree: return m_show_tree;
        case Command::ToggleTerminal: return m_show_terminal;
        case Command::ToggleLineNumbers: return m_line_numbers;
        case Command::ZoomFit: return document != nullptr && document->Zoom() == 0;
        default: return false;
        }
    }

    void EditorApplication::Execute(Command command, std::int32_t argument) {
        ui::CodeEdit* code = ActiveCode();
        DocumentView* document = ActiveDocument();
        Tab* tab = Active();
        switch (command) {
        // --- File ---
        case Command::NewText: {
            Tab* created = NewTab(TabKind::Code);
            if (created != nullptr) {
                created->number = ++m_untitled;
                created->code->SetLanguage(ui::CodeLanguage::Text);
            }
            break;
        }
        case Command::NewCode: {
            Tab* created = NewTab(TabKind::Code);
            if (created != nullptr) {
                created->number = ++m_untitled;
                created->code->SetLanguage(ui::CodeLanguage::AuraShell);
            }
            break;
        }
        case Command::NewDocument: {
            Tab* created = NewTab(TabKind::Document);
            if (created != nullptr) {
                created->number = ++m_untitled;
                created->document->Loaded();
            }
            break;
        }
        case Command::Open: {
            PathText proposal;
            proposal.Assign(m_tree.SelectedDirectory());
            if (proposal.Empty() || proposal.View()[proposal.Size() - 1] != '/') proposal.Append('/');
            Prompt(PromptAction::Open, StringView{"Ouvrir un fichier"}, proposal.View());
            break;
        }
        case Command::OpenFolder:
            Prompt(PromptAction::OpenFolder, StringView{"Ouvrir un dossier (projet)"}, m_tree.Root());
            break;
        case Command::Save: SaveActive(false); break;
        case Command::SaveAs: SaveActive(true); break;
        case Command::SaveAll: {
            std::size_t saved = 0;
            for (std::size_t index = 0; index < m_tab_count; ++index) {
                Tab& each = *m_tabs[index];
                if (each.Modified() && !each.path.Empty() && SaveTab(each, each.path.View())) ++saved;
            }
            BasicText<64> text;
            text.AppendUnsigned(saved);
            text.Append(saved > 1 ? " fichiers enregistres" : " fichier enregistre");
            Status(text.View());
            break;
        }
        case Command::ExportPdf: {
            if (document == nullptr) {
                Status("l'export PDF concerne les documents (.docdb)", true);
                break;
            }
            PathText proposal;
            if (!tab->path.Empty()) WithExtension(tab->path.View(), StringView{"pdf"}, proposal);
            else JoinPath(m_tree.SelectedDirectory(), StringView{"document.pdf"}, proposal);
            Prompt(PromptAction::ExportPdf, StringView{"Exporter en PDF"}, proposal.View());
            break;
        }
        case Command::PageSetup:
            if (document != nullptr) ShowPageSetup();
            break;
        case Command::DocumentTitle:
            if (document != nullptr) {
                Prompt(PromptAction::DocumentTitle, StringView{"Titre du document (proprietes, PDF)"},
                       document->Document().title.View());
            }
            break;
        case Command::CloseTab:
            if (tab != nullptr) CloseTab(m_active, false);
            break;
        case Command::RefreshTree:
            m_tree.Refresh();
            Status("Arborescence relue");
            break;

        // --- Edit ---
        case Command::Undo:
            if (code != nullptr) (void)code->Undo();
            if (document != nullptr) (void)document->Undo();
            break;
        case Command::Redo:
            if (code != nullptr) (void)code->Redo();
            if (document != nullptr) (void)document->Redo();
            break;
        case Command::Cut:
            if (m_terminal.HasFocus()) break;
            if (code != nullptr) (void)code->Cut();
            if (document != nullptr) (void)document->Cut();
            break;
        case Command::Copy:
            if (code != nullptr) code->Copy();
            if (document != nullptr) document->Copy();
            break;
        case Command::Paste:
            if (code != nullptr) (void)code->Paste();
            if (document != nullptr) (void)document->Paste();
            break;
        case Command::SelectAll:
            if (code != nullptr) code->SelectAll();
            if (document != nullptr) document->SelectAll();
            break;
        case Command::Indent:
            if (code != nullptr) (void)code->Indent();
            break;
        case Command::Dedent:
            if (code != nullptr) (void)code->Dedent();
            break;
        case Command::Comment:
            if (code != nullptr && !code->Comment()) Status("pas de commentaire de ligne pour le texte brut", true);
            break;
        case Command::Uncomment:
            if (code != nullptr) (void)code->Uncomment();
            break;
        case Command::ToggleComment:
            if (code != nullptr) (void)code->ToggleComment();
            break;
        case Command::InsertTable:
            if (document != nullptr) ShowTableDialog();
            break;
        case Command::InsertImage:
            if (document != nullptr) {
                PathText proposal;
                proposal.Assign(m_tree.SelectedDirectory());
                if (proposal.Empty() || proposal.View()[proposal.Size() - 1] != '/') proposal.Append('/');
                Prompt(PromptAction::InsertImage, StringView{"Inserer une image (BMP, PNG, PPM)"}, proposal.View());
            }
            break;
        case Command::InsertContents:
            if (document != nullptr) (void)document->InsertContents();
            break;
        case Command::InsertPageBreak:
            if (document != nullptr) (void)document->InsertPageBreak();
            break;
        case Command::RowAbove:
            if (document != nullptr) (void)document->AddRow(false);
            break;
        case Command::RowBelow:
            if (document != nullptr) (void)document->AddRow(true);
            break;
        case Command::ColumnLeft:
            if (document != nullptr) (void)document->AddColumn(false);
            break;
        case Command::ColumnRight:
            if (document != nullptr) (void)document->AddColumn(true);
            break;
        case Command::DeleteRow:
            if (document != nullptr) (void)document->RemoveRow();
            break;
        case Command::DeleteColumn:
            if (document != nullptr) (void)document->RemoveColumn();
            break;

        // --- View ---
        case Command::Language:
            if (code != nullptr) code->SetLanguage(static_cast<ui::CodeLanguage>(argument));
            break;
        case Command::ToggleTree:
            m_show_tree = !m_show_tree;
            if (!m_show_tree) FocusEditor();
            RequestRebuild();
            break;
        case Command::ToggleTerminal:
            m_show_terminal = !m_show_terminal;
            if (m_show_terminal) FocusOnly(&m_terminal);
            else FocusEditor();
            RequestRebuild();
            break;
        case Command::ToggleLineNumbers:
            m_line_numbers = !m_line_numbers;
            for (std::size_t index = 0; index < m_tab_count; ++index) {
                if (m_tabs[index]->code != nullptr) m_tabs[index]->code->SetLineNumbers(m_line_numbers);
            }
            break;
        case Command::ZoomIn:
        case Command::ZoomOut:
        case Command::ZoomReset:
            if (document != nullptr) {
                const std::int32_t zoom = document->EffectiveZoom();
                document->SetZoom(command == Command::ZoomReset ? 100 : zoom + (command == Command::ZoomIn ? 10 : -10));
            } else if (code != nullptr) {
                m_code_scale = command == Command::ZoomReset ? 1
                               : command == Command::ZoomIn  ? (m_code_scale < 3 ? m_code_scale + 1 : 3)
                                                             : (m_code_scale > 1 ? m_code_scale - 1 : 1);
                for (std::size_t index = 0; index < m_tab_count; ++index) {
                    if (m_tabs[index]->code != nullptr) m_tabs[index]->code->SetScale(m_code_scale);
                }
            }
            break;
        case Command::ZoomFit:
            if (document != nullptr) document->SetZoom(0);
            break;

        // --- Run ---
        case Command::RunFile: RunActive(false); break;
        case Command::RunSelection: RunActive(true); break;
        case Command::CheckScript: CompileActive(false); break;
        case Command::CompileScript: CompileActive(true); break;
        case Command::InsertSnippet: InsertSnippet(static_cast<std::size_t>(argument)); break;
        case Command::ClearTerminal: m_terminal.Clear(); break;
        case Command::FocusTerminal:
            if (!m_show_terminal) {
                m_show_terminal = true;
                RequestRebuild();
            }
            FocusOnly(&m_terminal);
            break;
        case Command::FocusEditor: FocusEditor(); break;

        // --- Help ---
        case Command::Shortcuts:
            ShowInfo(StringView{"Raccourcis clavier"},
                     StringView{"Ctrl+N / Ctrl+Maj+N   nouveau fichier / nouveau document\n"
                                "Ctrl+O / Ctrl+Maj+O   ouvrir un fichier / un dossier\n"
                                "Ctrl+S / Ctrl+Maj+S   enregistrer / enregistrer sous\n"
                                "Ctrl+W                fermer l'onglet   Ctrl+Tab : onglet suivant\n"
                                "Ctrl+Z / Ctrl+Y       annuler / retablir\n"
                                "Ctrl+X / C / V / A    couper, copier, coller, tout selectionner\n"
                                "Tab / Maj+Tab         indenter / desindenter la selection\n"
                                "Ctrl+/                commenter ou decommenter les lignes\n"
                                "F5 / Maj+F5           executer le script / la selection\n"
                                "F6 / Maj+F6           verifier le script / le compiler en .auc\n"
                                "Ctrl+Espace           completer (noms, types apres ':', @text)\n"
                                "F1                    aide Aura Shell (mot sous le curseur)\n"
                                "Ctrl+`  Ctrl+Maj+E    terminal / arborescence\n"
                                "Ctrl+B / I / U        gras, italique, souligne (document)\n"
                                "Ctrl+L / E / R / J    aligner a gauche, centrer, a droite, justifier\n"
                                "Ctrl+P                exporter le document en PDF\n"
                                "AltGr+F/E/V/R/H       ouvrir un menu"});
            break;
        case Command::ShellHelp: {
            String topic;
            if (code != nullptr && code->Language() == ui::CodeLanguage::AuraShell) {
                const ui::EditBuffer& buffer = code->Buffer();
                const StringView text = buffer.Text();
                std::size_t start = buffer.Cursor();
                std::size_t end = start;
                const auto word = [](char c) {
                    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
                           c == '.';
                };
                while (start > 0 && word(text[start - 1])) --start;
                while (end < text.Size() && word(text[end])) ++end;
                // Attribut : `@text` a sa propre fiche.
                if (start > 0 && text[start - 1] == '@') --start;
                topic = String{text.Sub(start, end - start)};
                // `p.x` : sans fiche pour le chemin entier, le membre seul
                // (`liste.push` garde sa fiche, `p.push` montre `push`).
                if (shell::FindCommand(topic.View()) == nullptr) {
                    const StringView whole = topic.View();
                    std::size_t dot = whole.Size();
                    while (dot > 0 && whole[dot - 1] != '.') --dot;
                    if (dot > 0) topic = String{whole.Sub(dot, whole.Size() - dot)};
                }
            }
            if (!m_show_terminal) {
                m_show_terminal = true;
                RequestRebuild();
            }
            m_terminal.OpenHelp(topic.View());
            FocusOnly(&m_terminal);
            break;
        }
        case Command::LanguageGuide:
            if (!m_show_terminal) {
                m_show_terminal = true;
                RequestRebuild();
            }
            m_terminal.OpenHelp(StringView{"syntaxe"});
            FocusOnly(&m_terminal);
            break;
        case Command::About:
            ShowInfo(StringView{"A propos de l'Editeur"},
                     StringView{"Editeur d'AuraOS\n\n"
                                "Text brut : fichier de texte brute .txt,\n"
                                "Code : Aura Shell, C, C++ et texte, avec coloration syntaxique,\n"
                                "annulation, indentation et commentaires de blocs.\n"
                                "Documents : texte stylise, tableaux, images, table des matieres,\n"
                                "formats de page ; enregistres en .docdb (base de donnees en un\n"
                                "fichier, compatible avec Scribe) et exportes en PDF.\n"
                                "Terminal Aura integre : F5 execute le script ouvert,\n"
                                "F6 le verifie (types, memoire, boucles), Maj+F6 le compile en .auc.\n"
                                "Menu Edition : modeles de la syntaxe Aura (templates, RAII...)."});
            break;

        // --- Mise en forme ---
        case Command::Bold:
            if (document != nullptr) document->ToggleFlag(doc::style::BOLD);
            break;
        case Command::Italic:
            if (document != nullptr) document->ToggleFlag(doc::style::ITALIC);
            break;
        case Command::Underline:
            if (document != nullptr) document->ToggleFlag(doc::style::UNDERLINE);
            break;
        case Command::Strike:
            if (document != nullptr) document->ToggleFlag(doc::style::STRIKE);
            break;
        case Command::ClearFormat:
            if (document != nullptr) document->ClearFormatting();
            break;
        case Command::ParagraphStyle:
            if (document != nullptr) document->SetKind(static_cast<doc::ParagraphKind>(argument));
            break;
        case Command::FontFamily:
            if (document != nullptr) document->SetFontFamily(static_cast<doc::FontFamily>(argument));
            break;
        case Command::FontSize:
            if (document != nullptr) document->SetPointSize(argument * doc::POINT);
            break;
        case Command::FontGrow:
            if (document != nullptr) document->SetPointSize(document->EffectiveSize() + doc::POINT);
            break;
        case Command::FontShrink:
            if (document != nullptr) document->SetPointSize(document->EffectiveSize() - doc::POINT);
            break;
        case Command::TextColor:
            if (document != nullptr) document->SetColor(static_cast<std::uint32_t>(argument));
            break;
        case Command::Highlight:
            if (document != nullptr) document->SetHighlight(static_cast<std::uint32_t>(argument));
            break;
        case Command::AlignLeft:
            if (document != nullptr) document->SetAlign(doc::Align::Left);
            break;
        case Command::AlignCenter:
            if (document != nullptr) document->SetAlign(doc::Align::Center);
            break;
        case Command::AlignRight:
            if (document != nullptr) document->SetAlign(doc::Align::Right);
            break;
        case Command::AlignJustify:
            if (document != nullptr) document->SetAlign(doc::Align::Justify);
            break;
        case Command::Bullets:
            if (document != nullptr) document->ToggleList(doc::ListKind::Bullet);
            break;
        case Command::Numbering:
            if (document != nullptr) document->ToggleList(doc::ListKind::Numbered);
            break;
        case Command::SelectTab:
            Activate(static_cast<std::size_t>(argument));
            break;
        case Command::OpenMenu:
            OpenMenu(static_cast<std::size_t>(argument));
            break;
        case Command::None: break;
        }
        Damage();
    }

} /* namespace aura::editor */
