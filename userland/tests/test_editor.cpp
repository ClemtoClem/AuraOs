/**
 * @file test_editor.cpp
 * @brief Editeur : annuler/retablir, commentaires et indentation de lignes,
 *        coloration C/C++, et moteur de document (edition, mise en page,
 *        codages, .docdb, PDF).
 *
 * Les tests tournent a chaque demarrage : aucun ne touche au presse-papiers
 * partage ni a un autre etat global.
 */

#include "doc/codec.hpp"
#include "doc/docdb.hpp"
#include "doc/document.hpp"
#include "doc/image.hpp"
#include "doc/layout.hpp"
#include "doc/metrics.hpp"
#include "doc/pdf.hpp"
#include "kernel/memory.hpp"
#include "lib/string.hpp"
#include "ui/code_syntax.hpp"
#include "ui/edit_buffer.hpp"
#include "ui/widgets.hpp"

#include "test/framework.hpp"

namespace {

    namespace ui = aura::ui;
    namespace doc = aura::doc;
    using aura::kernel::lib::String;
    using aura::kernel::lib::StringView;

    void Type(ui::EditBuffer& buffer, const char* text) {
        for (const char* cursor = text; *cursor != '\0'; ++cursor) {
            (void)buffer.HandleEvent(ui::TextEvent(static_cast<std::uint8_t>(*cursor)));
        }
    }

    ui::Event Control(char letter, bool shift = false) {
        return ui::KeyEvent(static_cast<ui::Key>(letter), true, 0, shift, true);
    }

    [[nodiscard]] bool Contains(StringView haystack, StringView needle) {
        if (needle.Size() > haystack.Size()) return false;
        for (std::size_t index = 0; index + needle.Size() <= haystack.Size(); ++index) {
            if (haystack.Sub(index, needle.Size()) == needle) return true;
        }
        return false;
    }

    /// Document d'exemple : titre, paragraphe stylise, tableau, image, sommaire.
    void Sample(doc::Document& document) {
        document.Reset();
        document.title = String{"Essai"};
        document.page.format = doc::PageFormat::Letter;
        document.page.landscape = true;
        document.page.margin_left = 5000;
        doc::Position at{};
        (void)document.InsertText(at, StringView{"Rapport"}, 0);
        document.blocks[0].paragraph.kind = doc::ParagraphKind::Title;
        (void)document.Split(at);
        (void)document.InsertContents(at);
        (void)document.InsertText(at, StringView{"Introduction"}, 0);
        document.blocks[at.block].paragraph.kind = doc::ParagraphKind::Heading1;
        (void)document.Split(at);
        doc::CharStyle bold;
        bold.flags = doc::style::BOLD;
        bold.color = 0xFF0000FFu;
        (void)document.InsertText(at, StringView{"Texte "}, 0);
        (void)document.InsertText(at, StringView{"gras \xC3\xA9t\xC3\xA9"}, document.Intern(bold));
        for (int repeat = 0; repeat < 6; ++repeat) {
            (void)document.InsertText(at, StringView{" puis une suite de mots pour couper la ligne"}, 0);
        }
        document.blocks[at.block].paragraph.align = doc::Align::Justify;
        (void)document.Split(at);
        (void)document.InsertTable(at, 2, 3);
        (void)document.InsertText(at, StringView{"A1"}, 0);
        at.cell = 4;
        (void)document.InsertText(at, StringView{"B2"}, 0);
        auto* rgba = static_cast<std::uint8_t*>(malloc(2 * 2 * 4));
        for (std::size_t index = 0; index < 16; ++index) rgba[index] = static_cast<std::uint8_t>(index * 16);
        const std::uint32_t picture = document.AddPicture(2, 2, rgba);
        at = document.End();
        (void)document.InsertPicture(at, picture, 0, 0);
        (void)document.InsertText(at, StringView{"Fin"}, 0);
        document.blocks[at.block].paragraph.list = doc::ListKind::Bullet;
    }

} /* namespace */

// ============================================================================
// EDITION DE CODE
// ============================================================================

