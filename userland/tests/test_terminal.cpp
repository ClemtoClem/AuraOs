/**
 * @file test_terminal.cpp
 * @brief Terminal interactif : edition, coloration, completion, aide,
 *        historique, scripts `run()` et recuperation memoire de l'interpreteur.
 */

#include <new>

#include "lib/string.hpp"
#include "runtime/shell_state.hpp"
#include "shell/catalog.hpp"
#include "shell/completion.hpp"
#include "shell/highlight.hpp"
#include "shell/lang/interpreter.hpp"
#include "ui/edit_buffer.hpp"
#include "ui/help_browser.hpp"
#include "ui/terminal_view.hpp"
#include "ui/widgets.hpp"

#include "test/framework.hpp"

namespace {

    namespace ui = aura::ui;
    namespace shell = aura::shell;
    using aura::kernel::lib::String;
    using aura::kernel::lib::StringView;

    alignas(ui::TerminalView) std::uint8_t g_view_storage[sizeof(ui::TerminalView)]{};
    String* g_last_command = nullptr;
    /// Historique propre aux tests : ils tournent a chaque demarrage et ne
    /// doivent pas remplir celui de l'utilisateur.
    constinit aura::runtime::CommandHistory g_test_history{};
    std::size_t g_submit_count = 0;

    void RememberCommand(void*, StringView line) {
        if (g_last_command != nullptr) *g_last_command = String{line};
        ++g_submit_count;
    }

    ui::Event Key(ui::Key key, bool shift = false, bool control = false) {
        return ui::KeyEvent(key, true, 0, shift, control);
    }

    ui::Event Control(char letter, bool shift = false) {
        return ui::KeyEvent(static_cast<ui::Key>(letter), true, 0, shift, true);
    }

    void Type(ui::Widget& widget, const char* text) {
        for (const char* cursor = text; *cursor != '\0'; ++cursor) {
            (void)widget.OnEvent(ui::TextEvent(static_cast<std::uint8_t>(*cursor)));
        }
    }

    void Type(ui::EditBuffer& buffer, const char* text) {
        for (const char* cursor = text; *cursor != '\0'; ++cursor) {
            (void)buffer.HandleEvent(ui::TextEvent(static_cast<std::uint8_t>(*cursor)));
        }
    }

    /// Hote factice : deux scripts en memoire, `help()` non interactif.
    class ScriptHost final : public shell::lang::ShellHost {
    public:
        bool Call(shell::lang::NativeNamespace, StringView, const shell::lang::Value*, std::size_t,
                  shell::lang::ValueArena&, shell::lang::Value&, aura::kernel::lib::Text& error) override {
            error.Assign("methode factice inconnue");
            return false;
        }

        bool ReadScript(StringView path, String& source, aura::kernel::lib::Text& error) override {
            if (path == StringView{"outils.aura"}) {
                source = String{StringView{"fn double(x) {\n    return x * 2\n}\nlet charge = true\n"}};
                return true;
            }
            if (path == StringView{"boucle.aura"}) {
                source = String{StringView{"run(\"boucle.aura\")\n"}};
                return true;
            }
            if (path == StringView{"casse.aura"}) {
                source = String{StringView{"let x = \n"}};
                return true;
            }
            error.Assign("script introuvable");
            return false;
        }

        bool OpenHelp(StringView topic) override {
            last_topic = String{topic};
            return interactive;
        }

        bool interactive = false;
        String last_topic{};
    };

    [[nodiscard]] bool Contains(StringView text, StringView needle) {
        for (std::size_t index = 0; index + needle.Size() <= text.Size(); ++index) {
            if (text.Sub(index, needle.Size()) == needle) return true;
        }
        return false;
    }

    /// Applique une completion a `input` (curseur en fin).
    String ApplyCompletion(StringView input, const shell::CompletionSources& sources) {
        shell::Completion completion;
        shell::Complete(input, input.Size(), sources, completion);
        String result{input.Sub(0, completion.start)};
        if (completion.candidates.GetSize() == 1) {
            result.Append(completion.candidates[0].replacement.View());
        } else {
            result.Append(completion.common.View());
        }
        return result;
    }

} /* namespace */

// ============================================================================
// CHAINES DYNAMIQUES
// ============================================================================

