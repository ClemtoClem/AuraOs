/**
 * @file test_keyboard.cpp
 * @brief Tests de la disposition AZERTY et de la conversion Unicode.
 */

#include "lib/text.hpp"
#include "input/keyboard_layout.hpp"
#include "input/manager.hpp"

#include "lib/string.hpp"
#include "test/framework.hpp"

namespace {

using aura::input::KeyboardLayout;
using aura::input::Layout;
using aura::input::Modifiers;
using aura::input::Scancode;
using aura::ui::Key;

[[nodiscard]] Modifiers Shifted() {
    Modifiers modifiers;
    modifiers.shift = true;
    return modifiers;
}

} /* namespace */

REGISTER_TEST(keyboard, azerty_et_majuscules, aura::kernel::test::Phase::Userland, 700) {
    KeyboardLayout layout;
    layout.SetLayout(Layout::Azerty);

    const auto q = layout.OnKeyDown(Scancode::Q, {});
    KTEST_EXPECT_EQ(q.key, Key::A);
    KTEST_EXPECT_TRUE(q.has_text);
    KTEST_EXPECT_EQ(q.codepoint, 'a');

    const auto a = layout.OnKeyDown(Scancode::A, {});
    KTEST_EXPECT_EQ(a.key, Key::Q);
    KTEST_EXPECT_EQ(a.codepoint, 'q');

    const auto upper = layout.OnKeyDown(Scancode::Q, Shifted());
    KTEST_EXPECT_EQ(upper.codepoint, 'A');

    Modifiers caps;
    caps.caps_lock = true;
    const auto caps_result = layout.OnKeyDown(Scancode::Q, caps);
    KTEST_EXPECT_EQ(caps_result.codepoint, 'A');

    const auto comma = layout.OnKeyDown(Scancode::M, {});
    KTEST_EXPECT_EQ(comma.codepoint, ',');
    const auto question = layout.OnKeyDown(Scancode::M, Shifted());
    KTEST_EXPECT_EQ(question.codepoint, '?');
}

REGISTER_TEST(keyboard, symboles_et_altgr, aura::kernel::test::Phase::Userland, 701) {
    KeyboardLayout layout;
    layout.SetLayout(Layout::Azerty);

    const auto one = layout.OnKeyDown(Scancode::Num1, {});
    KTEST_EXPECT_EQ(one.codepoint, '&');

    const auto one_shift = layout.OnKeyDown(Scancode::Num1, Shifted());
    KTEST_EXPECT_EQ(one_shift.codepoint, '1');

    Modifiers altgr;
    altgr.altgr = true;
    const auto euro = layout.OnKeyDown(Scancode::E, altgr);
    KTEST_EXPECT_EQ(euro.codepoint, 0x20ACu);

    const auto copyright = layout.OnKeyDown(Scancode::C, altgr);
    KTEST_EXPECT_EQ(copyright.codepoint, 0x00A9u);
}

REGISTER_TEST(keyboard, touches_mortes, aura::kernel::test::Phase::Userland, 702) {
    KeyboardLayout layout;
    layout.SetLayout(Layout::Azerty);

    const auto dead = layout.OnKeyDown(Scancode::LeftBracket, {});
    KTEST_EXPECT_TRUE(dead.dead);
    KTEST_EXPECT_FALSE(dead.has_text);

    const auto composed = layout.OnKeyDown(Scancode::E, {});
    KTEST_EXPECT_TRUE(composed.has_text);
    KTEST_EXPECT_EQ(composed.codepoint, 0x00EAu); // ê

    const auto diaeresis = layout.OnKeyDown(Scancode::LeftBracket, Shifted());
    KTEST_EXPECT_TRUE(diaeresis.dead);
    const auto composed_u = layout.OnKeyDown(Scancode::U, {});
    KTEST_EXPECT_EQ(composed_u.codepoint, 0x00FCu); // ü
}

REGISTER_TEST(keyboard, pave_numerique_et_alt_unicode, aura::kernel::test::Phase::Userland, 703) {
    KeyboardLayout layout;
    layout.SetLayout(Layout::Azerty);

    Modifiers num_lock;
    num_lock.num_lock = true;
    const auto one = layout.OnKeyDown(Scancode::KP_1, num_lock);
    KTEST_EXPECT_TRUE(one.has_text);
    KTEST_EXPECT_EQ(one.codepoint, '1');

    Modifiers no_num;
    const auto navigation = layout.OnKeyDown(Scancode::KP_1, no_num);
    KTEST_EXPECT_FALSE(navigation.has_text);
    KTEST_EXPECT_EQ(navigation.key, Key::End);
    const auto up = layout.OnKeyDown(Scancode::KP_8, no_num);
    KTEST_EXPECT_EQ(up.key, Key::Up);

    // Alt + 6 + 5, puis relâchement d'Alt : point de code 65 = 'A'.
    Modifiers alt;
    alt.alt = true;
    (void)layout.OnKeyDown(Scancode::KP_6, alt);
    (void)layout.OnKeyDown(Scancode::KP_5, alt);
    const auto released = layout.OnKeyUp(Scancode::LeftAlt, {});
    KTEST_EXPECT_TRUE(released.has_text);
    KTEST_EXPECT_EQ(released.codepoint, 'A');
}

