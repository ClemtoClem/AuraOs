/**
 * @file test_bootstrap.cpp
 * @brief Tests de l'allocateur d'amorçage.
 *
 * Deux familles de tests, pour deux risques distincts :
 *   - la logique du curseur, verifiee sur une reserve statique, donc
 *     parfaitement deterministe et identique sur les trois architectures ;
 *   - le decoupage de la carte memoire, verifie contre la carte reelle de la
 *     machine, qui differe d'une architecture a l'autre et qu'aucune reserve
 *     factice ne saurait reproduire.
 */

#include "hal/hal.hpp"
#include "memory/pma/bootstrap.hpp"
#include "test/framework.hpp"

using aura::kernel::memory::BootstrapAllocator;
using aura::kernel::memory::MemoryError;
using aura::kernel::memory::PhysicalAddress;
namespace Page = aura::kernel::memory::Page;
using aura::kernel::memory::PhysicalRange;

namespace {

    /// Reserve de travail : quatre pages, alignees comme l'exige l'allocateur.
    constexpr std::uint64_t ARENA_PAGES = 4;
    alignas(4096) std::uint8_t g_arena[ARENA_PAGES * 4096];

    PhysicalRange TestArena() {
        // La reserve est designee par son adresse physique. L'identity mapping
        // mis en place au demarrage rend les deux confondues ; le jour ou le
        // noyau passera en adressage haut, ce test devra convertir.
        return PhysicalRange::FromLength(
            PhysicalAddress{reinterpret_cast<std::uint64_t>(g_arena)}, sizeof(g_arena));
    }

} /* namespace */

REGISTER_TEST(bootstrap, initialisation, aura::kernel::test::Phase::Bootstrap, 0) {
    BootstrapAllocator allocateur;

    KTEST_EXPECT_FALSE(allocateur.IsActive());
    KTEST_EXPECT_EQ(allocateur.Used(), 0u);

    // Une plage vide n'est pas une reserve.
    KTEST_EXPECT_TRUE(allocateur.Initialise(PhysicalRange{}).IsError());

    // Une plage non alignee non plus : on ne distribue que des pages entieres.
    const auto desalignee =
        PhysicalRange::FromLength(TestArena().Start() + 1, Page::SIZE);
    const auto refus = allocateur.Initialise(desalignee);
    KTEST_ASSERT_TRUE(refus.IsError());
    KTEST_EXPECT_EQ(refus.Error(), MemoryError::InvalidAlignment);

    KTEST_ASSERT_TRUE(allocateur.Initialise(TestArena()).IsOk());
    KTEST_EXPECT_TRUE(allocateur.IsActive());
    KTEST_EXPECT_EQ(allocateur.Available(), sizeof(g_arena));

    // Une seconde initialisation doit etre refusee : elle abandonnerait
    // silencieusement tout ce qui a deja ete distribue.
    const auto second = allocateur.Initialise(TestArena());
    KTEST_ASSERT_TRUE(second.IsError());
    KTEST_EXPECT_EQ(second.Error(), MemoryError::InvalidState);
}

REGISTER_TEST(bootstrap, allocation, aura::kernel::test::Phase::Bootstrap, 1) {
    BootstrapAllocator allocateur;
    KTEST_ASSERT_TRUE(allocateur.Initialise(TestArena()).IsOk());

    const auto premier = allocateur.Allocate(128, 16);
    KTEST_ASSERT_TRUE(premier.IsOk());
    KTEST_EXPECT_TRUE(premier.Value().IsAlignedTo(16));
    KTEST_EXPECT_TRUE(TestArena().Contains(premier.Value()));

    // La memoire rendue doit etre nulle : les tables de traduction et les
    // bitmaps l'exigent, et le firmware laisse n'importe quoi derriere lui.
    const auto* octets =
        reinterpret_cast<const std::uint8_t*>(premier.Value().Value());
    for (std::size_t index = 0; index < 128; ++index) {
        KTEST_ASSERT_EQ(octets[index], std::uint8_t{0});
    }

    // Deux allocations ne doivent jamais se recouvrir.
    const auto second = allocateur.Allocate(128, 16);
    KTEST_ASSERT_TRUE(second.IsOk());
    KTEST_EXPECT_GE(second.Value(), premier.Value() + 128);

    KTEST_EXPECT_GE(allocateur.Used(), 256u);

    // Un alignement plus large doit etre respecte, quitte a laisser un trou.
    const auto aligne = allocateur.Allocate(8, Page::SIZE);
    KTEST_ASSERT_TRUE(aligne.IsOk());
    KTEST_EXPECT_TRUE(aligne.Value().IsAlignedTo(Page::SIZE));
}

REGISTER_TEST(bootstrap, arguments_invalides, aura::kernel::test::Phase::Bootstrap, 2) {
    BootstrapAllocator allocateur;
    KTEST_ASSERT_TRUE(allocateur.Initialise(TestArena()).IsOk());

    KTEST_EXPECT_TRUE(allocateur.Allocate(0).IsError());
    KTEST_EXPECT_TRUE(allocateur.AllocatePages(0).IsError());

    // L'alignement doit etre une puissance de deux : un masque calcule sur 24
    // donnerait des resultats absurdes en silence.
    const auto impair = allocateur.Allocate(16, 24);
    KTEST_ASSERT_TRUE(impair.IsError());
    KTEST_EXPECT_EQ(impair.Error(), MemoryError::InvalidAlignment);
    KTEST_EXPECT_TRUE(allocateur.Allocate(16, 0).IsError());
}

