/**
 * @brief Tests des supports mémoire.
 *
 * Le registre est éprouvé sur une carte synthétique : aucune région n'est lue,
 * ce qui est précisément le contrat — décrire un support réservé ne l'ouvre
 * pas. L'accès direct est ensuite vérifié sur une trame réelle, seule façon de
 * valider la projection sans dépendre d'une adresse inventée.
 */

#include <new>

#include "arch/current_paging.hpp"
#include "memory/core/memory_medium.hpp"
#include "memory/pma/arena.hpp"
#include "memory/pma/zone.hpp"
#include "memory/vmm/address_space.hpp"
#include "memory/vmm/page_table.hpp"
#include "test/framework.hpp"

namespace {

using aura::kernel::memory::DirectMappedMedium;
using aura::kernel::memory::MemoryMediumKind;
using aura::kernel::memory::MemoryMediumRegistry;
using aura::kernel::memory::MemoryMediumTraits;
using aura::kernel::memory::MediumAccess;
using aura::kernel::memory::PhysicalAddress;
using aura::kernel::memory::PhysicalRange;
namespace Page = aura::kernel::memory::Page;

alignas(MemoryMediumRegistry)
    std::uint8_t g_registry_storage[sizeof(MemoryMediumRegistry)];

MemoryMediumRegistry& FreshRegistry() {
    return *new (static_cast<void*>(g_registry_storage)) MemoryMediumRegistry();
}

HAL::BootInfo SyntheticMap() {
    HAL::BootInfo info{};
    info.regions[0] = HAL::MemoryRegion{0x0010'0000, 0x0100'0000,
                                        HAL::MemoryType::Usable};
    info.regions[1] = HAL::MemoryRegion{0xF000'0000, 0x0000'2000,
                                        HAL::MemoryType::AcpiNvs};
    info.regions[2] = HAL::MemoryRegion{0x2000'0000, 0x0000'1000,
                                        HAL::MemoryType::Reserved};
    info.region_count = 3;
    info.usable_memory = 0x0100'0000;
    info.highest_address = 0xF000'2000;
    return info;
}

} /* namespace */

