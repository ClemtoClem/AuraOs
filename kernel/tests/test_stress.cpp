/**
 * @brief Banc d'essai : charge reproductible sur les sous-systèmes critiques.
 *
 * Ces tests ne vérifient pas seulement un résultat : ils mesurent un débit et
 * vérifient que la charge rend **exactement** ce qu'elle a pris. Une fuite de
 * trames, une fuite de slabs ou un fil non récupéré apparaît donc comme un
 * écart de compteur, pas comme une impression de lenteur.
 *
 * Les volumes sont volontairement modestes : le banc doit tourner sous QEMU en
 * quelques centaines de millisecondes et sur les trois architectures. Les
 * chiffres sont affichés dans le journal pour être comparés d'une exécution à
 * l'autre.
 */

#include <cstddef>
#include <cstdint>

#include "arch/current_paging.hpp"
#include "cpu/topology.hpp"
#include "hal/timer.hpp"
#include "kernel/console.hpp"
#include "kernel/memory.hpp"
#include "memory/heap/kernel_heap.hpp"
#include "memory/pma/arena.hpp"
#include "memory/pma/zone.hpp"
#include "memory/vmm/address_space.hpp"
#include "memory/vmm/shared_memory.hpp"
#include "sched/runtime.hpp"
#include "test/framework.hpp"

namespace {

    using aura::kernel::memory::MemoryBacking;
    using aura::kernel::memory::PhysicalPage;
    using aura::kernel::memory::VirtualAddress;
    using aura::kernel::memory::VirtualRange;
    using aura::kernel::memory::VmaFlag;

    namespace Page = aura::kernel::memory::Page;

    /// Générateur déterministe : une campagne doit pouvoir être rejouée.
    std::uint64_t Next(std::uint64_t& state) {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        return state;
    }

    std::uint64_t ElapsedNs(std::uint64_t start) {
        return HAL::Timer::Nanoseconds() - start;
    }