REGISTER_TEST(terminal, chaine_insertion_suppression, aura::kernel::test::Phase::Userland, 600) {
    String text{StringView{"bonjour monde"}};
    text.Insert(7, StringView{" le"});
    KTEST_EXPECT(text.View() == StringView{"bonjour le monde"});
    text.Erase(0, 8);
    KTEST_EXPECT(text.View() == StringView{"le monde"});
    text.Truncate(2);
    KTEST_EXPECT(text.View() == StringView{"le"});
    text.Wipe();
    KTEST_EXPECT_EQ(text.GetLength(), 0u);
}

// ============================================================================
// EDITION
// ============================================================================

REGISTER_TEST(terminal, edition_curseur_et_selection, aura::kernel::test::Phase::Userland, 605) {
    ui::EditBuffer buffer;
    Type(buffer, "bonjour monde");
    KTEST_EXPECT_EQ(buffer.Cursor(), 13u);

    (void)buffer.HandleEvent(Key(ui::Key::Home));
    KTEST_EXPECT_EQ(buffer.Cursor(), 0u);
    (void)buffer.HandleEvent(Key(ui::Key::End));
    KTEST_EXPECT_EQ(buffer.Cursor(), 13u);

    // Ctrl+Gauche : debut du mot ; Maj+Ctrl+Gauche : selection du mot.
    (void)buffer.HandleEvent(Key(ui::Key::Left, true, true));
    KTEST_EXPECT(buffer.Selection() == StringView{"monde"});
    (void)buffer.HandleEvent(ui::TextEvent('X'));
    KTEST_EXPECT(buffer.Text() == StringView{"bonjour X"});

    // Fleche gauche, insertion au milieu, suppression avant.
    (void)buffer.HandleEvent(Key(ui::Key::Left));
    (void)buffer.HandleEvent(ui::TextEvent('-'));
    KTEST_EXPECT(buffer.Text() == StringView{"bonjour -X"});
    (void)buffer.HandleEvent(Key(ui::Key::Delete));
    KTEST_EXPECT(buffer.Text() == StringView{"bonjour -"});

    // UTF-8 : un retour arriere retire le caractere entier.
    (void)buffer.Insert(StringView{"\xC3\xA9"});
    (void)buffer.HandleEvent(Key(ui::Key::Backspace));
    KTEST_EXPECT(buffer.Text() == StringView{"bonjour -"});

    // Ctrl+A puis frappe : remplace tout.
    (void)buffer.HandleEvent(Control('a'));
    (void)buffer.HandleEvent(ui::TextEvent('z'));
    KTEST_EXPECT(buffer.Text() == StringView{"z"});
}

REGISTER_TEST(terminal, edition_plusieurs_lignes, aura::kernel::test::Phase::Userland, 610) {
    ui::EditBuffer buffer;
    buffer.SetMultiline(true);
    (void)buffer.Insert(StringView{"abc\nde\nfghij"});
    KTEST_EXPECT_EQ(buffer.LineCount(), 3u);
    // Haut conserve la colonne autant que possible.
    KTEST_EXPECT(buffer.MoveUp(false));
    KTEST_EXPECT_EQ(buffer.LineIndex(buffer.Cursor()), 1u);
    KTEST_EXPECT_EQ(buffer.Column(buffer.Cursor()), 2u);
    KTEST_EXPECT(buffer.MoveUp(false));
    KTEST_EXPECT_EQ(buffer.Column(buffer.Cursor()), 3u);
    KTEST_EXPECT_FALSE(buffer.MoveUp(false));

    ui::EditBuffer single;
    (void)single.Insert(StringView{"a\nb"});
    KTEST_EXPECT(single.Text() == StringView{"a b"});
    single.SetMaxLength(4);
    (void)single.Insert(StringView{"cdef"});
    KTEST_EXPECT_EQ(single.Size(), 4u);
}