REGISTER_TEST(editor, annuler_retablir, aura::kernel::test::Phase::Userland, 700) {
    auto& buffer = *new ui::EditBuffer();
    buffer.SetMultiline(true);
    buffer.SetMaxLength(1024);
    buffer.SetUndoEnabled(true);
    Type(buffer, "un deux");
    KTEST_EXPECT(buffer.Text() == StringView{"un deux"});
    // Annulation mot par mot.
    KTEST_EXPECT(buffer.HandleEvent(Control('z')) == ui::EditBuffer::Outcome::Changed);
    KTEST_EXPECT(buffer.Text() == StringView{"un"});
    KTEST_EXPECT(buffer.Undo());
    KTEST_EXPECT(buffer.Text().Empty());
    KTEST_EXPECT_FALSE(buffer.Undo());
    KTEST_EXPECT(buffer.Redo());
    KTEST_EXPECT(buffer.HandleEvent(Control('y')) == ui::EditBuffer::Outcome::Changed);
    KTEST_EXPECT(buffer.Text() == StringView{"un deux"});
    // Retours arriere fusionnes ; une frappe efface ce qui pouvait etre retabli.
    (void)buffer.Backspace();
    (void)buffer.Backspace();
    KTEST_EXPECT(buffer.Text() == StringView{"un de"});
    KTEST_EXPECT(buffer.Undo());
    KTEST_EXPECT(buffer.Text() == StringView{"un deux"});
    Type(buffer, "!");
    KTEST_EXPECT_FALSE(buffer.CanRedo());
    // Remplacement d'une selection : une seule etape.
    buffer.Select(0, 2);
    Type(buffer, "trois");
    KTEST_EXPECT(buffer.Text() == StringView{"trois deux!"});
    KTEST_EXPECT(buffer.Undo());
    KTEST_EXPECT(buffer.Text() == StringView{"un deux!"});
    KTEST_EXPECT_EQ(buffer.SelectionStart(), 0u);
    KTEST_EXPECT_EQ(buffer.SelectionEnd(), 2u);
    // Un texte neuf vide l'historique.
    buffer.SetText(StringView{"neuf"});
    KTEST_EXPECT_FALSE(buffer.CanUndo());
    delete &buffer;
}

REGISTER_TEST(editor, lignes_indentation_commentaires, aura::kernel::test::Phase::Userland, 710) {
    auto& buffer = *new ui::EditBuffer();
    buffer.SetMultiline(true);
    buffer.SetMaxLength(1024);
    buffer.SetUndoEnabled(true);
    buffer.SetText(StringView{"a\n  b\n\nc"});
    buffer.Select(0, buffer.Size());
    KTEST_EXPECT(buffer.IndentLines(StringView{"    "}));
    KTEST_EXPECT(buffer.Text() == StringView{"    a\n      b\n\n    c"});
    KTEST_EXPECT(buffer.DedentLines(4));
    KTEST_EXPECT(buffer.Text() == StringView{"a\n  b\n\nc"});
    // Commentaires alignes sur l'indentation minimale ; lignes vides intactes.
    KTEST_EXPECT(buffer.ToggleComment(StringView{"//"}));
    KTEST_EXPECT(buffer.Text() == StringView{"// a\n//   b\n\n// c"});
    KTEST_EXPECT(buffer.LinesCommented(StringView{"//"}));
    KTEST_EXPECT(buffer.ToggleComment(StringView{"//"}));
    KTEST_EXPECT(buffer.Text() == StringView{"a\n  b\n\nc"});
    // Une seule etape d'annulation par operation.
    KTEST_EXPECT(buffer.CommentLines(StringView{"#"}));
    KTEST_EXPECT(buffer.Undo());
    KTEST_EXPECT(buffer.Text() == StringView{"a\n  b\n\nc"});
    // Sans selection : la ligne du curseur, le curseur suit le texte.
    buffer.SetCursor(4);  // dans "  b"
    KTEST_EXPECT(buffer.CommentLines(StringView{"#"}));
    KTEST_EXPECT(buffer.Text() == StringView{"a\n  # b\n\nc"});
    KTEST_EXPECT_EQ(buffer.Cursor(), 6u);
    // Une selection qui finit en colonne 0 n'inclut pas la ligne suivante.
    buffer.SetText(StringView{"x\ny\nz"});
    buffer.Select(0, 2);
    KTEST_EXPECT(buffer.IndentLines(StringView{"  "}));
    KTEST_EXPECT(buffer.Text() == StringView{"  x\ny\nz"});
    delete &buffer;
}

