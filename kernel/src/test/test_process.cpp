/**
 * @file test_process.cpp
 * @brief Tests des processus et de la messagerie.
 */

#include "proc/process.hpp"

#include "hal/timer.hpp"
#include "memory/sync/atomic.hpp"
#include "sched/runtime.hpp"
#include "test/framework.hpp"

namespace {

    kernel::memory::Atomic<std::uint32_t> g_message{0};
    kernel::proc::Pid g_receiver{};

    void ReceiverEntry(kernel::proc::Process& process, void*) {
        while (!process.StopRequested()) {
            kernel::proc::Message message;
            if (process.Box().TryReceive(message)) {
                g_message.Store(message.a);
                return;
            }
            (void)kernel::sched::Yield();
        }
    }

    void SenderEntry(kernel::proc::Process&, void*) {
        kernel::proc::Message message;
        message.kind = kernel::proc::MessageKind::Ping;
        message.a = 0xA17A;
        (void)kernel::proc::Processes().Send(g_receiver, message);
    }

} /* namespace */

REGISTER_TEST(process, boite_aux_lettres, kernel::test::Phase::Process, 10) {
    kernel::proc::Mailbox mailbox;
    kernel::proc::Message message;
    message.kind = kernel::proc::MessageKind::Ping;
    message.a = 7;

    for (std::size_t index = 0; index < kernel::proc::MAILBOX_CAPACITY; ++index) {
        KTEST_EXPECT(mailbox.Send(message));
    }
    KTEST_EXPECT_FALSE(mailbox.Send(message));
    KTEST_EXPECT_EQ(mailbox.Count(), kernel::proc::MAILBOX_CAPACITY);

    kernel::proc::Message received;
    KTEST_EXPECT(mailbox.TryReceive(received));
    KTEST_EXPECT_EQ(received.a, 7ull);
    KTEST_EXPECT_EQ(mailbox.Count(), kernel::proc::MAILBOX_CAPACITY - 1);
    mailbox.Clear();
    KTEST_EXPECT_EQ(mailbox.Count(), 0u);
}

REGISTER_TEST(process, cycle_de_vie_et_ipc, kernel::test::Phase::Process, 20) {
    g_message.Store(0);
    kernel::proc::Process* receiver = kernel::proc::Processes().Start(
        "ktest-receiver", &ReceiverEntry, nullptr, kernel::sched::PRIORITY_NORMAL);
    KTEST_ASSERT(receiver != nullptr);
    g_receiver = receiver->Id();

    kernel::proc::Process* sender = kernel::proc::Processes().Start(
        "ktest-sender", &SenderEntry, nullptr, kernel::sched::PRIORITY_NORMAL);
    KTEST_ASSERT(sender != nullptr);

    const std::uint64_t start = HAL::Timer::UptimeMs();
    while (g_message.Load() == 0 && HAL::Timer::UptimeMs() - start < 2000) {
        (void)kernel::sched::Yield();
    }
    KTEST_EXPECT_EQ(g_message.Load(), 0xA17Au);
    KTEST_EXPECT(kernel::proc::Processes().Count() >= 2u);
}
