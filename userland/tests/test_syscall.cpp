/**
 * @file test_syscall.cpp
 * @brief Tests de la frontiere userland -> noyau.
 */

#include "lib/text.hpp"
#include "gfx/framebuffer.hpp"
#include "hal/display.hpp"
#include "kernel/memory.hpp"
#include "sys/abi.hpp"

#include "test/framework.hpp"

namespace {

    using namespace aura::kernel::sys;

    [[nodiscard]] Result InvokePath(Number number, aura::kernel::lib::StringView path,
                                    std::uint64_t a2 = 0, std::uint64_t a3 = 0,
                                    std::uint64_t a4 = 0, std::uint64_t a5 = 0) {
        return Invoke(number, Args::Of(reinterpret_cast<std::uintptr_t>(path.Data()),
                                       path.Size(), a2, a3, a4, a5));
    }

} /* namespace */

REGISTER_TEST(syscall, version_et_temps, aura::kernel::test::Phase::Userland, 200) {
    const Result version = Invoke(Number::Version, Args{});
    KTEST_EXPECT(version.IsOk());
    KTEST_EXPECT_EQ(version.value, 0x0001);

    const Result uptime = UptimeMs();
    KTEST_EXPECT(uptime.IsOk());
    KTEST_EXPECT_GE(uptime.value, 0);
}

REGISTER_TEST(syscall, fichiers_aller_retour, aura::kernel::test::Phase::Userland, 210) {
    const aura::kernel::lib::StringView directory{"/tmp"};
    KTEST_EXPECT(InvokePath(Number::DirectoryCreate, directory).IsOk());

    const aura::kernel::lib::StringView path{"/tmp/aura-selftest.txt"};
    const char content[] = "bonjour depuis le userland";
    const Result written = Invoke(
        Number::FileWrite,
        Args::Of(reinterpret_cast<std::uintptr_t>(path.Data()), path.Size(), 0,
                 reinterpret_cast<std::uintptr_t>(content), sizeof(content) - 1, 1));
    KTEST_ASSERT(written.IsOk());
    KTEST_EXPECT_EQ(written.value, static_cast<std::int64_t>(sizeof(content) - 1));

    aura::kernel::sys::FileStat stat;
    const Result stated = Invoke(
        Number::FileStat,
        Args::Of(reinterpret_cast<std::uintptr_t>(path.Data()), path.Size(),
                 reinterpret_cast<std::uintptr_t>(&stat)));
    KTEST_ASSERT(stated.IsOk());
    KTEST_EXPECT_EQ(stat.size, sizeof(content) - 1);

    char buffer[64]{};
    const Result read = Invoke(
        Number::FileRead,
        Args::Of(reinterpret_cast<std::uintptr_t>(path.Data()), path.Size(), 0,
                 reinterpret_cast<std::uintptr_t>(buffer), sizeof(buffer) - 1));
    KTEST_ASSERT(read.IsOk());
    KTEST_EXPECT_EQ(read.value, static_cast<std::int64_t>(sizeof(content) - 1));
    const aura::kernel::lib::StringView read_view{buffer, static_cast<std::size_t>(read.value)};
    const aura::kernel::lib::StringView expected{content};
    KTEST_EXPECT(read_view == expected);

    aura::kernel::sys::DirectoryRecord entry;
    const Result listed = Invoke(
        Number::DirectoryList,
        Args::Of(reinterpret_cast<std::uintptr_t>(directory.Data()), directory.Size(),
                 0, reinterpret_cast<std::uintptr_t>(&entry)));
    KTEST_ASSERT(listed.IsOk());
    KTEST_EXPECT_EQ(listed.value, 1);
    const aura::kernel::lib::StringView entry_name{entry.name};
    const aura::kernel::lib::StringView expected_name{"aura-selftest.txt"};
    KTEST_EXPECT(entry_name == expected_name);

    KTEST_EXPECT(InvokePath(Number::FileRemove, path).IsOk());
    const Result missing = Invoke(
        Number::FileStat,
        Args::Of(reinterpret_cast<std::uintptr_t>(path.Data()), path.Size(),
                 reinterpret_cast<std::uintptr_t>(&stat)));
    KTEST_EXPECT(missing.IsError());
}

REGISTER_TEST(syscall, audio_pcm, aura::kernel::test::Phase::Userland, 225) {
    aura::kernel::sys::AudioInfo info;
    KTEST_ASSERT(aura::kernel::sys::Audio(info).IsOk());
    if (info.ready == 0) {
        KTEST_EXPECT_TRUE(aura::kernel::sys::AudioPlay(nullptr, 0).IsError());
        return;
    }

    KTEST_EXPECT_EQ(info.sample_rate, 48000u);
    KTEST_EXPECT_EQ(info.channels, 2u);
    KTEST_EXPECT_EQ(info.bits, 16u);
    KTEST_EXPECT_EQ(info.volume, 100u);

    static std::int16_t silence[1024 * 2]{};
    KTEST_EXPECT_TRUE(aura::kernel::sys::AudioPlay(silence, 1024).IsOk());
    const auto volume = aura::kernel::sys::AudioSetVolume(50);
    if (volume.IsOk()) {
        KTEST_EXPECT_EQ(aura::kernel::sys::AudioGetVolume().value, 50);
        KTEST_EXPECT_TRUE(aura::kernel::sys::AudioSetVolume(100).IsOk());
    } else {
        KTEST_EXPECT(volume.error == aura::kernel::sys::Error::NotSupported);
    }
    KTEST_EXPECT_TRUE(aura::kernel::sys::AudioStop().IsOk());
}