    void Report(const char* name, std::uint64_t operations, std::uint64_t nanoseconds) {
        const std::uint64_t per_second =
            nanoseconds != 0 ? (operations * 1'000'000'000ull) / nanoseconds : 0;
        aura::kernel::Console::Printf(
            "[BENCH] %-18s %8lu ops  %8lu us  %10lu ops/s\n", name,
            static_cast<unsigned long>(operations),
            static_cast<unsigned long>(nanoseconds / 1000),
            static_cast<unsigned long>(per_second));
    }

    class SansPreemption {
    public:
        SansPreemption() { aura::kernel::Topology().Current().DisablePreemption(); }
        ~SansPreemption() { (void)aura::kernel::Topology().Current().EnablePreemption(); }

        SansPreemption(const SansPreemption&)            = delete;
        SansPreemption& operator=(const SansPreemption&) = delete;
    };

    aura::kernel::memory::Atomic<std::uint64_t> g_stress_threads{0};

    void StressThread(void*) {
        for (std::uint64_t turn = 0; turn < 40; ++turn) {
            g_stress_threads.FetchAdd(1, aura::kernel::memory::MemoryOrder::Relaxed);
            (void)aura::kernel::sched::Yield();
        }
        aura::kernel::sched::Exit();
    }

} /* namespace */

// ============================================================================
// ALLOCATEUR PHYSIQUE
// ============================================================================

REGISTER_TEST(stress, pma_churn, aura::kernel::test::Phase::Stress, 10) {
    auto& frames = aura::kernel::memory::PhysicalMemory();
    const std::uint64_t baseline = frames.FreePageCount();

    constexpr std::size_t BLOCKS = 128;
    PhysicalPage   pages[BLOCKS]{};
    std::uint8_t   orders[BLOCKS]{};
    bool           freed[BLOCKS]{};
    std::size_t    count = 0;
    bool           ok    = true;
    std::uint64_t  seed  = 0x5EED'1234'ABCDull;
    std::uint64_t  ops   = 0;

    const std::uint64_t start = HAL::Timer::Nanoseconds();

    for (std::size_t index = 0; index < BLOCKS; ++index) {
        const auto order = static_cast<aura::kernel::memory::Order>(Next(seed) % 5);
        const auto page  = frames.AllocateOrder(order);
        if (page.IsError()) {
            ok = false;
            break;
        }
        pages[count]  = page.Value();
        orders[count] = static_cast<std::uint8_t>(order);
        ++count;
        ++ops;
    }

    // Libération dans un ordre différent de l'allocation : les compagnons
    // doivent fusionner même lorsque les voisins reviennent séparément.
    for (std::size_t step = 0; step < count; ++step) {
        std::size_t index = static_cast<std::size_t>(Next(seed) % count);
        while (freed[index]) {
            index = (index + 1) % count;
        }
        frames.FreeOrder(pages[index],
                         static_cast<aura::kernel::memory::Order>(orders[index]));
        freed[index] = true;
        ++ops;
    }

    const std::uint64_t elapsed = ElapsedNs(start);
    Report("pma-churn", ops, elapsed);

    KTEST_EXPECT_TRUE(ok);
    KTEST_EXPECT_EQ(frames.FreePageCount(), baseline);
}

// ============================================================================
// TAS DU NOYAU
// ============================================================================

REGISTER_TEST(stress, heap_churn, aura::kernel::test::Phase::Stress, 20) {
    auto& frames = aura::kernel::memory::PhysicalMemory();

    // Les slabs vides d'une phase précédente ne doivent pas être comptés comme
    // une réserve du tas : on part d'un tas réellement compacté.
    aura::kernel::memory::Heap().Trim();
    const std::uint64_t baseline = frames.FreePageCount();

    constexpr std::size_t BLOCKS = 192;
    void*         blocks[BLOCKS]{};
    std::size_t   sizes[BLOCKS]{};
    std::uint8_t  patterns[BLOCKS]{};
    bool          live[BLOCKS]{};
    std::size_t   allocated = 0;
    bool          ok        = true;
    std::uint64_t seed      = 0xA11C'E5EEDull;
    std::uint64_t ops       = 0;

    const std::uint64_t start = HAL::Timer::Nanoseconds();

    for (std::size_t index = 0; index < BLOCKS; ++index) {
        const std::size_t size = 8 + static_cast<std::size_t>(Next(seed) % 1000);
        void* block            = malloc(size);
        if (block == nullptr) {
            ok = false;
            break;
        }
        blocks[index]   = block;
        sizes[index]    = size;
        patterns[index] = static_cast<std::uint8_t>(index * 37u + 11u);
        memset(block, patterns[index], size);
        live[index] = true;
        ++allocated;
        ++ops;
    }

    // Vérification puis libération dans un ordre pseudo-aléatoire : le tas doit
    // retrouver ses slabs et le gestionnaire physique ses trames.
    for (std::size_t step = 0; step < allocated; ++step) {
        std::size_t index = static_cast<std::size_t>(Next(seed) % BLOCKS);
        while (!live[index]) {
            index = (index + 1) % BLOCKS;
        }

        const auto* bytes = static_cast<const std::uint8_t*>(blocks[index]);
        for (std::size_t offset = 0; offset < sizes[index]; ++offset) {
            if (bytes[offset] != patterns[index]) {
                ok = false;
                break;
            }
        }
        free(blocks[index]);
        live[index] = false;
        ++ops;
    }

    aura::kernel::memory::Heap().Trim();
    const std::uint64_t elapsed = ElapsedNs(start);
    Report("heap-churn", ops, elapsed);

    KTEST_EXPECT_TRUE(ok);
    KTEST_EXPECT_EQ(frames.FreePageCount(), baseline);
}

// ============================================================================
// ESPACES D'ADRESSAGE
// ============================================================================

REGISTER_TEST(stress, address_space_churn, aura::kernel::test::Phase::Stress, 30) {
    using Space = aura::kernel::memory::AddressSpace<arch::Paging>;

    auto& frames = aura::kernel::memory::PhysicalMemory();
    const std::uint64_t baseline = frames.FreePageCount();

    constexpr std::size_t ROUNDS = 16;
    constexpr std::size_t PAGES  = 8;
    constexpr std::uint64_t BASE = 0x1500'0000;

    bool          ok   = true;
    std::uint64_t ops  = 0;
    const std::uint64_t start = HAL::Timer::Nanoseconds();

    for (std::size_t round = 0; round < ROUNDS; ++round) {
        Space space;
        if (!space.Initialise(frames).IsOk()) {
            ok = false;
            break;
        }

        const VirtualRange range = VirtualRange::FromLength(
            VirtualAddress{BASE}, PAGES * Page::SIZE);
        if (!space
                 .MapAt(range, aura::kernel::memory::Attributes::KernelData,
                        MemoryBacking::Anonymous(), VmaFlag::Populated,
                        "stress-vmm")
                 .IsOk()) {
            ok = false;
            space.Destroy();
            break;
        }

        for (std::size_t index = 0; index < PAGES; ++index) {
            const auto physical = space.Translate(range.Start() + index * Page::SIZE);
            if (physical.IsNone()) {
                ok = false;
                break;
            }
            auto* bytes = aura::kernel::memory::DirectPointer<std::uint8_t>(physical.Unwrap());
            for (std::size_t offset = 0; offset < Page::SIZE; offset += 64) {
                bytes[offset] = static_cast<std::uint8_t>(round + index + offset);
                ops += 2;
            }
        }

        space.Destroy();
        if (!ok) {
            break;
        }
    }

    const std::uint64_t elapsed = ElapsedNs(start);
    Report("vmm-churn", ops, elapsed);

    KTEST_EXPECT_TRUE(ok);
    KTEST_EXPECT_EQ(frames.FreePageCount(), baseline);
}

// ============================================================================
// MÉMOIRE PARTAGÉE
// ============================================================================

REGISTER_TEST(stress, shared_memory_churn, aura::kernel::test::Phase::Stress, 40) {
    using Space = aura::kernel::memory::AddressSpace<arch::Paging>;

    auto& frames = aura::kernel::memory::PhysicalMemory();
    aura::kernel::memory::Heap().Trim();
    const std::uint64_t baseline = frames.FreePageCount();

    aura::kernel::memory::PhysicalMemoryArena arena{frames};
    auto memory = aura::kernel::memory::SharedMemory::Create(arena, 8);
    KTEST_ASSERT_TRUE(memory.IsOk());

    constexpr std::size_t ROUNDS = 8;
    const VirtualRange range = VirtualRange::FromLength(VirtualAddress{0x1600'0000},
                                                        8 * Page::SIZE);

    Space space;
    bool  ok = space.Initialise(frames).IsOk();

    bool          ready = ok;
    std::uint64_t ops   = 0;
    const std::uint64_t start = HAL::Timer::Nanoseconds();

    if (ready) {
        for (std::size_t round = 0; round < ROUNDS; ++round) {
            if (!space
                     .MapSharedAt(*memory.Value(), range,
                                  aura::kernel::memory::Attributes::KernelData,
                                  VmaFlag::Populated, "stress-shared")
                     .IsOk()) {
                ok = false;
                break;
            }

            auto* bytes = aura::kernel::memory::DirectPointer<std::uint8_t>(
                memory.Value()->FrameAt(0).Address());
            bytes[round % Page::SIZE] = static_cast<std::uint8_t>(round);
            ops += 1 + 8;

            if (!space.Unmap(range.Start()).IsOk()) {
                ok = false;
                break;
            }
            ops += 8;

            if (frames.Metadata().References(memory.Value()->FrameAt(0)) != 1) {
                ok = false;
                break;
            }
        }
        space.Destroy();
    }

    const std::uint64_t elapsed = ElapsedNs(start);
    memory.Value().Reset();
    aura::kernel::memory::Heap().Trim();
    Report("shared-churn", ops, elapsed);

    KTEST_EXPECT_TRUE(ok);
    KTEST_EXPECT_EQ(frames.FreePageCount(), baseline);
}

// ============================================================================
// ORDONNANCEUR
// ============================================================================

REGISTER_TEST(stress, scheduler_churn, aura::kernel::test::Phase::Stress, 50) {
    g_stress_threads.Store(0);

    // Les fils terminés des phases précédentes ne font pas partie de la charge
    // mesurée : on les rend avant de prendre la ligne de base.
    (void)aura::kernel::sched::Reap();
    const std::size_t baseline = aura::kernel::sched::ThreadCount();
    const std::uint64_t switches_before =
        aura::kernel::sched::CurrentScheduler().SwitchCount();

    constexpr std::size_t WAVES = 4;
    constexpr std::size_t PER_WAVE = 8;
    std::size_t spawned = 0;
    bool ok = true;

    const std::uint64_t start = HAL::Timer::Nanoseconds();

    for (std::size_t wave = 0; wave < WAVES; ++wave) {
        {
            const SansPreemption guard;
            for (std::size_t index = 0; index < PER_WAVE; ++index) {
                const auto thread = aura::kernel::sched::Spawn(
                    &StressThread, nullptr, "stress-fil",
                    aura::kernel::sched::PRIORITY_NORMAL);
                if (thread.IsNone()) {
                    ok = false;
                    break;
                }
                ++spawned;
            }
        }

        for (int guard = 0;
             guard < 100'000 &&
             aura::kernel::sched::CurrentScheduler().ReadyCount() != 0;
             ++guard) {
            (void)aura::kernel::sched::Yield();
        }

        for (int guard = 0; guard < 100'000; ++guard) {
            (void)aura::kernel::sched::Reap();
            if (aura::kernel::sched::ThreadCount() <= baseline) {
                break;
            }
            (void)aura::kernel::sched::Yield();
        }

        if (aura::kernel::sched::ThreadCount() > baseline) {
            ok = false;
            break;
        }
    }

    const std::uint64_t elapsed = ElapsedNs(start);
    Report("sched-churn", spawned * 40, elapsed);

    KTEST_EXPECT_TRUE(ok);
    KTEST_EXPECT_EQ(g_stress_threads.Load(), spawned * 40);
    KTEST_EXPECT_EQ(aura::kernel::sched::ThreadCount(), baseline);
    KTEST_EXPECT_GT(aura::kernel::sched::CurrentScheduler().SwitchCount(), switches_before);
}