REGISTER_TEST(terminal, champ_texte_edition, aura::kernel::test::Phase::Userland, 615) {
    auto& input = *new ui::TextInput();
    input.Arrange(aura::gfx::Rect<std::int32_t>{0, 0, 200, 32});
    input.SetFocus(true);
    Type(input, "abcd");
    KTEST_EXPECT(input.OnEvent(Key(ui::Key::Home)));
    KTEST_EXPECT(input.OnEvent(Key(ui::Key::Right, true)));
    KTEST_EXPECT(input.OnEvent(Key(ui::Key::Right, true)));
    KTEST_EXPECT(input.Buffer().Selection() == StringView{"ab"});
    Type(input, "X");
    KTEST_EXPECT(input.Text() == StringView{"Xcd"});
    KTEST_EXPECT(input.OnEvent(Key(ui::Key::End)));
    KTEST_EXPECT(input.OnEvent(Key(ui::Key::Backspace)));
    KTEST_EXPECT(input.Text() == StringView{"Xc"});

    // Mot de passe : pas de copie possible.
    input.SetPassword(true);
    KTEST_EXPECT(input.Text() == StringView{"Xc"});
    (void)input.OnEvent(Control('a'));
    KTEST_EXPECT_FALSE(input.OnEvent(Control('c')));
    input.Wipe();
    KTEST_EXPECT(input.Text().Empty());
    delete &input;
}

REGISTER_TEST(terminal, editeur_de_code, aura::kernel::test::Phase::Userland, 620) {
    auto& editor = *new ui::CodeEdit();
    editor.Arrange(aura::gfx::Rect<std::int32_t>{0, 0, 320, 160});
    editor.SetLanguage("aura");
    editor.SetFocus(true);
    Type(editor, "if x {");
    KTEST_EXPECT(editor.OnEvent(Key(ui::Key::Enter)));
    Type(editor, "y");
    KTEST_EXPECT(editor.Text() == StringView{"if x {\n    y"});
    KTEST_EXPECT(editor.IsModified());
    KTEST_EXPECT(editor.OnEvent(Key(ui::Key::Up)));
    KTEST_EXPECT(editor.OnEvent(Key(ui::Key::End, true)));
    KTEST_EXPECT(editor.Buffer().HasSelection());

    alignas(16) static std::uint32_t pixels[320 * 160]{};
    aura::gfx::Canvas canvas{pixels, 320, 160, 320};
    editor.Draw(canvas, ui::Theme::Dark());
    delete &editor;
}

// ============================================================================
// COLORATION, INDENTATION
// ============================================================================

REGISTER_TEST(terminal, coloration_syntaxique, aura::kernel::test::Phase::Userland, 625) {
    const StringView source{"let x = file.read(\"a\") # note"};
    shell::SyntaxStyle styles[64]{};
    shell::Highlight(source, styles);
    KTEST_EXPECT(styles[0] == shell::SyntaxStyle::Keyword);     // let
    KTEST_EXPECT(styles[8] == shell::SyntaxStyle::Namespace);   // file
    KTEST_EXPECT(styles[13] == shell::SyntaxStyle::Function);   // read
    KTEST_EXPECT(styles[18] == shell::SyntaxStyle::String);     // "a"
    KTEST_EXPECT(styles[23] == shell::SyntaxStyle::Comment);    // # note

    KTEST_EXPECT_FALSE(shell::IsComplete(StringView{"fn f() {"}));
    KTEST_EXPECT(shell::IsComplete(StringView{"fn f() { return 1 }"}));
    KTEST_EXPECT_FALSE(shell::IsComplete(StringView{"/* commentaire"}));
    // Une fermante en trop : l'interpreteur doit pouvoir le signaler.
    KTEST_EXPECT(shell::IsComplete(StringView{"}"}));
    KTEST_EXPECT_EQ(shell::IndentAfter(StringView{"if x {\n    for y in l {\n"}), 8u);
    // Les accolades d'une chaine ne comptent pas.
    KTEST_EXPECT(shell::IsComplete(StringView{"echo \"{\""}));
}

// ============================================================================
// CATALOGUE ET AIDE
// ============================================================================

