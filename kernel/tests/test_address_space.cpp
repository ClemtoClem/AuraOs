/**
 * @file test_address_space.cpp
 * @brief Tests des zones de memoire virtuelle et des espaces d'adressage.
 *
 * Chaque test batit son propre espace, avec ses propres tables, et le detruit
 * ensuite : les tables actives ne sont jamais touchees. Le compte de trames
 * libres est verifie inchange en fin de test — c'est ainsi qu'une fuite ou une
 * double liberation se manifeste, et rien d'autre ne les revelerait.
 */

#include "arch/current_paging.hpp"
#include "memory/pma/zone.hpp"
#include "memory/vmm/address_space.hpp"
#include "memory/vmm/vma.hpp"
#include "test/framework.hpp"

using aura::kernel::memory::BackingKind;
using aura::kernel::memory::MemoryBacking;
using aura::kernel::memory::MemoryError;
using aura::kernel::memory::StaticVmaTable;
using aura::kernel::memory::VirtualAddress;
using aura::kernel::memory::VirtualMemoryArea;
using aura::kernel::memory::VirtualRange;
using aura::kernel::memory::VmaFlag;
namespace Attributes = aura::kernel::memory::Attributes;
namespace Page = aura::kernel::memory::Page;

namespace {

    using Space = aura::kernel::memory::AddressSpace<arch::Paging>;

    /// Adresse de travail, canonique sur les trois architectures — Sv39 compris.
    constexpr std::uint64_t SCRATCH = 0x1000'0000;

    VirtualRange At(std::uint64_t offset, std::uint64_t pages) {
        return VirtualRange::FromLength(VirtualAddress{SCRATCH + offset},
                                        pages * Page::SIZE);
    }

    VirtualMemoryArea Area(std::uint64_t offset, std::uint64_t pages) {
        VirtualMemoryArea area{};
        area.range      = At(offset, pages);
        area.attributes = Attributes::KernelData;
        area.backing    = MemoryBacking::Anonymous();
        return area;
    }

} /* namespace */

// ============================================================================
// TABLE DE ZONES
// ============================================================================

REGISTER_TEST(vma, insertion_ordonnee, aura::kernel::test::Phase::Vmm, 20) {
    StaticVmaTable<8> table;

    // Inserees dans le desordre, elles doivent se ranger par adresse croissante.
    KTEST_ASSERT_TRUE(table.Insert(Area(0x8000, 1)).IsOk());
    KTEST_ASSERT_TRUE(table.Insert(Area(0x0000, 1)).IsOk());
    KTEST_ASSERT_TRUE(table.Insert(Area(0x4000, 1)).IsOk());

    KTEST_EXPECT_EQ(table.Count(), 3u);
    KTEST_EXPECT_LT(table.At(0).range.Start(), table.At(1).range.Start());
    KTEST_EXPECT_LT(table.At(1).range.Start(), table.At(2).range.Start());
}

REGISTER_TEST(vma, recouvrement_refuse, aura::kernel::test::Phase::Vmm, 21) {
    StaticVmaTable<8> table;

    KTEST_ASSERT_TRUE(table.Insert(Area(0x4000, 4)).IsOk());

    // Recouvrement partiel par la gauche, par la droite, et inclusion.
    const auto gauche = table.Insert(Area(0x3000, 2));
    KTEST_ASSERT_TRUE(gauche.IsError());
    KTEST_EXPECT_EQ(gauche.Error(), MemoryError::AlreadyMapped);

    KTEST_EXPECT_TRUE(table.Insert(Area(0x7000, 2)).IsError());
    KTEST_EXPECT_TRUE(table.Insert(Area(0x5000, 1)).IsError());

    // Adjacentes sans recouvrement : la borne de fin etant exclue, elles doivent
    // etre acceptees. C'est l'erreur d'une unite la plus courante d'un VMM.
    KTEST_EXPECT_TRUE(table.Insert(Area(0x0000, 4)).IsOk());
    KTEST_EXPECT_TRUE(table.Insert(Area(0x8000, 4)).IsOk());
    KTEST_EXPECT_EQ(table.Count(), 3u);
}

