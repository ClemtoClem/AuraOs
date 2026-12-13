/**
 * @brief Tests de la mémoire partagée entre espaces d'adressage.
 *
 * Le point délicat n'est pas la projection : c'est le compteur de références.
 * Une trame partagée doit survivre au démontage d'un espace, et retourner au
 * gestionnaire physique seulement quand l'objet et tous les espaces l'ont
 * abandonnée.
 */

#include <new>

#include "arch/current_paging.hpp"
#include "memory/pma/arena.hpp"
#include "memory/pma/zone.hpp"
#include "memory/vmm/address_space.hpp"
#include "memory/vmm/shared_memory.hpp"
#include "memory/vmm/shared_memory_registry.hpp"
#include "test/framework.hpp"

namespace {

alignas(aura::kernel::memory::SharedMemoryRegistry)
    std::uint8_t g_registry_storage[sizeof(aura::kernel::memory::SharedMemoryRegistry)];

aura::kernel::memory::SharedMemoryRegistry& FreshRegistry() {
    return *new (static_cast<void*>(g_registry_storage))
        aura::kernel::memory::SharedMemoryRegistry();
}

namespace Attributes = aura::kernel::memory::Attributes;
namespace Page       = aura::kernel::memory::Page;

using aura::kernel::memory::AccessType;
using aura::kernel::memory::BackingKind;
using aura::kernel::memory::FaultReason;
using aura::kernel::memory::PageFault;
using aura::kernel::memory::PhysicalPage;
using aura::kernel::memory::SharedMemory;
using aura::kernel::memory::VirtualAddress;
using aura::kernel::memory::VirtualRange;
using aura::kernel::memory::VmaFlag;

using Space = aura::kernel::memory::AddressSpace<arch::Paging>;

constexpr std::uint64_t SCRATCH = 0x1300'0000;

VirtualRange At(std::uint64_t offset, std::uint64_t pages) {
    return VirtualRange::FromLength(VirtualAddress{SCRATCH + offset},
                                    pages * Page::SIZE);
}

PageFault Fault(VirtualAddress address, AccessType access) {
    PageFault fault{};
    fault.address = address;
    fault.access  = access;
    fault.reason  = FaultReason::Unknown;
    return fault;
}

std::uint8_t* Bytes(Space& space, VirtualAddress address) {
    const auto physical = space.Translate(address);
    if (physical.IsNone()) {
        return nullptr;
    }
    return aura::kernel::memory::DirectPointer<std::uint8_t>(physical.Unwrap());
}

} /* namespace */

REGISTER_TEST(shared_memory, une_ecriture_est_vue_par_tous, aura::kernel::test::Phase::Late, 60) {
    auto& frames = aura::kernel::memory::PhysicalMemory();

    const std::uint64_t baseline = frames.FreePageCount();

    aura::kernel::memory::PhysicalMemoryArena arena{frames};
    auto memory = SharedMemory::Create(arena, 2);
    KTEST_ASSERT_TRUE(memory.IsOk());
    KTEST_EXPECT_EQ(memory.Value()->PageCount(), std::uint64_t{2});
    KTEST_EXPECT_EQ(memory.Value()->Bytes(), 2 * Page::SIZE);

    const PhysicalPage first = memory.Value()->FrameAt(0);
    KTEST_EXPECT_EQ(frames.Metadata().References(first), std::uint32_t{1});

    {
        Space a;
        Space b;
        KTEST_ASSERT_TRUE(a.Initialise(frames).IsOk());
        KTEST_ASSERT_TRUE(b.Initialise(frames).IsOk());

        const VirtualRange range = At(0, 2);
        KTEST_ASSERT_TRUE(a.MapSharedAt(*memory.Value(), range, Attributes::KernelData,
                                        VmaFlag::Populated, "partage-a")
                              .IsOk());
        KTEST_ASSERT_TRUE(b.MapSharedAt(*memory.Value(), range, Attributes::KernelData,
                                        VmaFlag::Populated, "partage-b")
                              .IsOk());

        KTEST_EXPECT_EQ(frames.Metadata().References(first), std::uint32_t{3});

        auto* a_bytes = Bytes(a, range.Start());
        auto* b_bytes = Bytes(b, range.Start());
        KTEST_ASSERT_TRUE(a_bytes != nullptr);
        KTEST_ASSERT_TRUE(b_bytes != nullptr);

        a_bytes[0] = 0x5A;
        KTEST_EXPECT_EQ(b_bytes[0], std::uint8_t{0x5A});

        b_bytes[7] = 0xA5;
        KTEST_EXPECT_EQ(a_bytes[7], std::uint8_t{0xA5});

        b.Destroy();
        KTEST_EXPECT_EQ(frames.Metadata().References(first), std::uint32_t{2});
        KTEST_EXPECT_EQ(a_bytes[0], std::uint8_t{0x5A});

        a.Destroy();
        KTEST_EXPECT_EQ(frames.Metadata().References(first), std::uint32_t{1});
    }

    memory.Value().Reset();
    KTEST_EXPECT_EQ(frames.FreePageCount(), baseline);
}