REGISTER_TEST(bootstrap, epuisement, aura::kernel::test::Phase::Bootstrap, 3) {
    BootstrapAllocator allocateur;
    KTEST_ASSERT_TRUE(allocateur.Initialise(TestArena()).IsOk());

    // Toutes les pages doivent pouvoir sortir, et pas une de plus.
    const auto tout = allocateur.AllocatePages(ARENA_PAGES);
    KTEST_ASSERT_TRUE(tout.IsOk());
    KTEST_EXPECT_EQ(allocateur.Available(), 0u);

    const auto trop = allocateur.Allocate(1);
    KTEST_ASSERT_TRUE(trop.IsError());
    KTEST_EXPECT_EQ(trop.Error(), MemoryError::OutOfMemory);

    // Une demande demesuree ne doit pas deborder dans le calcul de la borne.
    BootstrapAllocator second;
    KTEST_ASSERT_TRUE(second.Initialise(TestArena()).IsOk());
    const auto demesure = second.Allocate(~std::uint64_t{0} / 2);
    KTEST_ASSERT_TRUE(demesure.IsError());
    KTEST_EXPECT_EQ(demesure.Error(), MemoryError::OutOfMemory);
    KTEST_EXPECT_EQ(second.Used(), 0u);
}

REGISTER_TEST(bootstrap, retrait, aura::kernel::test::Phase::Bootstrap, 4) {
    BootstrapAllocator allocateur;
    KTEST_ASSERT_TRUE(allocateur.Initialise(TestArena()).IsOk());

    KTEST_ASSERT_TRUE(allocateur.AllocatePages(1).IsOk());

    const PhysicalRange reliquat = allocateur.Retire();
    KTEST_EXPECT_EQ(reliquat.Length(), (ARENA_PAGES - 1) * Page::SIZE);
    KTEST_EXPECT_TRUE(reliquat.IsAlignedTo(Page::SIZE));
    KTEST_EXPECT_FALSE(allocateur.IsActive());

    // Apres le retrait, toute allocation doit echouer : un appel tardif
    // signalerait une dependance mal ordonnee dans la sequence de demarrage.
    const auto tardive = allocateur.Allocate(16);
    KTEST_ASSERT_TRUE(tardive.IsError());
    KTEST_EXPECT_EQ(tardive.Error(), MemoryError::InvalidState);
}

REGISTER_TEST(bootstrap, carte_memoire_reelle, aura::kernel::test::Phase::Bootstrap, 10) {
    const HAL::BootInfo& info = HAL::GetBootInfo();
    const PhysicalRange  libre = aura::kernel::memory::LargestFreeRange(info);

    // La machine doit offrir de quoi travailler.
    KTEST_ASSERT_FALSE(libre.IsEmpty());
    KTEST_EXPECT_TRUE(libre.IsAlignedTo(Page::SIZE));
    KTEST_EXPECT_GE(libre.Length(), 1024u * 1024u);

    // La plage retenue ne doit recouvrir aucune region non distribuable — c'est
    // tout l'objet du decoupage, et l'oublier ecraserait l'image du noyau ou les
    // tables du firmware.
    for (std::size_t index = 0; index < info.region_count; ++index) {
        const HAL::MemoryRegion& region = info.regions[index];
        if (region.type == HAL::MemoryType::Usable) {
            continue;
        }

        const auto reservee = PhysicalRange::FromLength(
            PhysicalAddress{region.base}, region.length);
        KTEST_EXPECT_FALSE(libre.Overlaps(reservee));
    }

    // Et elle doit tenir dans une region declaree utilisable.
    bool contenue = false;
    for (std::size_t index = 0; index < info.region_count; ++index) {
        const HAL::MemoryRegion& region = info.regions[index];
        if (region.type != HAL::MemoryType::Usable) {
            continue;
        }
        const auto utilisable = PhysicalRange::FromLength(
            PhysicalAddress{region.base}, region.length);
        if (utilisable.Contains(libre)) {
            contenue = true;
        }
    }
    KTEST_EXPECT_TRUE(contenue);
}

REGISTER_TEST(bootstrap, instance_globale, aura::kernel::test::Phase::Bootstrap, 11) {
    // L'instance du noyau doit avoir ete mise en service par kmain, et disposer
    // d'assez de memoire pour les structures du gestionnaire physique a venir.
    auto& global = aura::kernel::memory::Bootstrap();

    KTEST_ASSERT_TRUE(global.IsActive());
    KTEST_EXPECT_FALSE(global.Arena().IsEmpty());
    KTEST_EXPECT_GE(global.Available(), 1024u * 1024u);

    // Une allocation reelle doit tomber dans la reserve annoncee.
    const auto page = global.AllocatePages(1);
    KTEST_ASSERT_TRUE(page.IsOk());
    KTEST_EXPECT_TRUE(global.Arena().Contains(page.Value().Address()));
}
