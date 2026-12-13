/**
 * @file test_input.cpp
 * @brief Tests de la file d'evenements bruts publiee par les pilotes.
 *
 * Le noyau ne transporte que des enregistrements bruts ; leur interpretation
 * (modificateurs, disposition, curseur) est testee cote userland.
 */

#include "input/queue.hpp"
#include "test/framework.hpp"

REGISTER_TEST(input, file_bornee, aura::kernel::test::Phase::Sync, 500) {
    aura::kernel::input::EventQueue queue;
    KTEST_EXPECT_EQ(queue.Count(), 0u);

    const auto event = aura::kernel::input::RawEvent::Key(aura::kernel::input::Scancode::A, true);
    for (std::size_t index = 0; index < aura::kernel::input::EVENT_CAPACITY; ++index) {
        KTEST_EXPECT(queue.Push(event));
    }
    KTEST_EXPECT_EQ(queue.Count(), aura::kernel::input::EVENT_CAPACITY);
    KTEST_EXPECT_FALSE(queue.Push(event));
    KTEST_EXPECT_EQ(queue.Dropped(), 1u);

    aura::kernel::input::RawEvent received;
    KTEST_EXPECT(queue.Pop(received));
    KTEST_EXPECT(received.kind == aura::kernel::input::RawKind::Key);
    KTEST_EXPECT_EQ(received.scancode, aura::kernel::input::Scancode::A);
    KTEST_EXPECT(received.pressed);
    KTEST_EXPECT_EQ(queue.Count(), aura::kernel::input::EVENT_CAPACITY - 1);
}

REGISTER_TEST(input, paquet_pointeur, aura::kernel::test::Phase::Sync, 510) {
    aura::kernel::input::EventQueue queue;
    const auto pointer = aura::kernel::input::RawEvent::Pointer(
        3, -2, 1, aura::kernel::input::POINTER_LEFT | aura::kernel::input::POINTER_MIDDLE);
    KTEST_EXPECT(queue.Push(pointer));

    aura::kernel::input::RawEvent received;
    KTEST_ASSERT(queue.Pop(received));
    KTEST_EXPECT(received.kind == aura::kernel::input::RawKind::Pointer);
    KTEST_EXPECT_EQ(received.dx, 3);
    KTEST_EXPECT_EQ(received.dy, -2);
    KTEST_EXPECT_EQ(received.wheel, 1);
    KTEST_EXPECT_EQ(received.buttons, 5u);
    KTEST_EXPECT_FALSE(queue.Pop(received));
}
