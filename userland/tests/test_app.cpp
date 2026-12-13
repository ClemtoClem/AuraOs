/**
 * @file test_app.cpp
 * @brief Tests du registre d'applications, du terminal et du presse-papiers.
 */

#include "app/application.hpp"

#include <new>
#include "hal/timer.hpp"
#include "lib/text.hpp"
#include "proc/process.hpp"
#include "runtime/clipboard.hpp"
#include "sched/runtime.hpp"
#include "sys/abi.hpp"
#include "ui/terminal_view.hpp"

#include "test/framework.hpp"

namespace {

    namespace app = aura::app;
    namespace runtime = aura::runtime;
    namespace ui = aura::ui;

    void Write16(std::uint8_t* data, std::uint16_t value) {
        data[0] = static_cast<std::uint8_t>(value & 0xFFu);
        data[1] = static_cast<std::uint8_t>(value >> 8);
    }

    void Write32(std::uint8_t* data, std::uint32_t value) {
        data[0] = static_cast<std::uint8_t>(value & 0xFFu);
        data[1] = static_cast<std::uint8_t>((value >> 8) & 0xFFu);
        data[2] = static_cast<std::uint8_t>((value >> 16) & 0xFFu);
        data[3] = static_cast<std::uint8_t>((value >> 24) & 0xFFu);
    }

    std::size_t MakeWav(std::uint8_t* output) {
        constexpr std::uint32_t data_bytes = 4;
        Write32(output, 0x46464952);
        Write32(output + 4, 36 + data_bytes);
        Write32(output + 8, 0x45564157);
        Write32(output + 12, 0x20746D66);
        Write32(output + 16, 16);
        Write16(output + 20, 1);
        Write16(output + 22, 1);
        Write32(output + 24, 48000);
        Write32(output + 28, 96000);
        Write16(output + 32, 2);
        Write16(output + 34, 16);
        Write32(output + 36, 0x61746164);
        Write32(output + 40, data_bytes);
        Write16(output + 44, 1000);
        Write16(output + 46, 2000);
        return 48;
    }

} /* namespace */

REGISTER_TEST(app, registre_terminal, aura::kernel::test::Phase::Userland, 400) {
    KTEST_EXPECT_GE(app::Count(), 1u);
    const app::Descriptor* terminal = app::Find(aura::kernel::lib::StringView{"terminal"});
    KTEST_ASSERT(terminal != nullptr);
    KTEST_EXPECT_EQ(aura::kernel::lib::StringView{terminal->name}, aura::kernel::lib::StringView{"Terminal"});
    KTEST_EXPECT(terminal->entry != nullptr);
    KTEST_EXPECT(app::Find(aura::kernel::lib::StringView{"absente"}) == nullptr);
}

REGISTER_TEST(app, registre_monitor, aura::kernel::test::Phase::Userland, 405) {
    KTEST_EXPECT_GE(app::Count(), 2u);
    const app::Descriptor* monitor = app::Find(aura::kernel::lib::StringView{"monitor"});
    KTEST_ASSERT(monitor != nullptr);
    KTEST_EXPECT_EQ(aura::kernel::lib::StringView{monitor->name},
                    aura::kernel::lib::StringView{"Moniteur systeme"});
    KTEST_EXPECT(monitor->entry != nullptr);
}

REGISTER_TEST(app, registre_parametres, aura::kernel::test::Phase::Userland, 409) {
    const app::Descriptor* settings = app::Find(aura::kernel::lib::StringView{"settings"});
    KTEST_ASSERT(settings != nullptr);
    KTEST_EXPECT_EQ(aura::kernel::lib::StringView{settings->name},
                    aura::kernel::lib::StringView{"Parametres"});
    KTEST_EXPECT(settings->entry != nullptr);
}

REGISTER_TEST(app, registre_explorateur, aura::kernel::test::Phase::Userland, 406) {
    const app::Descriptor* explorer = app::Find(aura::kernel::lib::StringView{"explorer"});
    KTEST_ASSERT(explorer != nullptr);
    KTEST_EXPECT_EQ(aura::kernel::lib::StringView{explorer->name},
                    aura::kernel::lib::StringView{"Explorateur"});
    KTEST_EXPECT(explorer->entry != nullptr);
}

REGISTER_TEST(app, registre_multimedia, aura::kernel::test::Phase::Userland, 407) {
    const app::Descriptor* media = app::Find(aura::kernel::lib::StringView{"media"});
    KTEST_ASSERT(media != nullptr);
    KTEST_EXPECT(media->entry != nullptr);
    const app::Descriptor* first = nullptr;
    std::size_t count = 0;
    first = app::CandidatesFor(aura::kernel::lib::StringView{"/tmp/photo.bmp"}, first, count);
    KTEST_ASSERT(first != nullptr);
    KTEST_EXPECT_EQ(aura::kernel::lib::StringView{first->id}, aura::kernel::lib::StringView{"media"});
}