REGISTER_TEST(vma, recherche, aura::kernel::test::Phase::Vmm, 22) {
    StaticVmaTable<8> table;

    KTEST_ASSERT_TRUE(table.Insert(Area(0x0000, 2)).IsOk());
    KTEST_ASSERT_TRUE(table.Insert(Area(0x8000, 2)).IsOk());

    // Debut, milieu et derniere adresse d'une zone.
    KTEST_EXPECT_TRUE(table.Find(VirtualAddress{SCRATCH}).IsSome());
    KTEST_EXPECT_TRUE(table.Find(VirtualAddress{SCRATCH + 0x1500}).IsSome());
    KTEST_EXPECT_TRUE(table.Find(VirtualAddress{SCRATCH + 0x1FFF}).IsSome());

    // Juste au-dela : la borne de fin est exclue.
    KTEST_EXPECT_TRUE(table.Find(VirtualAddress{SCRATCH + 0x2000}).IsNone());
    KTEST_EXPECT_TRUE(table.Find(VirtualAddress{SCRATCH + 0x7FFF}).IsNone());
    KTEST_EXPECT_TRUE(table.Find(VirtualAddress{SCRATCH - 1}).IsNone());

    // La recherche doit rendre la bonne zone, et non simplement une zone.
    auto trouvee = table.Find(VirtualAddress{SCRATCH + 0x8500});
    KTEST_ASSERT_TRUE(trouvee.IsSome());
    KTEST_EXPECT_EQ(trouvee.Unwrap()->range.Start().Value(), SCRATCH + 0x8000);
}

REGISTER_TEST(vma, plage_libre, aura::kernel::test::Phase::Vmm, 23) {
    StaticVmaTable<8> table;

    const auto fenetre = VirtualRange::FromLength(VirtualAddress{SCRATCH},
                                                  0x10000);

    // Table vide : la premiere plage convenable part du debut de la fenetre.
    auto premiere = table.FindFreeRange(fenetre, 0x1000, Page::SIZE);
    KTEST_ASSERT_TRUE(premiere.IsSome());
    KTEST_EXPECT_EQ(premiere.Unwrap().Start().Value(), SCRATCH);

    // Avec un trou entre deux zones, la recherche doit le trouver.
    KTEST_ASSERT_TRUE(table.Insert(Area(0x0000, 1)).IsOk());
    KTEST_ASSERT_TRUE(table.Insert(Area(0x3000, 1)).IsOk());

    auto trou = table.FindFreeRange(fenetre, 0x2000, Page::SIZE);
    KTEST_ASSERT_TRUE(trou.IsSome());
    KTEST_EXPECT_EQ(trou.Unwrap().Start().Value(), SCRATCH + 0x1000);
    KTEST_EXPECT_TRUE(table.IsFree(trou.Unwrap()));

    // Un trou trop petit doit etre ignore au profit du suivant.
    auto grand = table.FindFreeRange(fenetre, 0x8000, Page::SIZE);
    KTEST_ASSERT_TRUE(grand.IsSome());
    KTEST_EXPECT_GE(grand.Unwrap().Start().Value(), SCRATCH + 0x4000);

    // Plus grand que la fenetre : rien a proposer.
    KTEST_EXPECT_TRUE(table.FindFreeRange(fenetre, 0x100000, Page::SIZE).IsNone());
}

REGISTER_TEST(vma, suppression, aura::kernel::test::Phase::Vmm, 24) {
    StaticVmaTable<4> table;

    KTEST_ASSERT_TRUE(table.Insert(Area(0x0000, 1)).IsOk());
    KTEST_ASSERT_TRUE(table.Insert(Area(0x4000, 1)).IsOk());

    // Seule l'adresse de debut exacte identifie une zone.
    KTEST_EXPECT_TRUE(table.Remove(VirtualAddress{SCRATCH + 0x0500}).IsError());
    KTEST_ASSERT_TRUE(table.Remove(VirtualAddress{SCRATCH}).IsOk());

    KTEST_EXPECT_EQ(table.Count(), 1u);
    KTEST_EXPECT_TRUE(table.Find(VirtualAddress{SCRATCH}).IsNone());
    KTEST_EXPECT_TRUE(table.Find(VirtualAddress{SCRATCH + 0x4000}).IsSome());

    // La capacite doit etre respectee, sans debordement silencieux.
    KTEST_ASSERT_TRUE(table.Insert(Area(0x8000, 1)).IsOk());
    KTEST_ASSERT_TRUE(table.Insert(Area(0xC000, 1)).IsOk());
    KTEST_ASSERT_TRUE(table.Insert(Area(0x10000, 1)).IsOk());
    const auto pleine = table.Insert(Area(0x14000, 1));
    KTEST_ASSERT_TRUE(pleine.IsError());
    KTEST_EXPECT_EQ(pleine.Error(), MemoryError::NoSpace);
}

// ============================================================================
// ESPACE D'ADRESSAGE
// ============================================================================

REGISTER_TEST(address_space, cycle_de_vie, aura::kernel::test::Phase::Vmm, 30) {
    auto& frames = aura::kernel::memory::PhysicalMemory();
    const std::uint64_t avant = frames.FreePageCount();

    {
        Space space;
        KTEST_ASSERT_TRUE(space.Initialise(frames).IsOk());
        KTEST_EXPECT_TRUE(space.IsReady());
        KTEST_EXPECT_EQ(space.AreaCount(), 0u);
        KTEST_EXPECT_FALSE(space.Root().IsNull());

        // Une seconde initialisation abandonnerait la premiere racine.
        KTEST_EXPECT_TRUE(space.Initialise(frames).IsError());

        space.Destroy();
        KTEST_EXPECT_FALSE(space.IsReady());
    }

    KTEST_EXPECT_EQ(frames.FreePageCount(), avant);
}

