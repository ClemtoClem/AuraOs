/**
 * @file test_process.cpp
 * @brief Tests des processus et de la messagerie.
 */

#include "proc/process.hpp"

#include "hal/timer.hpp"
#include "memory/pma/arena.hpp"
#include "memory/pma/zone.hpp"
#include "memory/sync/atomic.hpp"
#include "memory/vmm/shared_memory.hpp"
#include "sched/runtime.hpp"
#include "sys/abi.hpp"
#include "test/framework.hpp"

namespace {

    aura::kernel::memory::Atomic<std::uint32_t> g_message{0};
    aura::kernel::proc::Pid g_receiver{};

    void ReceiverEntry(aura::kernel::proc::Process& process, void*) {
        while (!process.StopRequested()) {
            aura::kernel::proc::Message message;
            if (process.Box().TryReceive(message)) {
                g_message.Store(static_cast<std::uint32_t>(message.a));
                return;
            }
            (void)aura::kernel::sched::Yield();
        }
    }

    void SenderEntry(aura::kernel::proc::Process&, void*) {
        aura::kernel::proc::Message message;
        message.kind = aura::kernel::proc::MessageKind::Ping;
        message.a = 0xA17A;
        (void)aura::kernel::proc::Processes().Send(g_receiver, message);
    }

    void ImmediateEntry(aura::kernel::proc::Process&, void*) {}

    void StopRequestedEntry(aura::kernel::proc::Process& process, void*) {
        while (!process.StopRequested()) {
            (void)aura::kernel::sched::Yield();
        }
    }

    [[nodiscard]] bool IsListed(aura::kernel::proc::Pid pid) {
        for (std::size_t index = 0;
             index < aura::kernel::proc::ProcessManager::MAX_PROCESSES; ++index) {
            aura::kernel::sys::ProcessRecord record;
            const auto listed = aura::kernel::sys::Invoke(
                aura::kernel::sys::Number::ProcessList,
                aura::kernel::sys::Args::Of(
                    index, reinterpret_cast<std::uintptr_t>(&record)));
            if (!listed.IsOk() || listed.value == 0) break;
            if (record.pid == pid.Value()) return true;
        }
        return false;
    }

} /* namespace */

REGISTER_TEST(process, boite_aux_lettres, aura::kernel::test::Phase::Process, 10) {
    aura::kernel::proc::Mailbox mailbox;
    aura::kernel::proc::Message message;
    message.kind = aura::kernel::proc::MessageKind::Ping;
    message.a = 7;

    for (std::size_t index = 0; index < aura::kernel::proc::MAILBOX_CAPACITY; ++index) {
        KTEST_EXPECT(mailbox.Send(message));
    }
    KTEST_EXPECT_FALSE(mailbox.Send(message));
    KTEST_EXPECT_EQ(mailbox.Count(), aura::kernel::proc::MAILBOX_CAPACITY);

    aura::kernel::proc::Message received;
    KTEST_EXPECT(mailbox.TryReceive(received));
    KTEST_EXPECT_EQ(received.a, 7ull);
    KTEST_EXPECT_EQ(mailbox.Count(), aura::kernel::proc::MAILBOX_CAPACITY - 1);
    mailbox.Clear();
    KTEST_EXPECT_EQ(mailbox.Count(), 0u);
}

REGISTER_TEST(process, les_memoires_partagees_sont_descripteurs, aura::kernel::test::Phase::Process, 30) {
    auto& frames = aura::kernel::memory::PhysicalMemory();
    aura::kernel::memory::PhysicalMemoryArena arena{frames};
    auto memory = aura::kernel::memory::SharedMemory::Create(arena, 1);
    KTEST_ASSERT_TRUE(memory.IsOk());

    aura::kernel::proc::Process process;
    KTEST_EXPECT_TRUE(process.AttachShared("surface", *memory.Value()).IsOk());
    KTEST_EXPECT_EQ(process.SharedCount(), std::size_t{1});
    KTEST_EXPECT_EQ(process.FindShared("surface"), memory.Value().Get());

    const auto binding = process.SharedAt(0);
    KTEST_ASSERT_TRUE(binding.IsSome());
    KTEST_EXPECT_EQ(aura::kernel::lib::StringView{binding.Unwrap().name},
                    aura::kernel::lib::StringView{"surface"});

    // Un nom déjà attaché ne doit pas être écrasé en silence.
    KTEST_EXPECT_EQ(process.AttachShared("surface", *memory.Value()).Error(),
                    aura::kernel::memory::MemoryError::AlreadyMapped);
    KTEST_EXPECT_EQ(process.AttachShared("", *memory.Value()).Error(),
                    aura::kernel::memory::MemoryError::InvalidArgument);

    KTEST_EXPECT_TRUE(process.DetachShared("surface"));
    KTEST_EXPECT_EQ(process.SharedCount(), std::size_t{0});
    KTEST_EXPECT_TRUE(process.FindShared("surface") == nullptr);
    KTEST_EXPECT_FALSE(process.DetachShared("surface"));

    memory.Value().Reset();
}

