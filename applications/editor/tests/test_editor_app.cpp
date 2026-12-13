/**
 * @file test_editor_app.cpp
 * @brief Application Editeur : chemins, vue de document (saisie, styles,
 *        annulation, tableaux, mise en page) et rendu des pages.
 *
 * Les tests tournent a chaque demarrage : ni presse-papiers partage, ni
 * fichier, ni autre etat global.
 */

#include "editor/doc_view.hpp"
#include "editor/files.hpp"
#include "gfx/canvas.hpp"
#include "kernel/memory.hpp"
#include "test/framework.hpp"
#include "ui/layout.hpp"

namespace {

    namespace doc = aura::doc;
    namespace editor = aura::editor;
    namespace gfx = aura::gfx;
    namespace ui = aura::ui;
    using aura::kernel::lib::StringView;

    void Type(editor::DocumentView& view, const char* text) {
        for (const char* cursor = text; *cursor != '\0'; ++cursor) {
            (void)view.OnEvent(ui::TextEvent(static_cast<std::uint8_t>(*cursor)));
        }
    }

    bool Key(editor::DocumentView& view, ui::Key key, bool shift = false, bool control = false) {
        return view.OnEvent(ui::KeyEvent(key, true, 0, shift, control));
    }

    bool Control(editor::DocumentView& view, char letter, bool shift = false) {
        return view.OnEvent(ui::KeyEvent(static_cast<ui::Key>(letter), true, 0, shift, true));
    }

    [[nodiscard]] editor::DocumentView& NewView() {
        auto& view = *new editor::DocumentView();
        view.Arrange(gfx::Rect<std::int32_t>{0, 0, 640, 480});
        view.Document().Reset();
        view.Loaded();
        view.SetFocus(true);
        return view;
    }

} /* namespace */

REGISTER_TEST(editor_app, chemins, aura::kernel::test::Phase::Userland, 790) {
    KTEST_EXPECT(editor::BaseName("/home/bob/notes.txt") == StringView{"notes.txt"});
    KTEST_EXPECT(editor::BaseName("/home/bob/") == StringView{"bob"});
    KTEST_EXPECT(editor::BaseName("/") == StringView{"/"});
    KTEST_EXPECT(editor::DirName("/home/bob/notes.txt") == StringView{"/home/bob"});
    KTEST_EXPECT(editor::DirName("/notes.txt") == StringView{"/"});
    KTEST_EXPECT(editor::DirName("notes.txt") == StringView{"/"});
    KTEST_EXPECT(editor::Extension("/a/b.tar.gz") == StringView{"gz"});
    KTEST_EXPECT(editor::Extension("/a/.profile").Empty());
    KTEST_EXPECT(editor::Extension("/a.b/sans").Empty());
    editor::PathText path;
    editor::WithExtension("/tmp/rapport.docdb", "pdf", path);
    KTEST_EXPECT(path.View() == StringView{"/tmp/rapport.pdf"});
    editor::WithExtension("/tmp/rapport", "docdb", path);
    KTEST_EXPECT(path.View() == StringView{"/tmp/rapport.docdb"});
    editor::JoinPath("/", "etc", path);
    KTEST_EXPECT(path.View() == StringView{"/etc"});
    editor::JoinPath("/etc/", "aura", path);
    KTEST_EXPECT(path.View() == StringView{"/etc/aura"});
    KTEST_EXPECT(editor::EqualsNoCase("DocDB", "docdb"));
    KTEST_EXPECT_FALSE(editor::EqualsNoCase("doc", "docdb"));
}