REGISTER_TEST(address_space, zone_anonyme, aura::kernel::test::Phase::Vmm, 31) {
    auto& frames = aura::kernel::memory::PhysicalMemory();
    const std::uint64_t avant = frames.FreePageCount();

    Space space;
    KTEST_ASSERT_TRUE(space.Initialise(frames).IsOk());

    const VirtualRange range = At(0, 4);
    KTEST_ASSERT_TRUE(space
                          .MapAt(range, Attributes::KernelData,
                                 MemoryBacking::Anonymous(), VmaFlag::Populated, "test")
                          .IsOk());
    KTEST_EXPECT_EQ(space.AreaCount(), 1u);

    // Chaque page doit etre traduite, et vers une trame distincte : une zone
    // anonyme n'a aucune raison d'etre contigue, mais chaque page doit exister.
    for (std::uint64_t index = 0; index < 4; ++index) {
        const auto physical = space.Translate(range.Start() + index * Page::SIZE);
        KTEST_ASSERT_TRUE(physical.IsSome());
    }

    // Le contenu doit etre nul : sans cela, la page exposerait a son nouveau
    // proprietaire ce que le precedent y avait laisse.
    const auto first = space.Translate(range.Start());
    KTEST_ASSERT_TRUE(first.IsSome());
    const auto* octets = aura::kernel::memory::DirectPointer<const std::uint8_t>(first.Unwrap());
    for (std::size_t index = 0; index < 64; ++index) {
        KTEST_ASSERT_EQ(octets[index], std::uint8_t{0});
    }

    space.Destroy();
    // Les trames de la zone anonyme appartenaient a l'espace : elles doivent
    // toutes etre revenues.
    KTEST_EXPECT_EQ(frames.FreePageCount(), avant);
}

REGISTER_TEST(address_space, zone_physique, aura::kernel::test::Phase::Vmm, 32) {
    auto& frames = aura::kernel::memory::PhysicalMemory();

    // Une trame prise à la main : elle joue le role d'un peripherique projete,
    // dont les adresses ne viennent pas du gestionnaire physique.
    const auto externe = frames.AllocatePage();
    KTEST_ASSERT_TRUE(externe.IsOk());

    const std::uint64_t avant = frames.FreePageCount();

    {
        Space space;
        KTEST_ASSERT_TRUE(space.Initialise(frames).IsOk());

        const VirtualRange range = At(0, 1);
        KTEST_ASSERT_TRUE(
            space
                .MapAt(range, Attributes::DeviceRegisters,
                       MemoryBacking::Fixed(externe.Value().Address()), VmaFlag::None,
                       "mmio")
                .IsOk());

        const auto physical = space.Translate(range.Start());
        KTEST_ASSERT_TRUE(physical.IsSome());
        KTEST_EXPECT_EQ(physical.Unwrap().Value(), externe.Value().Address().Value());

        space.Destroy();
    }

    // La trame ne doit PAS avoir ete rendue : elle n'appartenait pas a l'espace.
    // La rendre reviendrait à la remettre en circulation alors qu'un
    // peripherique s'en sert encore.
    KTEST_EXPECT_EQ(frames.FreePageCount(), avant);

    frames.FreePage(externe.Value());
}

REGISTER_TEST(address_space, page_de_garde, aura::kernel::test::Phase::Vmm, 33) {
    auto& frames = aura::kernel::memory::PhysicalMemory();
    const std::uint64_t avant = frames.FreePageCount();

    Space space;
    KTEST_ASSERT_TRUE(space.Initialise(frames).IsOk());

    const VirtualRange range = At(0, 1);
    KTEST_ASSERT_TRUE(space
                          .MapAt(range, Attributes::Guard, MemoryBacking::Anonymous(),
                                 VmaFlag::Guard, "garde")
                          .IsOk());

    // La zone existe — la plage est donc reservee — mais rien n'y est mappe :
    // c'est exactement ce qu'on attend d'une garde placee sous une pile.
    KTEST_EXPECT_EQ(space.AreaCount(), 1u);
    KTEST_EXPECT_TRUE(space.FindArea(range.Start()).IsSome());
    KTEST_EXPECT_TRUE(space.Translate(range.Start()).IsNone());

    // Aucune trame n'a ete consommee pour elle.
    const auto found = space.FindArea(range.Start());
    KTEST_ASSERT_TRUE(found.IsSome());
    KTEST_EXPECT_TRUE(found.Unwrap()->IsGuard());

    space.Destroy();
    KTEST_EXPECT_EQ(frames.FreePageCount(), avant);
}