REGISTER_TEST(editor, coloration_c_cpp, aura::kernel::test::Phase::Userland, 720) {
    using aura::shell::SyntaxStyle;
    const StringView c{"#include <stdio.h>\nint main(void) { /* x */ return 0x1F; } // fin\n"};
    SyntaxStyle styles[128]{};
    ui::HighlightCode(ui::CodeLanguage::C, c, styles);
    KTEST_EXPECT(styles[0] == SyntaxStyle::Namespace);  // #include
    KTEST_EXPECT(styles[10] == SyntaxStyle::String);    // <stdio.h>
    KTEST_EXPECT(styles[19] == SyntaxStyle::Type);      // int
    KTEST_EXPECT(styles[23] == SyntaxStyle::Function);  // main
    KTEST_EXPECT(styles[36] == SyntaxStyle::Comment);   // /* x */
    KTEST_EXPECT(styles[44] == SyntaxStyle::Keyword);   // return
    KTEST_EXPECT(styles[51] == SyntaxStyle::Number);    // 0x1F
    KTEST_EXPECT(styles[59] == SyntaxStyle::Comment);   // // fin

    const StringView cpp{"auto s = R\"(a\"b)\"; class T final {}; bool b = nullptr;"};
    ui::HighlightCode(ui::CodeLanguage::Cpp, cpp, styles);
    KTEST_EXPECT(styles[0] == SyntaxStyle::Keyword);   // auto
    KTEST_EXPECT(styles[9] == SyntaxStyle::String);    // R"(...)"
    KTEST_EXPECT(styles[14] == SyntaxStyle::String);   // le " interne reste dans la chaine
    KTEST_EXPECT(styles[19] == SyntaxStyle::Keyword);  // class
    KTEST_EXPECT(styles[27] == SyntaxStyle::Keyword);  // final
    KTEST_EXPECT(styles[47] == SyntaxStyle::Literal);  // nullptr
    // En C, `class` n'est pas un mot-cle.
    ui::HighlightCode(ui::CodeLanguage::C, StringView{"class"}, styles);
    KTEST_EXPECT(styles[0] == SyntaxStyle::Plain);

    KTEST_EXPECT(ui::LanguageFromPath(StringView{"/src/main.cpp"}) == ui::CodeLanguage::Cpp);
    KTEST_EXPECT(ui::LanguageFromPath(StringView{"a.h"}) == ui::CodeLanguage::C);
    KTEST_EXPECT(ui::LanguageFromPath(StringView{"run.aura"}) == ui::CodeLanguage::AuraShell);
    KTEST_EXPECT(ui::LanguageFromPath(StringView{"notes.txt"}) == ui::CodeLanguage::Text);
    KTEST_EXPECT(ui::CommentPrefix(ui::CodeLanguage::AuraShell) == StringView{"#"});
    KTEST_EXPECT_EQ(ui::CodeIndentAfter(ui::CodeLanguage::C, StringView{"  if (x) {"}), 6u);
    KTEST_EXPECT_EQ(ui::CodeIndentAfter(ui::CodeLanguage::C, StringView{"  x = 1; // {"}), 2u);
}

REGISTER_TEST(editor, widget_code_edit, aura::kernel::test::Phase::Userland, 730) {
    auto& editor = *new ui::CodeEdit();
    editor.Arrange(aura::gfx::Rect<std::int32_t>{0, 0, 320, 160});
    editor.SetLanguage(ui::CodeLanguage::Cpp);
    (void)editor.SetText(StringView{"int x;\nint y;"});
    editor.SelectAll();
    KTEST_EXPECT(editor.ToggleComment());
    KTEST_EXPECT(editor.Text() == StringView{"// int x;\n// int y;"});
    KTEST_EXPECT(editor.IsModified());
    KTEST_EXPECT(editor.Undo());
    KTEST_EXPECT(editor.Text() == StringView{"int x;\nint y;"});
    KTEST_EXPECT(editor.Redo());
    editor.SelectAll();
    KTEST_EXPECT(editor.Indent());
    KTEST_EXPECT(editor.Text() == StringView{"    // int x;\n    // int y;"});
    KTEST_EXPECT_EQ(editor.LineCount(), 2u);
    alignas(16) static std::uint32_t pixels[320 * 160]{};
    aura::gfx::Canvas canvas{pixels, 320, 160, 320};
    editor.Draw(canvas, ui::Theme::Dark());
    delete &editor;
}

// ============================================================================
// DOCUMENT
// ============================================================================