REGISTER_TEST(terminal, catalogue_des_commandes, aura::kernel::test::Phase::Userland, 630) {
    KTEST_EXPECT_GT(shell::CommandCount(), 100u);
    const char* required[] = {"run",          "help",          "echo",           "file.read",
                              "history.list", "history.remove", "history.export", "history.clear",
                              "user.add",     "for",           "texte.upper"};
    for (const char* name : required) {
        KTEST_EXPECT(shell::FindCommand(StringView{name}) != nullptr);
    }
    // Chaque commande a un nom unique, une signature et un resume.
    for (std::size_t first = 0; first < shell::CommandCount(); ++first) {
        const shell::CommandInfo& info = shell::CommandAt(first);
        KTEST_EXPECT(info.signature != nullptr && info.signature[0] != '\0');
        KTEST_EXPECT(info.summary != nullptr && info.summary[0] != '\0');
        for (std::size_t second = first + 1; second < shell::CommandCount(); ++second) {
            KTEST_EXPECT_FALSE(StringView{info.name} == StringView{shell::CommandAt(second).name});
        }
    }
    const shell::CommandInfo* poweroff = shell::FindCommand(StringView{"system.poweroff"});
    KTEST_ASSERT(poweroff != nullptr);
    KTEST_EXPECT(poweroff->requires_auth);

    aura::kernel::lib::Text text;
    shell::DescribeCatalog(StringView{"history.export"}, text);
    KTEST_EXPECT(Contains(text.View(), StringView{"chemin"}));
}

REGISTER_TEST(terminal, navigateur_aide, aura::kernel::test::Phase::Userland, 635) {
    auto* browser = new ui::HelpBrowser();
    browser->Open(StringView{});
    KTEST_EXPECT_EQ(browser->MatchCount(), shell::CommandCount());

    browser->SetQuery(StringView{"history.exp"});
    KTEST_ASSERT(browser->Selected() != nullptr);
    KTEST_EXPECT(StringView{browser->Selected()->name} == StringView{"history.export"});

    // Recherche tapee au clavier, puis Entree : insertion dans la saisie.
    browser->Open(StringView{});
    for (const char* cursor = "echo"; *cursor != '\0'; ++cursor) {
        (void)browser->HandleEvent(ui::TextEvent(static_cast<std::uint8_t>(*cursor)));
    }
    KTEST_ASSERT(browser->Selected() != nullptr);
    KTEST_EXPECT(StringView{browser->Selected()->name} == StringView{"echo"});
    KTEST_EXPECT(browser->HandleEvent(Key(ui::Key::Enter)) == ui::HelpBrowser::Action::Insert);
    KTEST_EXPECT(browser->Insertion() == StringView{"echo("});

    // Echap : vide la recherche, puis ferme.
    KTEST_EXPECT(browser->HandleEvent(Key(ui::Key::Escape)) != ui::HelpBrowser::Action::Close);
    KTEST_EXPECT(browser->HandleEvent(Key(ui::Key::Escape)) == ui::HelpBrowser::Action::Close);

    alignas(16) static std::uint32_t pixels[480 * 300]{};
    aura::gfx::Canvas canvas{pixels, 480, 300, 480};
    browser->SetQuery(StringView{"file"});
    browser->Draw(canvas, ui::Theme::Dark(), aura::gfx::Rect<std::int32_t>{0, 0, 480, 300}, 8, 16);
    delete browser;
}

// ============================================================================
// COMPLETION
// ============================================================================

namespace {

    void FakeSymbols(void*, void (*add)(void*, StringView, int), void* context) {
        add(context, StringView{"compteur"}, 0);
        add(context, StringView{"calculer"}, 1);
    }

    bool FakeDirectory(void*, StringView directory, std::size_t index, String& name, bool& is_directory) {
        if (!(directory == StringView{"/home"})) return false;
        const char* names[] = {"script.aura", "scenes", "notes.txt"};
        if (index >= 3) return false;
        name = String{StringView{names[index]}};
        is_directory = index == 1;
        return true;
    }

} /* namespace */