REGISTER_TEST(process, cycle_de_vie_et_ipc, aura::kernel::test::Phase::Process, 20) {
    g_message.Store(0);
    aura::kernel::proc::Process* receiver = aura::kernel::proc::Processes().Start(
        "ktest-receiver", &ReceiverEntry, nullptr, aura::kernel::sched::PRIORITY_NORMAL);
    KTEST_ASSERT(receiver != nullptr);
    g_receiver = receiver->Id();

    aura::kernel::proc::Process* sender = aura::kernel::proc::Processes().Start(
        "ktest-sender", &SenderEntry, nullptr, aura::kernel::sched::PRIORITY_NORMAL);
    KTEST_ASSERT(sender != nullptr);

    const std::uint64_t start = HAL::Timer::UptimeMs();
    while (g_message.Load() == 0 && HAL::Timer::UptimeMs() - start < 2000) {
        (void)aura::kernel::sched::Yield();
    }
    KTEST_EXPECT_EQ(g_message.Load(), 0xA17Au);
    KTEST_EXPECT(aura::kernel::proc::Processes().Count() >= 2u);

    // Ne pas laisser un fil de test tourner apres la phase : il apparaitrait
    // dans le Moniteur systeme et consommerait un emplacement de processus.
    const aura::kernel::proc::Pid receiver_pid = receiver->Id();
    receiver->RequestStop();
    const std::uint64_t started = HAL::Timer::UptimeMs();
    while (aura::kernel::proc::Processes().Find(receiver_pid) != nullptr &&
           HAL::Timer::UptimeMs() - started < 2000) {
        (void)aura::kernel::proc::Processes().Reap();
        (void)aura::kernel::sched::Yield();
    }
    KTEST_EXPECT(aura::kernel::proc::Processes().Find(receiver_pid) == nullptr);
}

REGISTER_TEST(process, recyclage_des_processus_termines,
              aura::kernel::test::Phase::Process, 40) {
    using aura::kernel::proc::Processes;
    using aura::kernel::proc::Process;
    namespace sys = aura::kernel::sys;

    Process* process = Processes().Start(
        "ktest-reap", &ImmediateEntry, nullptr,
        aura::kernel::sched::PRIORITY_NORMAL);
    KTEST_ASSERT(process != nullptr);
    const aura::kernel::proc::Pid pid = process->Id();
    KTEST_ASSERT(pid.IsValid());

    // Attendre que le corps ait rendu la main, sans recycler tout de suite :
    // la liste doit déjà cesser de présenter un processus terminé.
    const std::uint64_t start = HAL::Timer::UptimeMs();
    while (process->State() != aura::kernel::proc::ProcessState::Exited &&
           HAL::Timer::UptimeMs() - start < 2000) {
        (void)aura::kernel::sched::Yield();
    }
    KTEST_EXPECT(process->State() == aura::kernel::proc::ProcessState::Exited);
    KTEST_EXPECT_FALSE(IsListed(pid));

    // Le fil a basculé ailleurs en appelant Exit : l'emplacement peut être
    // repris, et doit disparaître de la table.
    const std::uint64_t reap_start = HAL::Timer::UptimeMs();
    while (Processes().Find(pid) != nullptr &&
           HAL::Timer::UptimeMs() - reap_start < 2000) {
        (void)Processes().Reap();
        (void)aura::kernel::sched::Yield();
    }
    KTEST_EXPECT(Processes().Find(pid) == nullptr);

    // La table reste utilisable après le recyclage.
    Process* replacement = Processes().Start(
        "ktest-replacement", &ImmediateEntry, nullptr,
        aura::kernel::sched::PRIORITY_NORMAL);
    KTEST_ASSERT(replacement != nullptr);
    KTEST_EXPECT(replacement->Id() != pid);
    (void)Processes().Reap();
}

REGISTER_TEST(process, arret_cooperatif_d_un_processus,
              aura::kernel::test::Phase::Process, 50) {
    using aura::kernel::proc::Processes;
    namespace sys = aura::kernel::sys;

    // Bornes de l'appel système : ni le processus nul, ni init.
    KTEST_EXPECT_EQ(sys::Invoke(sys::Number::ProcessStop, sys::Args::Of(0)).error,
                    sys::Error::InvalidArgument);
    KTEST_EXPECT_EQ(sys::Invoke(sys::Number::ProcessStop, sys::Args::Of(1)).error,
                    sys::Error::NotSupported);
    KTEST_EXPECT_EQ(sys::Invoke(sys::Number::ProcessStop, sys::Args::Of(999999)).error,
                    sys::Error::NotFound);

    auto* process = Processes().Start(
        "ktest-stop", &StopRequestedEntry, nullptr,
        aura::kernel::sched::PRIORITY_NORMAL);
    KTEST_ASSERT(process != nullptr);
    const aura::kernel::proc::Pid pid = process->Id();
    KTEST_ASSERT(sys::Invoke(
                     sys::Number::ProcessStop, sys::Args::Of(pid.Value()))
                     .IsOk());

    const std::uint64_t start = HAL::Timer::UptimeMs();
    while (Processes().Find(pid) != nullptr &&
           HAL::Timer::UptimeMs() - start < 2000) {
        (void)Processes().Reap();
        (void)aura::kernel::sched::Yield();
    }
    KTEST_EXPECT(Processes().Find(pid) == nullptr);
}