REGISTER_TEST(shared_memory, projection_paresseuse_et_bornes, aura::kernel::test::Phase::Late, 61) {
    auto& frames = aura::kernel::memory::PhysicalMemory();

    aura::kernel::memory::PhysicalMemoryArena arena{frames};
    auto memory = SharedMemory::Create(arena, 1);
    KTEST_ASSERT_TRUE(memory.IsOk());

    Space space;
    KTEST_ASSERT_TRUE(space.Initialise(frames).IsOk());

    const VirtualRange range = At(0, 1);
    KTEST_ASSERT_TRUE(space.MapSharedAt(*memory.Value(), range, Attributes::KernelData,
                                        VmaFlag::None, "paresseuse")
                          .IsOk());

    // Déclarée, pas projetée : la trame appartient déjà à l'objet, mais la
    // tables de l'espace ne la connaît pas encore.
    KTEST_EXPECT_TRUE(space.Translate(range.Start()).IsNone());

    KTEST_ASSERT_TRUE(space.HandleFault(Fault(range.Start(), AccessType::Read)).IsOk());
    KTEST_EXPECT_TRUE(space.Translate(range.Start()).IsSome());

    auto* bytes = Bytes(space, range.Start());
    KTEST_ASSERT_TRUE(bytes != nullptr);
    KTEST_EXPECT_EQ(bytes[0], std::uint8_t{0});
    bytes[0] = 0x11;
    KTEST_EXPECT_EQ(
        aura::kernel::memory::DirectPointer<std::uint8_t>(
            memory.Value()->FrameAt(0).Address())[0],
        std::uint8_t{0x11});

    // Une plage plus grande que l'objet ne doit pas être acceptée.
    const VirtualRange too_big = At(Page::SIZE, 2);
    KTEST_EXPECT_TRUE(space.MapSharedAt(*memory.Value(), too_big,
                                        Attributes::KernelData)
                          .IsError());

    space.Destroy();
    memory.Value().Reset();
}

REGISTER_TEST(shared_memory, le_registre_nomme_les_objets, aura::kernel::test::Phase::Late, 63) {
    auto& frames = aura::kernel::memory::PhysicalMemory();
    auto& registry = FreshRegistry();

    aura::kernel::memory::PhysicalMemoryArena arena{frames};
    auto memory = SharedMemory::Create(arena, 1);
    KTEST_ASSERT_TRUE(memory.IsOk());

    KTEST_EXPECT_TRUE(registry.Register("surface", *memory.Value()).IsOk());
    KTEST_EXPECT_EQ(registry.Count(), std::size_t{1});

    const auto found = registry.Find("surface");
    KTEST_ASSERT_TRUE(found.IsSome());
    KTEST_EXPECT_EQ(found.Unwrap(), memory.Value().Get());

    const auto name = registry.NameAt(0);
    KTEST_ASSERT_TRUE(name.IsSome());
    KTEST_EXPECT_EQ(name.Unwrap(), aura::kernel::lib::StringView{"surface"});

    KTEST_EXPECT_EQ(registry.Register("surface", *memory.Value()).Error(),
                    aura::kernel::memory::MemoryError::AlreadyMapped);
    KTEST_EXPECT_EQ(registry.Register("", *memory.Value()).Error(),
                    aura::kernel::memory::MemoryError::InvalidArgument);

    KTEST_EXPECT_TRUE(registry.Remove("surface"));
    KTEST_EXPECT_TRUE(registry.Find("surface").IsNone());
    KTEST_EXPECT_FALSE(registry.Remove("surface"));

    memory.Value().Reset();
}

REGISTER_TEST(shared_memory, le_backing_est_bien_partage, aura::kernel::test::Phase::Late, 62) {
    auto& frames = aura::kernel::memory::PhysicalMemory();

    aura::kernel::memory::PhysicalMemoryArena arena{frames};
    auto memory = SharedMemory::Create(arena, 1);
    KTEST_ASSERT_TRUE(memory.IsOk());

    Space space;
    KTEST_ASSERT_TRUE(space.Initialise(frames).IsOk());

    const VirtualRange range = At(0, 1);
    KTEST_ASSERT_TRUE(space.MapSharedAt(*memory.Value(), range, Attributes::KernelData,
                                        VmaFlag::Populated, "type")
                          .IsOk());

    const auto area = space.FindArea(range.Start());
    KTEST_ASSERT_TRUE(area.IsSome());
    KTEST_EXPECT_EQ(area.Unwrap()->backing.kind, BackingKind::Shared);
    KTEST_EXPECT_EQ(area.Unwrap()->backing.shared, memory.Value().Get());

    // Évincer une page partagée ferait revenir l'ancien contenu : le VMM doit
    // refuser, plutôt que de perdre silencieusement une écriture.
    KTEST_EXPECT_TRUE(space.Evict(range.Start()).IsError());

    space.Destroy();
    memory.Value().Reset();
}