REGISTER_TEST(app, registre_editeur_et_associations,
              aura::kernel::test::Phase::Userland, 408) {
    const app::Descriptor* editor = app::Find(aura::kernel::lib::StringView{"editor"});
    KTEST_ASSERT(editor != nullptr);
    KTEST_EXPECT(editor->entry != nullptr);
    KTEST_EXPECT(aura::kernel::lib::StringView{editor->extensions}.StartsWith(
        aura::kernel::lib::StringView{"txt"}));

    const app::Descriptor* first = nullptr;
    std::size_t count = 0;
    first = app::CandidatesFor(aura::kernel::lib::StringView{"/tmp/lettre.txt"}, first, count);
    KTEST_ASSERT(first != nullptr);
    KTEST_EXPECT_GE(count, 1u);
    KTEST_EXPECT_EQ(aura::kernel::lib::StringView{first->id}, aura::kernel::lib::StringView{"editor"});
    KTEST_EXPECT(app::CandidatesFor(aura::kernel::lib::StringView{"/tmp/image.xyz"}, first,
                                    count) == nullptr);
}

REGISTER_TEST(app, terminal_retour_ligne_et_copie, aura::kernel::test::Phase::Userland, 410) {
    alignas(ui::TerminalView) static unsigned char storage[sizeof(ui::TerminalView)]{};
    auto& terminal = *new (static_cast<void*>(storage)) ui::TerminalView();
    terminal.SetWrap(true);
    terminal.Write("une ligne tres longue ");
    terminal.Write("qui doit rester dans le modele logique");
    terminal.WriteLine("");
    KTEST_EXPECT(terminal.Wrap());
    KTEST_EXPECT_EQ(terminal.LineCount(), 2u);

    aura::kernel::lib::String copied;
    terminal.CopyText(copied);
    KTEST_EXPECT(copied.View().StartsWith(
        aura::kernel::lib::StringView{"une ligne tres longue "}));

    terminal.SetWrap(false);
    KTEST_EXPECT_FALSE(terminal.Wrap());
    terminal.ScrollBy(3);
    terminal.ScrollColumnsBy(2);
    terminal.ScrollToBottom();
    KTEST_EXPECT_EQ(terminal.ScrollOffset(), 0u);
}

REGISTER_TEST(app, terminal_barres_defilement, aura::kernel::test::Phase::Userland, 415) {
    alignas(ui::TerminalView) static unsigned char terminal_storage[
        sizeof(ui::TerminalView)]{};
    alignas(16) static std::uint32_t pixels[400 * 240]{};
    auto& terminal = *new (static_cast<void*>(terminal_storage)) ui::TerminalView();
    aura::gfx::Canvas canvas{pixels, 400, 240, 400};

    terminal.SetWrap(false);
    terminal.Arrange(aura::gfx::Rect<std::int32_t>{0, 0, 400, 240});
    for (int line = 0; line < 60; ++line) {
        terminal.WriteLine(aura::kernel::lib::StringView{"ligne de test numero 0000000000"});
    }
    terminal.Draw(canvas, ui::Theme::Dark());
    KTEST_EXPECT(terminal.HasVerticalScrollbar());

    terminal.ScrollBy(4);
    KTEST_EXPECT_GT(terminal.ScrollOffset(), 0u);
    terminal.ScrollToBottom();

    // Texte dynamique : une ligne bien plus large que l'ancienne limite de
    // 256 colonnes reste entiere.
    aura::kernel::lib::String long_line;
    for (std::size_t column = 0; column < 1500; ++column) long_line.PushBack('x');
    terminal.WriteLine(long_line.View());
    terminal.Draw(canvas, ui::Theme::Dark());
    KTEST_EXPECT(terminal.HasHorizontalScrollbar());
    KTEST_EXPECT_EQ(terminal.Line(terminal.LineCount() - 2).Size(), 1500u);
}

REGISTER_TEST(app, presse_papiers, aura::kernel::test::Phase::Userland, 420) {
    runtime::Clipboard& clipboard = runtime::Clipboard::Shared();
    clipboard.Clear();
    KTEST_EXPECT(clipboard.Empty());
    clipboard.Set(aura::kernel::lib::StringView{"bonjour AuraOS"});
    KTEST_EXPECT_EQ(clipboard.Get(), aura::kernel::lib::StringView{"bonjour AuraOS"});
    clipboard.Set(aura::kernel::lib::StringView{"texte remplace"});
    KTEST_EXPECT_EQ(clipboard.Get(), aura::kernel::lib::StringView{"texte remplace"});
    clipboard.Clear();
    KTEST_EXPECT(clipboard.Empty());
}