REGISTER_TEST(terminal, completion_automatique, aura::kernel::test::Phase::Userland, 640) {
    shell::CompletionSources sources;
    sources.symbols = &FakeSymbols;
    sources.list_directory = &FakeDirectory;
    sources.working_directory = StringView{"/home"};

    KTEST_EXPECT(ApplyCompletion(StringView{"fil"}, sources).View() == StringView{"file."});
    KTEST_EXPECT(ApplyCompletion(StringView{"history.cl"}, sources).View() == StringView{"history.clear()"});
    KTEST_EXPECT(ApplyCompletion(StringView{"history.ex"}, sources).View() == StringView{"history.export("});
    KTEST_EXPECT(ApplyCompletion(StringView{"comp"}, sources).View() == StringView{"compteur"});
    KTEST_EXPECT(ApplyCompletion(StringView{"calc"}, sources).View() == StringView{"calculer("});
    // Chemins, dans une chaine : relatifs au repertoire courant.
    KTEST_EXPECT(ApplyCompletion(StringView{"run(\"scr"}, sources).View() == StringView{"run(\"script.aura"});
    KTEST_EXPECT(ApplyCompletion(StringView{"run(\"scen"}, sources).View() == StringView{"run(\"scenes/"});
    // Prefixe ambigu : le prefixe commun, et la liste des candidats.
    shell::Completion ambiguous;
    shell::Complete(StringView{"run(\"sc"}, 6, sources, ambiguous);
    KTEST_EXPECT_EQ(ambiguous.candidates.GetSize(), 2u);
    // Rien sous le curseur : Tab indente.
    shell::Completion empty;
    shell::Complete(StringView{"if x {\n"}, 7, sources, empty);
    KTEST_EXPECT(empty.indent);
}

// ============================================================================
// TERMINAL
// ============================================================================

REGISTER_TEST(terminal, terminal_saisie_multiligne, aura::kernel::test::Phase::Userland, 645) {
    auto& terminal = *new (static_cast<void*>(g_view_storage)) ui::TerminalView();
    terminal.Arrange(aura::gfx::Rect<std::int32_t>{0, 0, 480, 300});
    terminal.SetFocus(true);
    String submitted;
    g_last_command = &submitted;
    g_submit_count = 0;
    terminal.SetSubmitCallback(&RememberCommand, nullptr);
    terminal.SetHistory(&g_test_history);

    // Bloc ouvert : Entree ajoute une ligne indentee au lieu d'envoyer.
    Type(terminal, "fn f(x) {");
    KTEST_EXPECT(terminal.OnEvent(Key(ui::Key::Enter)));
    KTEST_EXPECT_EQ(g_submit_count, 0u);
    KTEST_EXPECT(terminal.Input() == StringView{"fn f(x) {\n    "});
    Type(terminal, "return x");
    KTEST_EXPECT(terminal.OnEvent(Key(ui::Key::Enter)));
    // La fermante tapee en debut de ligne revient au niveau du bloc.
    Type(terminal, "}");
    KTEST_EXPECT(terminal.Input() == StringView{"fn f(x) {\n    return x\n}"});
    KTEST_EXPECT(terminal.OnEvent(Key(ui::Key::Enter)));
    KTEST_EXPECT_EQ(g_submit_count, 1u);
    KTEST_EXPECT(submitted.View() == StringView{"fn f(x) {\n    return x\n}"});
    KTEST_EXPECT(terminal.Input().Empty());
    // L'echo garde la forme multiligne et la coloration.
    bool echoed = false;
    for (std::size_t line = 0; line < terminal.LineCount(); ++line) {
        if (Contains(terminal.Line(line), StringView{"return x"})) {
            echoed = true;
            KTEST_EXPECT(Contains(terminal.Line(line), StringView{"....>"}));
        }
    }
    KTEST_EXPECT(echoed);

    // Haut rappelle la commande, Bas restaure le brouillon.
    Type(terminal, "brouillon");
    KTEST_EXPECT(terminal.OnEvent(Key(ui::Key::Up)));
    KTEST_EXPECT(terminal.Input() == StringView{"fn f(x) {\n    return x\n}"});
    KTEST_EXPECT(terminal.OnEvent(Key(ui::Key::Down)));  // derniere ligne -> historique
    KTEST_EXPECT(terminal.Input() == StringView{"brouillon"});

    // Fleches, Debut, Fin dans la saisie.
    KTEST_EXPECT(terminal.OnEvent(Key(ui::Key::Home)));
    Type(terminal, ">");
    KTEST_EXPECT(terminal.OnEvent(Key(ui::Key::End)));
    Type(terminal, "<");
    KTEST_EXPECT(terminal.Input() == StringView{">brouillon<"});

    // Ctrl+C sans selection : abandonne la saisie, visible dans le journal.
    KTEST_EXPECT(terminal.OnEvent(Control('c')));
    KTEST_EXPECT(terminal.Input().Empty());
    KTEST_EXPECT(Contains(terminal.Line(terminal.LineCount() - 2), StringView{"^C"}));

    // Maj+Entree force une nouvelle ligne meme si la commande est complete.
    Type(terminal, "echo 1");
    KTEST_EXPECT(terminal.OnEvent(Key(ui::Key::Enter, true)));
    KTEST_EXPECT_EQ(g_submit_count, 1u);
    KTEST_EXPECT(terminal.Input() == StringView{"echo 1\n"});
    terminal.InputBuffer().Clear();
    g_last_command = nullptr;
    g_test_history.Clear();
}