REGISTER_TEST(syscall, changement_de_mode, aura::kernel::test::Phase::Userland, 220) {
    aura::kernel::gfx::DisplayInfo original;
    if (!aura::kernel::sys::Display(original).IsOk()) {
        // Machine sans framebuffer : le mode est naturellement indisponible.
        KTEST_EXPECT_TRUE(aura::kernel::sys::DisplaySetMode(800, 600).IsError());
        return;
    }

    // Mode programmable : registres VBE, ou controleur adopte (virtio-gpu),
    // qui change de definition sur toutes les architectures.
    if (!HAL::Display::IsSupported() && !aura::kernel::gfx::Screen().HasBackend()) {
        KTEST_EXPECT_TRUE(aura::kernel::sys::DisplaySetMode(800, 600).IsError());
        return;
    }

    KTEST_EXPECT_TRUE(aura::kernel::sys::DisplaySetMode(1024, 768).IsOk());
    aura::kernel::gfx::DisplayInfo changed;
    KTEST_ASSERT(aura::kernel::sys::Display(changed).IsOk());
    KTEST_EXPECT_EQ(changed.width, 1024u);
    KTEST_EXPECT_EQ(changed.height, 768u);

    KTEST_EXPECT_TRUE(
        aura::kernel::sys::DisplaySetMode(original.width, original.height, original.bpp).IsOk());
    aura::kernel::gfx::DisplayInfo restored;
    KTEST_ASSERT(aura::kernel::sys::Display(restored).IsOk());
    KTEST_EXPECT_EQ(restored.width, original.width);
    KTEST_EXPECT_EQ(restored.height, original.height);
}

REGISTER_TEST(syscall, statistiques_cpu, aura::kernel::test::Phase::Userland, 215) {
    aura::kernel::sys::CpuStats before;
    KTEST_ASSERT(CpuInformation(before).IsOk());
    KTEST_EXPECT_GE(before.count, 1u);
    KTEST_EXPECT_GE(before.online, 1u);
    KTEST_EXPECT_LE(before.count, static_cast<std::uint32_t>(aura::kernel::sys::MAX_CPU_RECORDS));

    std::uint64_t interrupts_before = 0;
    std::uint64_t switches_before = 0;
    for (std::uint32_t index = 0; index < before.count; ++index) {
        interrupts_before += before.interrupts[index];
        switches_before += before.switches[index];
    }

    KTEST_ASSERT(Sleep(30).IsOk());

    aura::kernel::sys::CpuStats after;
    KTEST_ASSERT(CpuInformation(after).IsOk());
    KTEST_EXPECT_EQ(after.count, before.count);
    std::uint64_t interrupts_after = 0;
    std::uint64_t switches_after = 0;
    for (std::uint32_t index = 0; index < after.count; ++index) {
        interrupts_after += after.interrupts[index];
        switches_after += after.switches[index];
    }
    KTEST_EXPECT_GT(interrupts_after, interrupts_before);
    KTEST_EXPECT_GE(switches_after, switches_before);
}

REGISTER_TEST(syscall, arguments_invalides, aura::kernel::test::Phase::Userland, 220) {
    KTEST_EXPECT(Invoke(static_cast<Number>(0), Args{}).IsError());
    KTEST_EXPECT(Invoke(static_cast<Number>(9999), Args{}).IsError());
    KTEST_EXPECT(Invoke(Number::Log, Args{}).IsError());
    KTEST_EXPECT(Invoke(Number::MemoryInfo, Args{}).IsError());
}

REGISTER_TEST(syscall, memoire, aura::kernel::test::Phase::Userland, 230) {
    MemoryInfo info;
    const Result status = Memory(info);
    KTEST_ASSERT(status.IsOk());
    KTEST_EXPECT_GT(info.total_pages, 0u);
    KTEST_EXPECT_LE(info.free_pages, info.total_pages);
}

REGISTER_TEST(syscall, grande_allocation, aura::kernel::test::Phase::Userland, 240) {
    // La composition alloue pres de deux mebioctets d'un seul tenant : ce test
    // isole le chemin des grandes allocations du reste du compositeur.
    auto* memory = static_cast<std::uint8_t*>(malloc(1920 * 1024));
    KTEST_ASSERT(memory != nullptr);
    for (std::size_t index = 0; index < 1920 * 1024; index += 4096) {
        memory[index] = static_cast<std::uint8_t>(index & 0xFF);
    }
    for (std::size_t index = 0; index < 1920 * 1024; index += 4096) {
        KTEST_EXPECT_EQ(memory[index], static_cast<std::uint8_t>(index & 0xFF));
    }
    free(memory);
}