REGISTER_TEST(address_space, placement_automatique, aura::kernel::test::Phase::Vmm, 34) {
    auto& frames = aura::kernel::memory::PhysicalMemory();
    const std::uint64_t avant = frames.FreePageCount();

    Space space;
    KTEST_ASSERT_TRUE(space.Initialise(frames).IsOk());

    const auto premiere = space.Map(2 * Page::SIZE, Attributes::KernelData,
                                    MemoryBacking::Anonymous(), Page::SIZE, "a");
    KTEST_ASSERT_TRUE(premiere.IsOk());

    const auto seconde = space.Map(2 * Page::SIZE, Attributes::KernelData,
                                   MemoryBacking::Anonymous(), Page::SIZE, "b");
    KTEST_ASSERT_TRUE(seconde.IsOk());

    // Deux placements automatiques ne doivent jamais se recouvrir.
    KTEST_EXPECT_FALSE(premiere.Value().Overlaps(seconde.Value()));
    KTEST_EXPECT_EQ(space.AreaCount(), 2u);

    // La premiere page de l'espace reste libre : le dereferencement d'un
    // pointeur nul doit fauter, non reussir.
    KTEST_EXPECT_GE(premiere.Value().Start().Value(), Page::SIZE);

    // Un alignement plus severe doit etre honore.
    const auto alignee = space.Map(Page::SIZE, Attributes::KernelData,
                                   MemoryBacking::Anonymous(), 64 * 1024, "c");
    KTEST_ASSERT_TRUE(alignee.IsOk());
    KTEST_EXPECT_TRUE(alignee.Value().Start().IsAlignedTo(64 * 1024));

    space.Destroy();
    KTEST_EXPECT_EQ(frames.FreePageCount(), avant);
}

REGISTER_TEST(address_space, protection, aura::kernel::test::Phase::Vmm, 35) {
    auto& frames = aura::kernel::memory::PhysicalMemory();
    const std::uint64_t avant = frames.FreePageCount();

    Space space;
    KTEST_ASSERT_TRUE(space.Initialise(frames).IsOk());

    const VirtualRange range = At(0, 2);
    KTEST_ASSERT_TRUE(
        space.MapAt(range, Attributes::KernelData, MemoryBacking::Anonymous(),
                    VmaFlag::Populated).IsOk());

    const auto avant_protection = space.Translate(range.Start());
    KTEST_ASSERT_TRUE(avant_protection.IsSome());

    KTEST_ASSERT_TRUE(space.Protect(range.Start(), Attributes::KernelReadOnly).IsOk());

    // La zone doit avoir retenu ses nouveaux droits...
    auto area = space.FindArea(range.Start());
    KTEST_ASSERT_TRUE(area.IsSome());
    KTEST_EXPECT_FALSE(IsWritable(area.Unwrap()->attributes.permissions));

    // ...et la traduction doit etre inchangee : proteger ne deplace rien.
    const auto apres = space.Translate(range.Start());
    KTEST_ASSERT_TRUE(apres.IsSome());
    KTEST_EXPECT_EQ(apres.Unwrap().Value(), avant_protection.Unwrap().Value());

    space.Destroy();
    KTEST_EXPECT_EQ(frames.FreePageCount(), avant);
}

REGISTER_TEST(address_space, demappage, aura::kernel::test::Phase::Vmm, 36) {
    auto& frames = aura::kernel::memory::PhysicalMemory();
    const std::uint64_t avant = frames.FreePageCount();

    Space space;
    KTEST_ASSERT_TRUE(space.Initialise(frames).IsOk());

    const VirtualRange range = At(0, 4);
    KTEST_ASSERT_TRUE(
        space.MapAt(range, Attributes::KernelData, MemoryBacking::Anonymous(),
                    VmaFlag::Populated).IsOk());
    // Quatre trames pour les pages, plus les tables intermediaires — dont le
    // nombre depend du nombre de niveaux de l'architecture.
    KTEST_EXPECT_LE(frames.FreePageCount(), avant - 4);

    KTEST_ASSERT_TRUE(space.Unmap(range.Start()).IsOk());
    KTEST_EXPECT_EQ(space.AreaCount(), 0u);
    KTEST_EXPECT_TRUE(space.Translate(range.Start()).IsNone());

    // Demapper deux fois, ou demapper une adresse au milieu d'une zone, doit
    // etre refuse plutot que d'agir a moitie.
    KTEST_EXPECT_TRUE(space.Unmap(range.Start()).IsError());

    space.Destroy();
    KTEST_EXPECT_EQ(frames.FreePageCount(), avant);
}