REGISTER_TEST(terminal, terminal_selection_et_styles, aura::kernel::test::Phase::Userland, 650) {
    auto& terminal = *new (static_cast<void*>(g_view_storage)) ui::TerminalView();
    terminal.Arrange(aura::gfx::Rect<std::int32_t>{0, 0, 480, 300});
    terminal.SetFocus(true);
    terminal.Write("premiere ligne\n");
    terminal.Write("erreur: rouge\n", ui::TextStyle::Error);
    KTEST_EXPECT(terminal.StyleAt(1, 0) == ui::StyleByte(ui::TextStyle::Error));

    // Selection du journal sur deux lignes, copie avec le retour a la ligne.
    terminal.SelectRange(0, 9, 1, 6);
    String copied;
    KTEST_EXPECT(terminal.CopySelection(copied));
    KTEST_EXPECT(copied.View() == StringView{"ligne\nerreur"});
    KTEST_EXPECT(terminal.OnEvent(Key(ui::Key::Escape)));
    KTEST_EXPECT_FALSE(terminal.HasSelection());

    // Selection a la souris : glisser sur la premiere ligne.
    alignas(16) static std::uint32_t pixels[480 * 300]{};
    aura::gfx::Canvas canvas{pixels, 480, 300, 480};
    terminal.Draw(canvas, ui::Theme::Dark());
    const std::int32_t cell = aura::gfx::Canvas::CharWidth(1, aura::gfx::FontRole::Monospace);
    const std::int32_t row = aura::gfx::Canvas::LineHeight(1, aura::gfx::FontRole::Monospace);
    const aura::gfx::Point<std::int32_t> from{8, 8 + row / 2};
    const aura::gfx::Point<std::int32_t> to{8 + cell * 8, 8 + row / 2};
    KTEST_EXPECT(terminal.OnEvent(ui::MouseEvent(ui::EventType::MouseDown, from, ui::LEFT)));
    KTEST_EXPECT(terminal.OnEvent(ui::MouseEvent(ui::EventType::MouseMove, to, ui::LEFT)));
    KTEST_EXPECT(terminal.OnEvent(ui::MouseEvent(ui::EventType::MouseUp, to, 0)));
    KTEST_EXPECT(terminal.CopySelection(copied));
    KTEST_EXPECT(copied.View() == StringView{"premiere"});

    // Ligne tres longue : texte dynamique, decoupee au-dela de MAX_LINE_BYTES.
    String huge;
    for (std::size_t index = 0; index < ui::TerminalView::MAX_LINE_BYTES + 10; ++index) huge.PushBack('a');
    const std::size_t before = terminal.LineCount();
    terminal.WriteLine(huge.View());
    KTEST_EXPECT_EQ(terminal.LineCount(), before + 2);
    KTEST_EXPECT_EQ(terminal.Line(before - 1).Size(), ui::TerminalView::MAX_LINE_BYTES);

    // Le journal est borne : les plus anciennes lignes disparaissent.
    for (std::size_t index = 0; index < ui::TerminalView::MAX_LINES + 50; ++index) terminal.WriteLine("x");
    KTEST_EXPECT(terminal.LineCount() <= ui::TerminalView::MAX_LINES);
    terminal.Draw(canvas, ui::Theme::Dark());

    // Aide : F1 l'ouvre, Echap la ferme.
    KTEST_EXPECT(terminal.OnEvent(Key(ui::Key::F1)));
    KTEST_EXPECT(terminal.HelpOpen());
    terminal.Draw(canvas, ui::Theme::Dark());
    KTEST_EXPECT(terminal.OnEvent(Key(ui::Key::Escape)));
    KTEST_EXPECT_FALSE(terminal.HelpOpen());
}