REGISTER_TEST(editor_app, document_saisie_annulation, aura::kernel::test::Phase::Userland, 791) {
    editor::DocumentView& view = NewView();
    doc::Document& document = view.Document();
    Type(view, "Bonjour le monde");
    KTEST_EXPECT(document.blocks[0].paragraph.text == "Bonjour le monde");
    KTEST_EXPECT(view.IsModified());
    // Un mot par etape (l'espace ouvre le mot suivant).
    KTEST_ASSERT(Control(view, 'z'));
    KTEST_EXPECT(document.blocks[0].paragraph.text == "Bonjour le");
    KTEST_ASSERT(Control(view, 'z'));
    KTEST_EXPECT(document.blocks[0].paragraph.text == "Bonjour");
    KTEST_ASSERT(Control(view, 'y'));
    KTEST_EXPECT(document.blocks[0].paragraph.text == "Bonjour le");
    KTEST_ASSERT(Control(view, 'z', true));  // Ctrl+Maj+Z : retablir
    KTEST_EXPECT(document.blocks[0].paragraph.text == "Bonjour le monde");

    // Style en attente : Ctrl+B sans selection, puis saisie.
    KTEST_ASSERT(Key(view, ui::Key::End));
    KTEST_ASSERT(Control(view, 'b'));
    KTEST_EXPECT(view.FlagActive(doc::style::BOLD));
    Type(view, "!");
    const doc::Paragraph& paragraph = document.blocks[0].paragraph;
    KTEST_EXPECT((document.Style(paragraph.StyleAt(paragraph.Size() - 1)).flags & doc::style::BOLD) != 0);
    KTEST_EXPECT_EQ(document.Style(paragraph.StyleAt(0)).flags, 0u);

    // Selection d'un mot puis italique.
    KTEST_ASSERT(Key(view, ui::Key::Home));
    for (int index = 0; index < 7; ++index) KTEST_ASSERT(Key(view, ui::Key::Right, true));
    KTEST_EXPECT(view.HasSelection());
    KTEST_ASSERT(Control(view, 'i'));
    KTEST_EXPECT((document.Style(paragraph.StyleAt(3)).flags & doc::style::ITALIC) != 0);
    KTEST_EXPECT((document.Style(paragraph.StyleAt(8)).flags & doc::style::ITALIC) == 0);

    // Entree coupe le paragraphe ; un titre est suivi d'un paragraphe normal.
    view.SetKind(doc::ParagraphKind::Heading1);
    KTEST_ASSERT(Key(view, ui::Key::End));
    KTEST_ASSERT(Key(view, ui::Key::Enter));
    Type(view, "Suite");
    KTEST_ASSERT_EQ(document.blocks.GetSize(), std::size_t{2});
    KTEST_EXPECT(document.blocks[0].paragraph.kind == doc::ParagraphKind::Heading1);
    KTEST_EXPECT(document.blocks[1].paragraph.kind == doc::ParagraphKind::Normal);
    KTEST_EXPECT(document.blocks[1].paragraph.text == "Suite");

    // Effacement d'une selection qui traverse deux paragraphes.
    KTEST_ASSERT(Control(view, 'a'));
    KTEST_ASSERT(Key(view, ui::Key::Backspace));
    KTEST_ASSERT_EQ(document.blocks.GetSize(), std::size_t{1});
    KTEST_EXPECT(document.blocks[0].paragraph.text.IsEmpty());
    KTEST_ASSERT(Control(view, 'z'));
    KTEST_EXPECT(document.blocks[1].paragraph.text == "Suite");
    view.ClearModified();
    KTEST_EXPECT_FALSE(view.IsModified());
    delete &view;
}