REGISTER_TEST(app, fermeture_retire_le_processus,
              aura::kernel::test::Phase::Userland, 425) {
    namespace proc = aura::kernel::proc;

    proc::Pid pid{};
    aura::kernel::lib::Text error;
    KTEST_ASSERT(app::Launch(aura::kernel::lib::StringView{"calculator"},
                             aura::kernel::lib::StringView{}, pid, error));
    KTEST_ASSERT(pid.IsValid());

    // Une fermeture de fenetre doit faire sortir le corps de l'application
    // normalement, afin que le processus passe a `Exited` pour le superviseur.
    proc::Message close;
    close.kind = proc::MessageKind::AppClose;
    KTEST_ASSERT(proc::Processes().Send(pid, close));

    const std::uint64_t start = HAL::Timer::UptimeMs();
    while (HAL::Timer::UptimeMs() - start < 2000) {
        const proc::Process* process = proc::Processes().Find(pid);
        if (process == nullptr || process->State() == proc::ProcessState::Exited) break;
        (void)aura::kernel::sched::Yield();
    }
    const proc::Process* process = proc::Processes().Find(pid);
    KTEST_EXPECT(process != nullptr);
    if (process != nullptr) {
        KTEST_EXPECT(process->State() == proc::ProcessState::Exited);
        KTEST_EXPECT_EQ(process->ExitCode(), 0);
    }

    // Puis l'emplacement est recycle et le PID disparait de la liste.
    while (proc::Processes().Find(pid) != nullptr &&
           HAL::Timer::UptimeMs() - start < 4000) {
        (void)proc::Processes().Reap();
        (void)aura::kernel::sched::Yield();
    }
    KTEST_EXPECT(proc::Processes().Find(pid) == nullptr);
    app::Release(pid);
}

REGISTER_TEST(app, multimedia_demarre_et_se_ferme,
              aura::kernel::test::Phase::Userland, 426) {
    namespace proc = aura::kernel::proc;
    std::uint8_t wav[64]{};
    const std::size_t size = MakeWav(wav);
    const char path[] = "/tmp/aura-audio-test.wav";
    const auto written = aura::kernel::sys::Invoke(
        aura::kernel::sys::Number::FileWrite,
        aura::kernel::sys::Args::Of(
            reinterpret_cast<std::uintptr_t>(path), sizeof(path) - 1, 0,
            reinterpret_cast<std::uintptr_t>(wav), size, 1));
    KTEST_ASSERT(written.IsOk());

    proc::Pid pid{};
    aura::kernel::lib::Text error;
    KTEST_ASSERT(app::Launch(aura::kernel::lib::StringView{"media"},
                             aura::kernel::lib::StringView{path}, pid, error));
    KTEST_ASSERT(pid.IsValid());

    // Laisser le constructeur du lecteur configurer le mélangeur et charger
    // l'image d'exemple, puis fermer proprement.
    const std::uint64_t start = HAL::Timer::UptimeMs();
    while (HAL::Timer::UptimeMs() - start < 1000) {
        (void)aura::kernel::sched::Yield();
    }
    proc::Message close;
    close.kind = proc::MessageKind::AppClose;
    KTEST_ASSERT(proc::Processes().Send(pid, close));
    while (HAL::Timer::UptimeMs() - start < 4000) {
        const proc::Process* process = proc::Processes().Find(pid);
        if (process == nullptr || process->State() == proc::ProcessState::Exited) break;
        (void)aura::kernel::sched::Yield();
    }
    const proc::Process* process = proc::Processes().Find(pid);
    KTEST_EXPECT(process != nullptr);
    if (process != nullptr) {
        KTEST_EXPECT(process->State() == proc::ProcessState::Exited);
        KTEST_EXPECT_EQ(process->ExitCode(), 0);
    }
    while (proc::Processes().Find(pid) != nullptr &&
           HAL::Timer::UptimeMs() - start < 6000) {
        (void)proc::Processes().Reap();
        (void)aura::kernel::sched::Yield();
    }
    KTEST_EXPECT(proc::Processes().Find(pid) == nullptr);
    app::Release(pid);
    (void)aura::kernel::sys::Invoke(
        aura::kernel::sys::Number::FileRemove,
        aura::kernel::sys::Args::Of(reinterpret_cast<std::uintptr_t>(path),
                                    sizeof(path) - 1));
}