REGISTER_TEST(terminal, terminal_mot_de_passe, aura::kernel::test::Phase::Userland, 655) {
    auto& terminal = *new (static_cast<void*>(g_view_storage)) ui::TerminalView();
    terminal.SetFocus(true);
    terminal.SetHistory(&g_test_history);
    const std::size_t history = g_test_history.Count();
    terminal.BeginSecret("mot de passe> ");
    Type(terminal, "secret");
    KTEST_EXPECT(terminal.Input().Empty());  // la saisie ordinaire n'a rien recu
    KTEST_EXPECT(terminal.OnEvent(Key(ui::Key::Enter)));
    KTEST_EXPECT_FALSE(terminal.SecretMode());
    KTEST_EXPECT_EQ(g_test_history.Count(), history);
    for (std::size_t line = 0; line < terminal.LineCount(); ++line) {
        KTEST_EXPECT_FALSE(Contains(terminal.Line(line), StringView{"secret"}));
    }
}

// ============================================================================
// HISTORIQUE
// ============================================================================

REGISTER_TEST(terminal, historique_partage, aura::kernel::test::Phase::Userland, 660) {
    auto* history = new aura::runtime::CommandHistory();
    history->Add(StringView{"echo 1"});
    history->Add(StringView{"echo 1"});   // doublon immediat ignore
    history->Add(StringView{"   "});      // vide ignore
    history->Add(StringView{"echo 2  "}); // blancs de fin retires
    KTEST_EXPECT_EQ(history->Count(), 2u);
    String entry;
    KTEST_EXPECT(history->At(1, entry));
    KTEST_EXPECT(entry.View() == StringView{"echo 2"});
    KTEST_EXPECT(history->Remove(0));
    KTEST_EXPECT(history->At(0, entry));
    KTEST_EXPECT(entry.View() == StringView{"echo 2"});
    KTEST_EXPECT_FALSE(history->Remove(5));

    // Anneau : au-dela de la capacite, les plus anciennes disparaissent.
    aura::kernel::lib::Text line;
    for (std::size_t index = 0; index < aura::runtime::CommandHistory::CAPACITY + 10; ++index) {
        line.Assign("cmd ");
        line.AppendUnsigned(index);
        history->Add(line.View());
    }
    KTEST_EXPECT_EQ(history->Count(), aura::runtime::CommandHistory::CAPACITY);
    KTEST_EXPECT(history->At(history->Count() - 1, entry));
    line.Assign("cmd ");
    line.AppendUnsigned(aura::runtime::CommandHistory::CAPACITY + 9);
    KTEST_EXPECT(entry.View() == line.View());
    history->Clear();
    KTEST_EXPECT_EQ(history->Count(), 0u);
    delete history;
}

// ============================================================================
// INTERPRETEUR : run(), help(), recuperation
// ============================================================================

REGISTER_TEST(terminal, scripts_run, aura::kernel::test::Phase::Userland, 665) {
    auto* vm = new shell::lang::Interpreter();
    ScriptHost host;
    vm->SetHost(&host);
    String output;
    aura::kernel::lib::Text error;

    KTEST_EXPECT(vm->Execute(StringView{"run(\"outils.aura\")"}, output, error));
    KTEST_EXPECT(vm->Execute(StringView{"double(21)"}, output, error));
    KTEST_EXPECT_EQ(vm->LastResult().number, 42);
    KTEST_EXPECT(vm->Execute(StringView{"charge"}, output, error));
    KTEST_EXPECT(vm->LastResult().kind == shell::lang::ValueKind::Bool);

    // Recursion bornee, script introuvable, erreur situee dans le script.
    KTEST_EXPECT_FALSE(vm->Execute(StringView{"run(\"boucle.aura\")"}, output, error));
    KTEST_EXPECT(Contains(error.View(), StringView{"imbriques"}));
    KTEST_EXPECT_FALSE(vm->Execute(StringView{"run(\"absent.aura\")"}, output, error));
    KTEST_EXPECT(Contains(error.View(), StringView{"introuvable"}));
    KTEST_EXPECT_FALSE(vm->Execute(StringView{"run(\"casse.aura\")"}, output, error));
    KTEST_EXPECT(Contains(error.View(), StringView{"casse.aura"}));
    // Un mot-cle apres un point est un nom de methode (`history.export`).
    KTEST_EXPECT_FALSE(vm->Execute(StringView{"history.export(\"h.aura\")"}, output, error));
    KTEST_EXPECT(Contains(error.View(), StringView{"factice"}));
    // La fonction du premier script est toujours la.
    KTEST_EXPECT(vm->Execute(StringView{"double(2)"}, output, error));
    KTEST_EXPECT_EQ(vm->LastResult().number, 4);
    delete vm;
}

