/**
 * @file test_input.cpp
 * @brief Tests de la file d'evenements d'entree.
 */

#include "input/queue.hpp"

#include "test/framework.hpp"

REGISTER_TEST(input, file_bornee, kernel::test::Phase::Sync, 500) {
    kernel::input::EventQueue queue;
    KTEST_EXPECT_EQ(queue.Count(), 0u);

    kernel::input::Event event =
        kernel::input::Event::KeyEvent(static_cast<std::uint16_t>('a'), true, {});
    for (std::size_t index = 0; index < kernel::input::EVENT_CAPACITY; ++index) {
        KTEST_EXPECT(queue.Push(event));
    }
    KTEST_EXPECT_EQ(queue.Count(), kernel::input::EVENT_CAPACITY);
    KTEST_EXPECT_FALSE(queue.Push(event));
    KTEST_EXPECT_EQ(queue.Dropped(), 1u);

    kernel::input::Event received;
    KTEST_EXPECT(queue.Pop(received));
    KTEST_EXPECT_EQ(received.code, static_cast<std::uint16_t>('a'));
    KTEST_EXPECT_EQ(received.type, kernel::input::EventType::Key);
    KTEST_EXPECT_EQ(queue.Count(), kernel::input::EVENT_CAPACITY - 1);
}

REGISTER_TEST(input, souris_et_modificateurs, kernel::test::Phase::Sync, 510) {
    kernel::input::Modifiers modifiers;
    modifiers.shift = true;
    modifiers.control = true;
    const auto event = kernel::input::Event::MouseEvent(120, 80, 3, -1, modifiers);
    KTEST_EXPECT_EQ(event.type, kernel::input::EventType::Mouse);
    KTEST_EXPECT_EQ(event.x, 120);
    KTEST_EXPECT_EQ(event.y, 80);
    KTEST_EXPECT_EQ(event.buttons, 3u);
    KTEST_EXPECT(event.modifiers.shift);
    KTEST_EXPECT(event.modifiers.control);
}