REGISTER_TEST(keyboard, qwerty_et_noms, aura::kernel::test::Phase::Userland, 704) {
    KeyboardLayout layout;
    layout.SetLayout(Layout::Qwerty);

    const auto q = layout.OnKeyDown(Scancode::Q, {});
    KTEST_EXPECT_EQ(q.key, Key::Q);
    KTEST_EXPECT_EQ(q.codepoint, 'q');

    KTEST_EXPECT_EQ(q.key, Key::Q);
    KTEST_EXPECT_TRUE(aura::kernel::lib::StringView{
                          aura::input::Describe(Scancode::Q)} ==
                      aura::kernel::lib::StringView{"Q"});

    aura::kernel::lib::BasicText<16> text;
    text.AppendCodepoint(0x20AC);
    KTEST_EXPECT_EQ(text.Size(), std::size_t{3});
    KTEST_EXPECT_EQ(static_cast<unsigned char>(text[0]), 0xE2u);
}

REGISTER_TEST(keyboard, gestionnaire_texte_et_raccourcis, aura::kernel::test::Phase::Userland, 706) {
    aura::input::Manager manager;
    manager.SetLayout(Layout::Azerty);

    // Une lettre produit une touche logique et du texte.
    auto batch = manager.Translate(aura::kernel::input::RawEvent::Key(Scancode::Q, true));
    KTEST_ASSERT_EQ(batch.count, 2u);
    KTEST_EXPECT(batch.events[0].type == aura::ui::EventType::KeyDown);
    KTEST_EXPECT_EQ(batch.events[0].key, static_cast<std::uint32_t>(Key::A));
    KTEST_EXPECT_EQ(batch.events[0].codepoint, static_cast<std::uint32_t>('a'));
    KTEST_EXPECT(batch.events[1].type == aura::ui::EventType::Text);

    // La meme touche maintenue est une repetition.
    batch = manager.Translate(aura::kernel::input::RawEvent::Key(Scancode::Q, true));
    KTEST_EXPECT(batch.events[0].repeat);
    (void)manager.Translate(aura::kernel::input::RawEvent::Key(Scancode::Q, false));

    // Ctrl tenu : raccourci, sans texte.
    (void)manager.Translate(aura::kernel::input::RawEvent::Key(Scancode::LeftCtrl, true));
    batch = manager.Translate(aura::kernel::input::RawEvent::Key(Scancode::C, true));
    KTEST_ASSERT_EQ(batch.count, 1u);
    KTEST_EXPECT(batch.events[0].control);
    (void)manager.Translate(aura::kernel::input::RawEvent::Key(Scancode::LeftCtrl, false));
    KTEST_EXPECT_FALSE(manager.CurrentModifiers().control);

    // Super est suivi et remonte dans les evenements.
    batch = manager.Translate(aura::kernel::input::RawEvent::Key(Scancode::LeftGui, true));
    KTEST_EXPECT(batch.events[0].gui);
    KTEST_EXPECT_EQ(batch.events[0].key, static_cast<std::uint32_t>(Key::LeftGui));
}

REGISTER_TEST(keyboard, gestionnaire_pointeur, aura::kernel::test::Phase::Userland, 707) {
    aura::input::Manager manager;
    manager.SetBounds(320, 200);

    // Le curseur reste dans l'ecran logique, quelle que soit l'amplitude.
    auto batch = manager.Translate(aura::kernel::input::RawEvent::Pointer(-5000, -5000, 0, 0));
    KTEST_ASSERT_EQ(batch.count, 1u);
    KTEST_EXPECT_EQ(manager.Cursor().x, 0);
    KTEST_EXPECT_EQ(manager.Cursor().y, 0);
    batch = manager.Translate(aura::kernel::input::RawEvent::Pointer(5000, 5000, 0, 0));
    KTEST_EXPECT_EQ(manager.Cursor().x, 319);
    KTEST_EXPECT_EQ(manager.Cursor().y, 199);

    // Deux boutons changent dans le meme paquet : deux transitions ordonnees.
    batch = manager.Translate(aura::kernel::input::RawEvent::Pointer(
        0, 0, 0, aura::kernel::input::POINTER_LEFT | aura::kernel::input::POINTER_RIGHT));
    KTEST_ASSERT_EQ(batch.count, 2u);
    KTEST_EXPECT(batch.events[0].type == aura::ui::EventType::MouseDown);
    KTEST_EXPECT_EQ(batch.events[0].buttons, 1u);
    KTEST_EXPECT_EQ(batch.events[1].buttons, 3u);

    batch = manager.Translate(aura::kernel::input::RawEvent::Pointer(0, 0, -1, 0));
    KTEST_ASSERT_EQ(batch.count, 3u);
    KTEST_EXPECT(batch.events[0].type == aura::ui::EventType::MouseUp);
    KTEST_EXPECT(batch.events[2].type == aura::ui::EventType::Wheel);
    KTEST_EXPECT_EQ(batch.events[2].wheel, -1);

    // Un changement de resolution conserve la position relative.
    manager.SetBounds(640, 400);
    KTEST_EXPECT_EQ(manager.Cursor().x, 638);
}