REGISTER_TEST(terminal, aide_interactive_ou_texte, aura::kernel::test::Phase::Userland, 670) {
    auto* vm = new shell::lang::Interpreter();
    ScriptHost host;
    vm->SetHost(&host);
    String output;
    aura::kernel::lib::Text error;

    // Sans terminal : l'aide part en texte, sans troncature a 192 octets.
    KTEST_EXPECT(vm->Execute(StringView{"help()"}, output, error));
    KTEST_EXPECT_GT(output.GetLength(), 1000u);
    KTEST_EXPECT(Contains(output.View(), StringView{"history"}));
    KTEST_EXPECT(vm->Execute(StringView{"help(\"file.read\")"}, output, error));
    KTEST_EXPECT(Contains(output.View(), StringView{"file.read"}));
    // help(file.read) : la methode elle-meme designe le sujet.
    host.interactive = true;
    KTEST_EXPECT(vm->Execute(StringView{"help(file.read)"}, output, error));
    KTEST_EXPECT(host.last_topic.View() == StringView{"file.read"});
    KTEST_EXPECT(output.IsEmpty());
    delete vm;
}

REGISTER_TEST(terminal, session_longue_sans_epuisement, aura::kernel::test::Phase::Userland, 675) {
    auto* vm = new shell::lang::Interpreter();
    ScriptHost host;
    vm->SetHost(&host);
    String output;
    aura::kernel::lib::Text error;

    KTEST_ASSERT(vm->Execute(StringView{"let garde = [\"a\", \"b\"]"}, output, error));
    // Bien plus de commandes que les reservoirs n'en contiennent : sans
    // recuperation, les listes (64) et les noeuds (4096) seraient epuises.
    bool ok = true;
    for (int index = 0; index < 400 && ok; ++index) {
        ok = vm->Execute(StringView{"let f = fn(x) { return \"v\" + str(x) }\nlet tmp = [f(1), f(2), \"abc\".upper()]"},
                         output, error);
    }
    KTEST_EXPECT(ok);
    // Redefinir une fonction a chaque commande ne fait pas fuir les slots.
    for (int index = 0; index < 200 && ok; ++index) {
        ok = vm->Execute(StringView{"fn carre(x) { return x * x }"}, output, error);
    }
    KTEST_EXPECT(ok);
    KTEST_EXPECT(vm->Execute(StringView{"carre(7)"}, output, error));
    KTEST_EXPECT_EQ(vm->LastResult().number, 49);
    vm->Collect();
    KTEST_EXPECT(vm->FunctionCount() <= 2u);
    KTEST_EXPECT(vm->Nodes().Count() < shell::lang::NodeArena::CAPACITY / 2);
    KTEST_EXPECT(vm->Arena().ListCount() <= 4u);
    // Les valeurs encore referencees ont survecu aux tassements.
    KTEST_EXPECT(vm->Execute(StringView{"garde[1]"}, output, error));
    KTEST_EXPECT(vm->Arena().Text(vm->LastResult()) == StringView{"b"});

    // Une erreur d'analyse ne laisse pas de noeuds derriere elle.
    const std::size_t nodes = vm->Nodes().Count();
    KTEST_EXPECT_FALSE(vm->Execute(StringView{"let x = (1 +"}, output, error));
    vm->Collect();
    KTEST_EXPECT(vm->Nodes().Count() <= nodes);

    // Commande longue (texte dynamique) : plusieurs centaines d'octets.
    String program;
    program.Append("let total = 0\n");
    for (int index = 0; index < 60; ++index) program.Append("total = total + 1\n");
    program.Append("total");
    KTEST_EXPECT(vm->Execute(program.View(), output, error));
    KTEST_EXPECT_EQ(vm->LastResult().number, 60);
    delete vm;
}