REGISTER_TEST(editor, document_edition, aura::kernel::test::Phase::Userland, 740) {
    auto& document = *new doc::Document();
    doc::Position at{};
    KTEST_EXPECT(document.InsertText(at, StringView{"Bonjour monde"}, 0));
    at.offset = 7;
    KTEST_EXPECT(document.Split(at));
    KTEST_ASSERT_EQ(document.blocks.GetSize(), 2u);
    KTEST_EXPECT(document.blocks[0].paragraph.text == "Bonjour");
    KTEST_EXPECT(document.blocks[1].paragraph.text == " monde");
    KTEST_EXPECT(document.Backspace(at));  // fusion
    KTEST_EXPECT_EQ(document.blocks.GetSize(), 1u);
    KTEST_EXPECT_EQ(at.offset, 7u);
    // Mise en forme d'une plage.
    document.ChangeStyle(doc::Position{0, 0, 0}, doc::Position{0, 0, 7},
                         [](doc::CharStyle& style) { style.flags |= doc::style::BOLD; });
    KTEST_EXPECT(document.RangeHasFlag(doc::Position{0, 0, 0}, doc::Position{0, 0, 7}, doc::style::BOLD));
    KTEST_EXPECT_FALSE(document.RangeHasFlag(doc::Position{0, 0, 0}, doc::Position{0, 0, 9}, doc::style::BOLD));
    KTEST_EXPECT_EQ(document.styles.GetSize(), 2u);
    // Texte multiligne : un paragraphe par ligne.
    at = document.End();
    KTEST_EXPECT(document.InsertText(at, StringView{"\nligne 2\nligne 3"}, 0));
    KTEST_EXPECT_EQ(document.blocks.GetSize(), 3u);
    // Suppression a travers trois paragraphes.
    doc::Position from{0, 0, 3};
    KTEST_EXPECT(document.Erase(from, doc::Position{2, 0, 6}));
    KTEST_EXPECT_EQ(document.blocks.GetSize(), 1u);
    KTEST_EXPECT(document.blocks[0].paragraph.text == "Bon3");
    KTEST_EXPECT_EQ(document.blocks[0].paragraph.styles.GetLength(), 4u);
    // Tableau : lignes et colonnes.
    at = document.End();
    KTEST_EXPECT(document.InsertTable(at, 2, 2));
    KTEST_EXPECT(document.blocks[at.block].kind == doc::BlockKind::Table);
    KTEST_EXPECT(document.AddRow(at, true));
    KTEST_EXPECT(document.AddColumn(at, true));
    KTEST_EXPECT_EQ(document.blocks[at.block].table.rows, 3u);
    KTEST_EXPECT_EQ(document.blocks[at.block].table.columns, 3u);
    KTEST_EXPECT(document.RemoveColumn(at));
    KTEST_EXPECT_EQ(document.blocks[at.block].table.CellCount(), 6u);
    // Un objet est supprime d'un coup.
    at = document.End();
    KTEST_EXPECT(document.InsertPageBreak(at));
    const std::size_t blocks = document.blocks.GetSize();
    doc::Position object{static_cast<std::uint32_t>(at.block - 1), 0, 0};
    KTEST_EXPECT(document.Delete(object));
    KTEST_EXPECT_EQ(document.blocks.GetSize(), blocks - 1);
    String plain;
    document.PlainText(document.Start(), document.End(), plain);
    KTEST_EXPECT(Contains(plain.View(), StringView{"Bon3"}));
    delete &document;
}

REGISTER_TEST(editor, document_mise_en_page, aura::kernel::test::Phase::Userland, 750) {
    auto& document = *new doc::Document();
    auto& layout = *new doc::Layout();
    // Largeurs AFM : « Hello » en Helvetica 11 pt.
    KTEST_EXPECT_EQ(doc::TextWidth(0, StringView{"Hello"}, 11 * doc::POINT), 2506);
    KTEST_EXPECT_EQ(doc::ToWinAnsi(0x20AC), 0x80u);  // euro
    KTEST_EXPECT_EQ(doc::ToWinAnsi(0xE9), 0xE9u);
    KTEST_EXPECT_EQ(doc::PageWidth(document.page), 59528);

    // Assez de texte pour plusieurs pages.
    doc::Position at{};
    for (int line = 0; line < 120; ++line) {
        (void)document.InsertText(at, StringView{"Une phrase assez longue pour remplir la ligne et passer a la suivante. "}, 0);
        (void)document.Split(at);
    }
    layout.Build(document);
    KTEST_EXPECT_GT(layout.PageCount(), 2u);
    // Toute position a une ligne, et le clic sur le curseur y ramene.
    std::uint32_t page = 0;
    doc::Cp x = 0;
    doc::Cp top = 0;
    doc::Cp height = 0;
    const doc::Position probe{60, 0, 30};
    KTEST_ASSERT(layout.Caret(document, probe, page, x, top, height));
    const doc::Position hit = layout.HitTest(document, page, x, top + height / 2);
    KTEST_EXPECT(hit == probe);
    // Bas puis haut ramene a la meme ligne.
    bool moved = false;
    const doc::Position down = layout.Vertical(document, probe, x, true, moved);
    KTEST_EXPECT(moved);
    const doc::Position up = layout.Vertical(document, down, x, false, moved);
    KTEST_EXPECT(up == probe);

    // Sommaire : la seconde passe connait la page du titre.
    document.Reset();
    at = doc::Position{};
    (void)document.InsertContents(at);
    (void)document.InsertPageBreak(at);
    (void)document.InsertText(at, StringView{"Chapitre"}, 0);
    document.blocks[at.block].paragraph.kind = doc::ParagraphKind::Heading1;
    layout.Build(document);
    KTEST_ASSERT_EQ(layout.headings.GetSize(), 1u);
    KTEST_EXPECT_EQ(layout.headings[0].page, 1u);
    bool numbered = false;
    for (const doc::LaidRun& run : layout.pages[0].runs) {
        numbered = numbered || layout.RunText(document, 0, run) == StringView{"2"};
    }
    KTEST_EXPECT(numbered);
    delete &layout;
    delete &document;
}