REGISTER_TEST(memory_medium, la_carte_devient_des_supports, aura::kernel::test::Phase::Pma, 200) {
    const HAL::BootInfo info = SyntheticMap();
    auto& registry           = FreshRegistry();

    KTEST_ASSERT_TRUE(registry.InitialiseFrom(info).IsOk());
    KTEST_EXPECT_EQ(registry.Count(), std::size_t{3});
    KTEST_EXPECT_EQ(registry.Count(MemoryMediumKind::Dram), std::size_t{1});
    KTEST_EXPECT_EQ(registry.Count(MemoryMediumKind::Firmware), std::size_t{1});

    const auto dram = registry.FindByKind(MemoryMediumKind::Dram);
    KTEST_ASSERT_TRUE(dram.IsSome());
    KTEST_EXPECT_EQ(dram.Unwrap()->Range().Length(), std::uint64_t{0x0100'0000});
    KTEST_EXPECT_TRUE(dram.Unwrap()->Traits().allocatable);
    KTEST_EXPECT_TRUE(dram.Unwrap()->Traits().IsVolatile());
    KTEST_EXPECT_TRUE(dram.Unwrap()->Traits().IsWritable());
    KTEST_EXPECT_EQ(dram.Unwrap()->Name(), aura::kernel::lib::StringView{"boot0"});

    const auto acpi = registry.Find("boot1");
    KTEST_ASSERT_TRUE(acpi.IsSome());
    KTEST_EXPECT_EQ(acpi.Unwrap()->Kind(), MemoryMediumKind::Firmware);
    KTEST_EXPECT_EQ(acpi.Unwrap()->Traits().access, MediumAccess::ReadOnly);
    KTEST_EXPECT_FALSE(acpi.Unwrap()->Traits().allocatable);

    const auto reserved = registry.FindContaining(PhysicalAddress{0x2000'0100});
    KTEST_ASSERT_TRUE(reserved.IsSome());
    KTEST_EXPECT_EQ(reserved.Unwrap()->Traits().access, MediumAccess::None);
    KTEST_EXPECT_TRUE(registry.FindContaining(PhysicalAddress{0xDEAD'0000}).IsNone());

    KTEST_EXPECT_EQ(registry.TotalBytes(MemoryMediumKind::Dram),
                    std::uint64_t{0x0100'0000});
    KTEST_EXPECT_TRUE(registry.Find("absent").IsNone());
}

REGISTER_TEST(memory_medium, lecture_ecriture_et_bornes, aura::kernel::test::Phase::Pma, 201) {
    auto& frames = aura::kernel::memory::PhysicalMemory();
    const auto page = frames.AllocatePage();
    KTEST_ASSERT_TRUE(page.IsOk());

    auto* bytes = aura::kernel::memory::DirectPointer<std::uint8_t>(page.Value().Address());
    for (std::size_t index = 0; index < 8; ++index) {
        bytes[index] = static_cast<std::uint8_t>(index + 1);
    }

    MemoryMediumTraits read_only{};
    read_only.access = MediumAccess::ReadOnly;

    DirectMappedMedium rom("rom-test",
                           PhysicalRange::FromLength(page.Value().Address(), Page::SIZE),
                           MemoryMediumKind::Rom, read_only);

    std::uint8_t output[8]{};
    const auto read = rom.Read(0, aura::kernel::lib::Span<std::uint8_t>{output});
    KTEST_ASSERT_TRUE(read.IsOk());
    KTEST_EXPECT_EQ(read.Value(), std::size_t{8});
    for (std::size_t index = 0; index < 8; ++index) {
        KTEST_EXPECT_EQ(output[index], static_cast<std::uint8_t>(index + 1));
    }

    const std::uint8_t forbidden[1] = {0};
    KTEST_EXPECT_TRUE(rom.Write(0, aura::kernel::lib::Span<const std::uint8_t>{forbidden})
                          .IsError());
    KTEST_EXPECT_TRUE(rom.Read(Page::SIZE - 2,
                               aura::kernel::lib::Span<std::uint8_t>{output})
                          .IsError());
    KTEST_EXPECT_TRUE(rom.Erase(0, 1).IsError());

    MemoryMediumTraits writable{};
    writable.access     = MediumAccess::ReadWrite;
    writable.allocatable = true;

    DirectMappedMedium ram("ram-test",
                           PhysicalRange::FromLength(page.Value().Address(), Page::SIZE),
                           MemoryMediumKind::Dram, writable);

    const std::uint8_t source[4] = {0xAA, 0xBB, 0xCC, 0xDD};
    KTEST_ASSERT_TRUE(ram.Write(3, aura::kernel::lib::Span<const std::uint8_t>{source}).IsOk());
    KTEST_EXPECT_EQ(bytes[3], std::uint8_t{0xAA});
    KTEST_EXPECT_EQ(bytes[6], std::uint8_t{0xDD});

    frames.FreePage(page.Value());
}

REGISTER_TEST(memory_arena, l_adaptateur_delegue_et_compte, aura::kernel::test::Phase::Pma, 202) {
    auto& frames = aura::kernel::memory::PhysicalMemory();
    aura::kernel::memory::PhysicalMemoryArena arena{frames, "test", aura::kernel::memory::PhysicalZone::Normal};

    const std::uint64_t before = frames.FreePageCount();
    const auto page            = arena.AcquirePage();
    KTEST_ASSERT_TRUE(page.IsOk());
    KTEST_EXPECT_EQ(frames.FreePageCount(), before - 1);
    KTEST_EXPECT_EQ(arena.References(page.Value()), std::uint32_t{1});

    arena.Acquire(page.Value());
    KTEST_EXPECT_EQ(arena.References(page.Value()), std::uint32_t{2});

    arena.ReleaseReference(page.Value());
    KTEST_EXPECT_EQ(arena.References(page.Value()), std::uint32_t{1});
    KTEST_EXPECT_EQ(frames.FreePageCount(), before - 1);

    // La dernière référence libère la trame : un `ReleasePage` supplémentaire
    // serait une double libération, que le gestionnaire refuse.
    arena.ReleaseReference(page.Value());
    KTEST_EXPECT_EQ(frames.FreePageCount(), before);
}

REGISTER_TEST(memory_medium, projection_d_un_support_fixe, aura::kernel::test::Phase::Pma, 203) {
    auto& frames = aura::kernel::memory::PhysicalMemory();
    const auto page = frames.AllocatePage();
    KTEST_ASSERT_TRUE(page.IsOk());

    auto* storage = aura::kernel::memory::DirectPointer<std::uint8_t>(page.Value().Address());
    storage[0] = 0x42;

    MemoryMediumTraits traits{};
    traits.access = MediumAccess::ReadOnly;

    DirectMappedMedium rom(
        "rom-projetee",
        PhysicalRange::FromLength(page.Value().Address(), Page::SIZE),
        MemoryMediumKind::Rom, traits);

    using Space = aura::kernel::memory::AddressSpace<arch::Paging>;
    Space space;
    KTEST_ASSERT_TRUE(space.Initialise(frames).IsOk());

    const auto range = aura::kernel::memory::VirtualRange::FromLength(
        aura::kernel::memory::VirtualAddress{0x1400'0000}, Page::SIZE);

    KTEST_ASSERT_TRUE(space.MapMediumAt(rom, range).IsOk());

    const auto physical = space.Translate(range.Start());
    KTEST_ASSERT_TRUE(physical.IsSome());
    KTEST_EXPECT_EQ(physical.Unwrap(), page.Value().Address());

    const auto area = space.FindArea(range.Start());
    KTEST_ASSERT_TRUE(area.IsSome());
    KTEST_EXPECT_EQ(area.Unwrap()->attributes.permissions,
                    aura::kernel::memory::MemoryPermissions::Read);
    KTEST_EXPECT_EQ(area.Unwrap()->attributes.type,
                    aura::kernel::memory::MemoryType::Normal);

    // Le même support peut être projeté dans une plage libre choisie par
    // l'espace, sans que l'appelant connaisse l'adresse.
    const auto automatic = space.MapMedium(rom, Page::SIZE);
    KTEST_ASSERT_TRUE(automatic.IsOk());
    KTEST_EXPECT_TRUE(space.Translate(automatic.Value().Start()).IsSome());

    // Une plage plus grande que le support ne doit pas être acceptée.
    const auto too_big = aura::kernel::memory::VirtualRange::FromLength(
        aura::kernel::memory::VirtualAddress{0x1400'0000}, 2 * Page::SIZE);
    KTEST_EXPECT_TRUE(space.MapMediumAt(rom, too_big).IsError());

    space.Destroy();
    frames.FreePage(page.Value());
}
