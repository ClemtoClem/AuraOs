/**
 * @file test_app.cpp
 * @brief Tests du registre d'applications, du terminal et du presse-papiers.
 */

#include "app/application.hpp"

#include <new>
#include "core/text.hpp"
#include "runtime/clipboard.hpp"
#include "ui/terminal_view.hpp"

#include "test/framework.hpp"

namespace {

    namespace app = aura::app;
    namespace core = aura::core;
    namespace runtime = aura::runtime;
    namespace ui = aura::ui;

} /* namespace */

REGISTER_TEST(app, registre_terminal, kernel::test::Phase::Userland, 400) {
    KTEST_EXPECT_GE(app::Count(), 1u);
    const app::Descriptor* terminal = app::Find(core::StringView{"terminal"});
    KTEST_ASSERT(terminal != nullptr);
    KTEST_EXPECT_EQ(core::StringView{terminal->name}, core::StringView{"Terminal"});
    KTEST_EXPECT(terminal->entry != nullptr);
    KTEST_EXPECT(app::Find(core::StringView{"absente"}) == nullptr);
}

REGISTER_TEST(app, registre_monitor, kernel::test::Phase::Userland, 405) {
    KTEST_EXPECT_GE(app::Count(), 2u);
    const app::Descriptor* monitor = app::Find(core::StringView{"monitor"});
    KTEST_ASSERT(monitor != nullptr);
    KTEST_EXPECT_EQ(core::StringView{monitor->name},
                    core::StringView{"Moniteur systeme"});
    KTEST_EXPECT(monitor->entry != nullptr);
}

REGISTER_TEST(app, registre_parametres, kernel::test::Phase::Userland, 409) {
    const app::Descriptor* settings = app::Find(core::StringView{"settings"});
    KTEST_ASSERT(settings != nullptr);
    KTEST_EXPECT_EQ(core::StringView{settings->name},
                    core::StringView{"Parametres"});
    KTEST_EXPECT(settings->entry != nullptr);
}

REGISTER_TEST(app, registre_explorateur, kernel::test::Phase::Userland, 406) {
    const app::Descriptor* explorer = app::Find(core::StringView{"explorer"});
    KTEST_ASSERT(explorer != nullptr);
    KTEST_EXPECT_EQ(core::StringView{explorer->name},
                    core::StringView{"Explorateur"});
    KTEST_EXPECT(explorer->entry != nullptr);
}

REGISTER_TEST(app, registre_multimedia, kernel::test::Phase::Userland, 407) {
    const app::Descriptor* media = app::Find(core::StringView{"media"});
    KTEST_ASSERT(media != nullptr);
    KTEST_EXPECT(media->entry != nullptr);
    const app::Descriptor* first = nullptr;
    std::size_t count = 0;
    first = app::CandidatesFor(core::StringView{"/tmp/photo.bmp"}, first, count);
    KTEST_ASSERT(first != nullptr);
    KTEST_EXPECT_EQ(core::StringView{first->id}, core::StringView{"media"});
}

REGISTER_TEST(app, registre_editeur_et_associations,
              kernel::test::Phase::Userland, 408) {
    const app::Descriptor* editor = app::Find(core::StringView{"editor"});
    KTEST_ASSERT(editor != nullptr);
    KTEST_EXPECT(editor->entry != nullptr);
    KTEST_EXPECT(core::StringView{editor->extensions}.StartsWith(
        core::StringView{"txt"}));

    const app::Descriptor* first = nullptr;
    std::size_t count = 0;
    first = app::CandidatesFor(core::StringView{"/tmp/lettre.txt"}, first, count);
    KTEST_ASSERT(first != nullptr);
    KTEST_EXPECT_GE(count, 1u);
    KTEST_EXPECT_EQ(core::StringView{first->id}, core::StringView{"editor"});
    KTEST_EXPECT(app::CandidatesFor(core::StringView{"/tmp/image.xyz"}, first,
                                    count) == nullptr);
}

REGISTER_TEST(app, terminal_retour_ligne_et_copie, kernel::test::Phase::Userland, 410) {
    alignas(ui::TerminalView) static unsigned char storage[sizeof(ui::TerminalView)]{};
    auto& terminal = *new (static_cast<void*>(storage)) ui::TerminalView();
    terminal.SetWrap(true);
    terminal.Write("une ligne tres longue ");
    terminal.Write("qui doit rester dans le modele logique");
    terminal.WriteLine("");
    KTEST_EXPECT(terminal.Wrap());
    KTEST_EXPECT_EQ(terminal.LineCount(), 2u);

    core::Text copied;
    terminal.CopyText(copied);
    KTEST_EXPECT(copied.View().StartsWith(
        core::StringView{"une ligne tres longue "}));

    terminal.SetWrap(false);
    KTEST_EXPECT_FALSE(terminal.Wrap());
    terminal.ScrollBy(3);
    terminal.ScrollColumnsBy(2);
    terminal.ScrollToBottom();
    KTEST_EXPECT_EQ(terminal.ScrollOffset(), 0u);
}

REGISTER_TEST(app, terminal_barres_defilement, kernel::test::Phase::Userland, 415) {
    alignas(ui::TerminalView) static unsigned char terminal_storage[
        sizeof(ui::TerminalView)]{};
    alignas(16) static std::uint32_t pixels[400 * 240]{};
    auto& terminal = *new (static_cast<void*>(terminal_storage)) ui::TerminalView();
    aura::gfx::Canvas canvas{pixels, 400, 240, 400};

    terminal.SetWrap(false);
    terminal.Arrange(aura::gfx::Rect<std::int32_t>{0, 0, 400, 240});
    for (int line = 0; line < 60; ++line) {
        terminal.WriteLine(core::StringView{"ligne de test numero 0000000000"});
    }
    terminal.Draw(canvas, ui::Theme::Dark());
    KTEST_EXPECT(terminal.HasVerticalScrollbar());

    terminal.ScrollBy(4);
    KTEST_EXPECT_GT(terminal.ScrollOffset(), 0u);
    terminal.ScrollToBottom();

    core::BasicText<ui::TerminalView::MAX_COLUMNS> long_line;
    for (std::size_t column = 0; column < long_line.CAPACITY - 1; ++column) {
        long_line.Append('x');
    }
    terminal.WriteLine(long_line.View());
    terminal.Draw(canvas, ui::Theme::Dark());
    KTEST_EXPECT(terminal.HasHorizontalScrollbar());
}

REGISTER_TEST(app, presse_papiers, kernel::test::Phase::Userland, 420) {
    runtime::Clipboard& clipboard = runtime::Clipboard::Shared();
    clipboard.Clear();
    KTEST_EXPECT(clipboard.Empty());
    clipboard.Set(core::StringView{"bonjour AuraOS"});
    KTEST_EXPECT_EQ(clipboard.Get(), core::StringView{"bonjour AuraOS"});
    clipboard.Set(core::StringView{"texte remplace"});
    KTEST_EXPECT_EQ(clipboard.Get(), core::StringView{"texte remplace"});
    clipboard.Clear();
    KTEST_EXPECT(clipboard.Empty());
}