REGISTER_TEST(editor, codages_binaires, aura::kernel::test::Phase::Userland, 760) {
    // Doubles IEEE calcules sans virgule flottante.
    KTEST_EXPECT_EQ(doc::EncodeReal(1100, 100), 0x4026000000000000ull);  // 11
    KTEST_EXPECT_EQ(doc::EncodeReal(115, 100), 0x3FF2666666666666ull);   // 1,15
    KTEST_EXPECT_EQ(doc::EncodeReal(1, 10), 0x3FB999999999999Aull);      // 0,1
    KTEST_EXPECT_EQ(doc::EncodeReal(-59528, 100), 0xC0829A3D70A3D70Aull); // -595,28
    KTEST_EXPECT_EQ(doc::EncodeReal(0, 1), 0ull);
    KTEST_EXPECT_EQ(doc::DecodeReal(0x4026000000000000ull, 100), 1100);
    KTEST_EXPECT_EQ(doc::DecodeReal(0x3FF2666666666666ull, 100), 115);
    KTEST_EXPECT_EQ(doc::DecodeReal(doc::EncodeReal(-59528, 100), 100), -59528);
    // zlib stocke, relu par l'inflateur.
    KTEST_EXPECT_EQ(doc::Adler32(reinterpret_cast<const std::uint8_t*>("Wikipedia"), 9), 0x11E60398u);
    static std::uint8_t source[70000];
    for (std::size_t index = 0; index < sizeof(source); ++index) source[index] = static_cast<std::uint8_t>(index * 7);
    String packed;
    doc::ZlibStore(source, sizeof(source), packed);
    static std::uint8_t unpacked[70000];
    std::size_t written = 0;
    KTEST_EXPECT(doc::ZlibInflate(reinterpret_cast<const std::uint8_t*>(packed.View().GetData()), packed.GetLength(),
                                  unpacked, sizeof(unpacked), written));
    KTEST_EXPECT_EQ(written, sizeof(source));
    bool same = true;
    for (std::size_t index = 0; index < sizeof(source); ++index) same = same && source[index] == unpacked[index];
    KTEST_EXPECT(same);
}