REGISTER_TEST(editor_app, document_tableau_et_page, aura::kernel::test::Phase::Userland, 792) {
    editor::DocumentView& view = NewView();
    doc::Document& document = view.Document();
    Type(view, "Avant");
    KTEST_ASSERT(view.InsertTable(2, 2));
    KTEST_ASSERT(view.InTable());
    Type(view, "A1");
    KTEST_ASSERT(Key(view, ui::Key::Tab));
    Type(view, "B1");
    KTEST_ASSERT(Key(view, ui::Key::Tab));
    KTEST_ASSERT(Key(view, ui::Key::Tab));
    Type(view, "B2");
    // Tab dans la derniere cellule : une ligne de plus.
    KTEST_ASSERT(Key(view, ui::Key::Tab));
    Type(view, "A3");
    std::size_t table = 0;
    for (std::size_t index = 0; index < document.blocks.GetSize(); ++index) {
        if (document.blocks[index].kind == doc::BlockKind::Table) table = index;
    }
    const doc::Table& grid = document.blocks[table].table;
    KTEST_EXPECT_EQ(grid.rows, std::uint16_t{3});
    KTEST_EXPECT(grid.cells[0].text == "A1");
    KTEST_EXPECT(grid.cells[1].text == "B1");
    KTEST_EXPECT(grid.cells[3].text == "B2");
    KTEST_EXPECT(grid.cells[4].text == "A3");
    KTEST_ASSERT(view.AddColumn(true));
    KTEST_EXPECT_EQ(document.blocks[table].table.columns, std::uint16_t{3});
    KTEST_ASSERT(view.RemoveRow());
    KTEST_EXPECT_EQ(document.blocks[table].table.rows, std::uint16_t{2});
    KTEST_ASSERT(Control(view, 'z'));
    KTEST_EXPECT_EQ(document.blocks[table].table.rows, std::uint16_t{3});

    // Mise en page : format, orientation, et nombre de pages.
    doc::PageSetup page = document.page;
    page.format = doc::PageFormat::A5;
    page.landscape = true;
    view.SetPage(page);
    KTEST_EXPECT_EQ(view.Layout().PageWidth(), 59528);
    KTEST_EXPECT_EQ(view.Layout().PageHeight(), 41953);
    KTEST_ASSERT(Key(view, ui::Key::End, false, true));  // Ctrl+Fin : apres le tableau
    KTEST_EXPECT_FALSE(view.InTable());
    KTEST_ASSERT(view.InsertPageBreak());
    KTEST_EXPECT_GE(view.Layout().PageCount(), std::size_t{2});
    KTEST_ASSERT(view.InsertContents());
    view.SetZoom(50);
    KTEST_EXPECT_EQ(view.EffectiveZoom(), 50);
    view.SetZoom(0);
    KTEST_EXPECT_EQ(view.Zoom(), 0);

    // Image RGBA 2 x 2 : 0,75 pt par pixel.
    auto* rgba = static_cast<std::uint8_t*>(malloc(16));
    for (std::size_t index = 0; index < 16; ++index) rgba[index] = 0xFF;
    KTEST_ASSERT(view.InsertPicture(2, 2, rgba));
    bool found = false;
    for (const doc::Block& block : document.blocks) {
        if (block.kind == doc::BlockKind::Image) {
            found = true;
            KTEST_EXPECT_EQ(block.width, 150);
            KTEST_EXPECT(document.FindPicture(block.picture) != nullptr);
        }
    }
    KTEST_EXPECT(found);
    delete &view;
}

REGISTER_TEST(editor_app, document_rendu, aura::kernel::test::Phase::Userland, 793) {
    editor::DocumentView& view = NewView();
    Type(view, "Rendu des pages");
    view.SetKind(doc::ParagraphKind::Title);
    constexpr std::int32_t WIDTH = 320;
    constexpr std::int32_t HEIGHT = 240;
    auto* pixels = static_cast<std::uint32_t*>(malloc(WIDTH * HEIGHT * 4));
    KTEST_ASSERT(pixels != nullptr);
    gfx::Canvas canvas(pixels, WIDTH, HEIGHT, WIDTH);
    view.Arrange(gfx::Rect<std::int32_t>{0, 0, WIDTH, HEIGHT});
    view.Draw(canvas, ui::Theme::Light());
    // Pleine largeur : la page tient dans la vue.
    KTEST_EXPECT_GT(view.EffectiveZoom(), 0);
    KTEST_EXPECT_LT(view.EffectiveZoom(), 60);
    // Page blanche au centre, texte fonce du titre en haut de page.
    std::size_t white = 0;
    std::size_t dark = 0;
    for (std::int32_t index = 0; index < WIDTH * HEIGHT; ++index) {
        const std::uint32_t pixel = pixels[index] & 0xFFFFFFu;
        if (pixel == 0xFFFFFFu) ++white;
        const std::uint32_t red = (pixel >> 16) & 0xFF;
        const std::uint32_t blue = pixel & 0xFF;
        if (red < 0x60 && blue < 0xA0) ++dark;
    }
    KTEST_EXPECT_GT(white, std::size_t{20000});
    KTEST_EXPECT_GT(dark, std::size_t{20});
    free(pixels);
    delete &view;
}

REGISTER_TEST(editor_app, document_taille_police_ui, aura::kernel::test::Phase::Userland, 794) {
    // La resolution des polices de l'interface (en pixels) ne doit pas
    // changer la taille du texte du document (en centiemes de point).
    editor::DocumentView& view = NewView();
    const doc::Cp before = view.EffectiveSize();
    ui::ResolveFonts(view, 13);
    KTEST_EXPECT_EQ(view.EffectiveSize(), before);
    KTEST_EXPECT(!view.CanUndo());
    Type(view, "Texte");
    KTEST_EXPECT_EQ(view.EffectiveSize(), before);
    KTEST_EXPECT_GT(before, 8 * doc::POINT);
    delete &view;
}