REGISTER_TEST(editor, docdb_aller_retour, aura::kernel::test::Phase::Userland, 770) {
    auto& document = *new doc::Document();
    auto& loaded = *new doc::Document();
    Sample(document);
    String bytes;
    aura::kernel::lib::Text error;
    KTEST_ASSERT(doc::SaveDocDb(document, bytes, error));
    const auto* data = reinterpret_cast<const std::uint8_t*>(bytes.View().GetData());
    KTEST_EXPECT(doc::IsDocDb(data, bytes.GetLength()));
    KTEST_EXPECT(Contains(bytes.View(), StringView{"apps-lib.docdb"}));
    KTEST_ASSERT(doc::LoadDocDb(data, bytes.GetLength(), loaded, error));

    KTEST_EXPECT(loaded.title == "Essai");
    KTEST_EXPECT(loaded.page.format == doc::PageFormat::Letter);
    KTEST_EXPECT(loaded.page.landscape);
    KTEST_EXPECT_EQ(loaded.page.margin_left, 5000);
    KTEST_ASSERT_EQ(loaded.blocks.GetSize(), document.blocks.GetSize());
    for (std::size_t index = 0; index < document.blocks.GetSize(); ++index) {
        const doc::Block& original = document.blocks[index];
        const doc::Block& copy = loaded.blocks[index];
        KTEST_EXPECT(original.kind == copy.kind);
        if (original.kind == doc::BlockKind::Paragraph) {
            KTEST_EXPECT(original.paragraph.text == copy.paragraph.text);
            KTEST_EXPECT(original.paragraph.kind == copy.paragraph.kind);
            KTEST_EXPECT(original.paragraph.align == copy.paragraph.align);
            KTEST_EXPECT(original.paragraph.list == copy.paragraph.list);
            for (std::size_t at = 0; at < original.paragraph.Size(); ++at) {
                KTEST_EXPECT(document.Style(original.paragraph.StyleAt(at)) == loaded.Style(copy.paragraph.StyleAt(at)));
            }
        }
        if (original.kind == doc::BlockKind::Table) {
            KTEST_EXPECT_EQ(copy.table.rows, original.table.rows);
            KTEST_EXPECT_EQ(copy.table.columns, original.table.columns);
            KTEST_EXPECT(copy.table.header);
            KTEST_EXPECT(copy.table.cells[0].text == "A1");
            KTEST_EXPECT(copy.table.cells[4].text == "B2");
        }
        if (original.kind == doc::BlockKind::Image) {
            const doc::Picture* picture = loaded.FindPicture(copy.picture);
            KTEST_ASSERT(picture != nullptr);
            KTEST_EXPECT_EQ(picture->Width(), 2u);
            KTEST_EXPECT_EQ(picture->Rgba()[5], 80u);
        }
    }
    // Un octet modifie : le CRC refuse le fichier.
    String corrupt{bytes.View()};
    corrupt[20] = static_cast<char>(corrupt[20] ^ 0x40);
    KTEST_EXPECT_FALSE(doc::LoadDocDb(reinterpret_cast<const std::uint8_t*>(corrupt.View().GetData()), corrupt.GetLength(),
                                      loaded, error));
    KTEST_EXPECT_FALSE(error.Empty());
    delete &loaded;
    delete &document;
}

REGISTER_TEST(editor, export_pdf, aura::kernel::test::Phase::Userland, 780) {
    auto& document = *new doc::Document();
    auto& layout = *new doc::Layout();
    Sample(document);
    layout.Build(document);
    String pdf;
    aura::kernel::lib::Text error;
    KTEST_ASSERT(doc::ExportPdf(document, layout, pdf, error));
    const StringView view = pdf.View();
    KTEST_EXPECT(view.StartsWith(StringView{"%PDF-1.4"}));
    KTEST_EXPECT(Contains(view, StringView{"/BaseFont /Helvetica-Bold"}));
    KTEST_EXPECT(Contains(view, StringView{"/Subtype /Image"}));
    KTEST_EXPECT(Contains(view, StringView{"/SMask"}));
    KTEST_EXPECT(Contains(view, StringView{"/Outlines"}));
    KTEST_EXPECT(Contains(view, StringView{"(Introduction)"}));
    KTEST_EXPECT(Contains(view, StringView{"Tw"}));  // justification
    KTEST_EXPECT(Contains(view, StringView{"/MediaBox [0 0 792 612]"}));  // Letter paysage
    KTEST_EXPECT(Contains(view, StringView{"%%EOF"}));
    // La table xref pointe bien sur les objets.
    std::size_t xref = 0;
    for (std::size_t index = view.Size() - 6; index > 0; --index) {
        if (view.Sub(index, 9) == StringView{"startxref"}) {
            for (std::size_t digit = index + 10; digit < view.Size() && view[digit] >= '0' && view[digit] <= '9'; ++digit) {
                xref = xref * 10 + static_cast<std::size_t>(view[digit] - '0');
            }
            break;
        }
    }
    KTEST_ASSERT(view.Sub(xref, 4) == StringView{"xref"});
    // Entree de l'objet 1 : 20 octets apres l'en-tete "xref\n0 N\n" et l'entree 0.
    std::size_t line = xref + 5;
    while (view[line] != '\n') ++line;
    std::size_t offset = 0;
    for (std::size_t digit = line + 21; digit < line + 31; ++digit) offset = offset * 10 + static_cast<std::size_t>(view[digit] - '0');
    KTEST_EXPECT(view.Sub(offset, 7) == StringView{"1 0 obj"});
    delete &layout;
    delete &document;
}

REGISTER_TEST(editor, docdb_ecrit_par_scribe, aura::kernel::test::Phase::Userland, 775) {
    static constexpr std::uint8_t SCRIBE[] = {
#include "scribe_sample.inc"
    };
    auto& document = *new doc::Document();
    aura::kernel::lib::Text error;
    KTEST_ASSERT(doc::LoadDocDb(SCRIBE, sizeof(SCRIBE), document, error));
    KTEST_EXPECT(document.title == "Essai");
    KTEST_EXPECT(document.page.format == doc::PageFormat::Letter);
    KTEST_EXPECT(document.page.landscape);
    KTEST_ASSERT_GE(document.blocks.GetSize(), 7u);
    KTEST_EXPECT(document.blocks[0].paragraph.kind == doc::ParagraphKind::Title);
    KTEST_EXPECT(document.blocks[0].paragraph.text == "Rapport");
    KTEST_EXPECT(document.blocks[1].kind == doc::BlockKind::Contents);
    KTEST_EXPECT(document.blocks[2].paragraph.kind == doc::ParagraphKind::Heading1);
    KTEST_EXPECT(document.blocks[3].paragraph.align == doc::Align::Justify);
    // « gras été » : gras et rouge.
    const doc::Paragraph& body = document.blocks[3].paragraph;
    KTEST_EXPECT((document.Style(body.StyleAt(6)).flags & doc::style::BOLD) != 0);
    KTEST_EXPECT_EQ(document.Style(body.StyleAt(6)).color, 0xFF0000FFu);
    KTEST_EXPECT_EQ(document.Style(body.StyleAt(0)).flags, 0u);
    KTEST_EXPECT(document.blocks[4].kind == doc::BlockKind::Table);
    KTEST_EXPECT(document.blocks[4].table.header);
    KTEST_EXPECT(document.blocks[4].table.cells[4].text == "B2");
    KTEST_EXPECT(document.blocks[5].kind == doc::BlockKind::Image);
    KTEST_EXPECT(document.FindPicture(document.blocks[5].picture) != nullptr);
    KTEST_EXPECT(document.blocks[6].paragraph.list == doc::ListKind::Bullet);
    delete &document;
}

namespace {

    void Be32(String& out, std::uint32_t value) {
        out.PushBack(static_cast<char>(value >> 24));
        out.PushBack(static_cast<char>(value >> 16));
        out.PushBack(static_cast<char>(value >> 8));
        out.PushBack(static_cast<char>(value));
    }

    /// Bloc PNG (le CRC n'est pas verifie par le decodeur : zero).
    void Chunk(String& out, const char* type, StringView body) {
        Be32(out, static_cast<std::uint32_t>(body.Size()));
        out.Append(StringView{type, 4});
        out.Append(body);
        Be32(out, 0);
    }

    void Png(String& out, std::uint32_t width, std::uint32_t height, std::uint8_t depth, std::uint8_t color,
             StringView raw, StringView palette = {}, StringView transparency = {}) {
        out.Append(StringView{"\x89PNG\r\n\x1A\n", 8});
        String header;
        Be32(header, width);
        Be32(header, height);
        header.PushBack(static_cast<char>(depth));
        header.PushBack(static_cast<char>(color));
        header.Append(StringView{"\0\0\0", 3});
        Chunk(out, "IHDR", header.View());
        if (!palette.Empty()) Chunk(out, "PLTE", palette);
        if (!transparency.Empty()) Chunk(out, "tRNS", transparency);
        String zlib;
        doc::ZlibStore(reinterpret_cast<const std::uint8_t*>(raw.Data()), raw.Size(), zlib);
        // Deux blocs IDAT : le flux est concatene.
        const std::size_t half = zlib.GetLength() / 2;
        Chunk(out, "IDAT", zlib.View().Sub(0, half));
        Chunk(out, "IDAT", zlib.View().Sub(half, zlib.GetLength() - half));
        Chunk(out, "IEND", StringView{});
    }

    [[nodiscard]] bool Pixel(const std::uint8_t* rgba, std::size_t index, std::uint8_t r, std::uint8_t g, std::uint8_t b,
                             std::uint8_t a) {
        const std::uint8_t* pixel = rgba + index * 4;
        return pixel[0] == r && pixel[1] == g && pixel[2] == b && pixel[3] == a;
    }

} /* namespace */

REGISTER_TEST(editor, images_png_bmp_ppm, aura::kernel::test::Phase::Userland, 785) {
    aura::kernel::lib::SmallText error;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint8_t* rgba = nullptr;

    // RVBA 8 bits, filtres Sub puis Up.
    static constexpr char RAW_RGBA[] = {1, 10, 20, 30, static_cast<char>(255), 30, 30, 30, static_cast<char>(129),
                                        2, 5,  5,  5,  0,                       5,  5,  5,  static_cast<char>(128)};
    String png;
    Png(png, 2, 2, 8, 6, StringView{RAW_RGBA, sizeof(RAW_RGBA)});
    KTEST_ASSERT(doc::IsPng(reinterpret_cast<const std::uint8_t*>(png.ToCStr()), png.GetLength()));
    KTEST_ASSERT(doc::DecodeImage(reinterpret_cast<const std::uint8_t*>(png.ToCStr()), png.GetLength(), width, height,
                                  rgba, error));
    KTEST_EXPECT_EQ(width, 2u);
    KTEST_EXPECT_EQ(height, 2u);
    KTEST_EXPECT(Pixel(rgba, 0, 10, 20, 30, 255));
    KTEST_EXPECT(Pixel(rgba, 1, 40, 50, 60, 128));
    KTEST_EXPECT(Pixel(rgba, 2, 15, 25, 35, 255));
    KTEST_EXPECT(Pixel(rgba, 3, 45, 55, 65, 0));
    free(rgba);

    // Palette 1 bit avec transparence : rouge, bleu (transparent), rouge.
    static constexpr char RAW_PALETTE[] = {0, static_cast<char>(0xA0)};
    static constexpr char PALETTE[] = {static_cast<char>(255), 0, 0, 0, 0, static_cast<char>(255)};
    static constexpr char ALPHA[] = {static_cast<char>(255), 0};
    String indexed;
    Png(indexed, 3, 1, 1, 3, StringView{RAW_PALETTE, 2}, StringView{PALETTE, 6}, StringView{ALPHA, 2});
    KTEST_ASSERT(doc::DecodeImage(reinterpret_cast<const std::uint8_t*>(indexed.ToCStr()), indexed.GetLength(), width,
                                  height, rgba, error));
    KTEST_EXPECT_EQ(width, 3u);
    KTEST_EXPECT(Pixel(rgba, 0, 0, 0, 255, 0));
    KTEST_EXPECT(Pixel(rgba, 1, 255, 0, 0, 255));
    KTEST_EXPECT(Pixel(rgba, 2, 0, 0, 255, 0));
    free(rgba);

    // PPM binaire.
    static constexpr char PPM[] = "P6\n# commentaire\n2 1\n255\n\x01\x02\x03\xFF\x80\x00";
    KTEST_ASSERT(doc::DecodeImage(reinterpret_cast<const std::uint8_t*>(PPM), sizeof(PPM) - 1, width, height, rgba,
                                  error));
    KTEST_EXPECT_EQ(width, 2u);
    KTEST_EXPECT_EQ(height, 1u);
    KTEST_EXPECT(Pixel(rgba, 0, 1, 2, 3, 255));
    KTEST_EXPECT(Pixel(rgba, 1, 255, 128, 0, 255));
    free(rgba);

    // BMP 24 bits, 1 x 1, lignes ascendantes.
    std::uint8_t bmp[58] = {'B', 'M', 58, 0, 0, 0, 0, 0, 0, 0, 54, 0, 0, 0, 40, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0,
                            1,   0,   24, 0, 0, 0, 0, 0, 4, 0, 0,  0, 0, 0, 0,  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    bmp[54] = 0x30;  // B
    bmp[55] = 0x20;  // G
    bmp[56] = 0x10;  // R
    KTEST_ASSERT(doc::DecodeImage(bmp, sizeof(bmp), width, height, rgba, error));
    KTEST_EXPECT(Pixel(rgba, 0, 0x10, 0x20, 0x30, 255));
    free(rgba);

    // Formats refuses, sans fuite ni tampon rendu.
    static constexpr char JUNK[] = "GIF89a....";
    KTEST_EXPECT_FALSE(doc::DecodeImage(reinterpret_cast<const std::uint8_t*>(JUNK), sizeof(JUNK) - 1, width, height,
                                        rgba, error));
    KTEST_EXPECT(rgba == nullptr);
    String huge;
    Png(huge, 4096, 1, 8, 2, StringView{"\0", 1});
    KTEST_EXPECT_FALSE(doc::DecodeImage(reinterpret_cast<const std::uint8_t*>(huge.ToCStr()), huge.GetLength(), width,
                                        height, rgba, error));
}
