/**
 * @file test_pma.cpp
 * @brief Tests du gestionnaire de memoire physique.
 *
 * Les trois allocateurs sont eprouves sur une reserve statique, dont
 * l'alignement est force a 256 Kio : le comportement de l'allocateur binaire
 * devient alors parfaitement previsible — une plage de 64 trames alignees donne
 * exactement un bloc d'ordre 6 — ce qui permet de verifier la decoupe et la
 * fusion sur des nombres exacts plutot que sur des inegalites.
 *
 * Le gestionnaire complet est ensuite verifie sur la memoire reelle de la
 * machine, la seule a exercer le decoupage de la carte memoire.
 */

#include "memory/pma/bitmap.hpp"
#include "memory/pma/buddy.hpp"
#include "memory/pma/free_list.hpp"
#include "memory/pma/zone.hpp"
#include "test/framework.hpp"

using aura::kernel::memory::BitmapAllocator;
using aura::kernel::memory::BootstrapAllocator;
using aura::kernel::memory::BuddyAllocator;
using aura::kernel::memory::FreeListAllocator;
using aura::kernel::memory::MemoryError;
using aura::kernel::memory::Order;
using aura::kernel::memory::PageFlag;
using aura::kernel::memory::PageMetadataTable;
using aura::kernel::memory::PhysicalAddress;
using aura::kernel::memory::PhysicalPage;
using aura::kernel::memory::PhysicalRange;
using aura::kernel::memory::PhysicalZone;
namespace Page = aura::kernel::memory::Page;

namespace {

    /// Trames gerees par les tests.
    ///
    /// Le comportement de l'allocateur binaire n'est previsible que si la plage
    /// est alignee sur sa propre taille : elle forme alors un unique bloc, sans
    /// reste. Mais demander cet alignement au compilateur — un `alignas` de
    /// 128 Kio — remonterait l'alignement du segment ELF tout entier, et
    /// repousserait l'en-tete Multiboot2 au-dela des 32 Kio que GRUB examine :
    /// le noyau ne demarrerait plus du tout.
    ///
    /// La reserve est donc simplement alignee sur une page, declaree deux fois
    /// trop grande, et la fenetre alignee y est decoupee a l'execution.
    constexpr std::uint64_t MANAGED_PAGES = 32;
    alignas(4096) std::uint8_t g_managed[2 * MANAGED_PAGES * 4096];

    /// Reserve d'ou proviennent les structures internes des allocateurs.
    alignas(4096) std::uint8_t g_storage[16 * 4096];
    std::uint64_t g_storage_cursor = 0;

    /// Fenetre de MANAGED_PAGES trames, alignee sur MANAGED_PAGES trames.
    PhysicalRange ManagedRange() {
        const PhysicalAddress base{reinterpret_cast<std::uint64_t>(g_managed)};
        const PhysicalAddress aligned = base.AlignUp(MANAGED_PAGES * Page::SIZE);
        return PhysicalRange::FromLength(aligned, MANAGED_PAGES * Page::SIZE);
    }

    /// Donne a `storage` une tranche neuve de la reserve. Chaque test dispose
    /// ainsi de structures vierges sans se marcher dessus.
    bool GiveStorage(BootstrapAllocator& storage, std::uint64_t pages) {
        const std::uint64_t offset = g_storage_cursor;
        if (offset + pages * Page::SIZE > sizeof(g_storage)) {
            return false;
        }
        g_storage_cursor += pages * Page::SIZE;

        return storage
            .Initialise(PhysicalRange::FromLength(
                PhysicalAddress{reinterpret_cast<std::uint64_t>(g_storage) + offset},
                pages * Page::SIZE))
            .IsOk();
    }

} /* namespace */

// ============================================================================
// BITMAP
// ============================================================================

REGISTER_TEST(bitmap, reservation, aura::kernel::test::Phase::Pma, 0) {
    BootstrapAllocator storage;
    KTEST_ASSERT_TRUE(GiveStorage(storage, 1));

    BitmapAllocator bitmap;
    KTEST_ASSERT_TRUE(bitmap.Initialise(ManagedRange(), storage).IsOk());

    // Tout est occupe au depart : rien ne se distribue avant un Release
    // explicite. L'inverse ferait distribuer l'image du noyau sur simple oubli.
    KTEST_EXPECT_EQ(bitmap.FreePageCount(), 0u);
    KTEST_EXPECT_EQ(bitmap.TotalPageCount(), MANAGED_PAGES);
    KTEST_EXPECT_TRUE(bitmap.AllocatePage().IsError());

    KTEST_ASSERT_TRUE(bitmap.Release(ManagedRange()).IsOk());
    KTEST_EXPECT_EQ(bitmap.FreePageCount(), MANAGED_PAGES);

    // Rendre deux fois la meme plage ne doit pas inventer de memoire libre.
    KTEST_ASSERT_TRUE(bitmap.Release(ManagedRange()).IsOk());
    KTEST_EXPECT_EQ(bitmap.FreePageCount(), MANAGED_PAGES);

    // Reserver retire de la circulation, et la aussi sans double comptage.
    const auto quatre = PhysicalRange::FromLength(ManagedRange().Start(), 4 * Page::SIZE);
    KTEST_ASSERT_TRUE(bitmap.Reserve(quatre).IsOk());
    KTEST_EXPECT_EQ(bitmap.FreePageCount(), MANAGED_PAGES - 4);
    KTEST_ASSERT_TRUE(bitmap.Reserve(quatre).IsOk());
    KTEST_EXPECT_EQ(bitmap.FreePageCount(), MANAGED_PAGES - 4);
}

REGISTER_TEST(bitmap, allocation, aura::kernel::test::Phase::Pma, 1) {
    BootstrapAllocator storage;
    KTEST_ASSERT_TRUE(GiveStorage(storage, 1));

    BitmapAllocator bitmap;
    KTEST_ASSERT_TRUE(bitmap.Initialise(ManagedRange(), storage).IsOk());
    KTEST_ASSERT_TRUE(bitmap.Release(ManagedRange()).IsOk());

    const auto premiere = bitmap.AllocatePage();
    const auto seconde  = bitmap.AllocatePage();
    KTEST_ASSERT_TRUE(premiere.IsOk());
    KTEST_ASSERT_TRUE(seconde.IsOk());

    // Deux allocations ne doivent jamais rendre la meme trame.
    KTEST_EXPECT_NE(premiere.Value().Index(), seconde.Value().Index());
    KTEST_EXPECT_FALSE(bitmap.IsFree(premiere.Value()));
    KTEST_EXPECT_EQ(bitmap.FreePageCount(), MANAGED_PAGES - 2);

    bitmap.FreePage(premiere.Value());
    KTEST_EXPECT_TRUE(bitmap.IsFree(premiere.Value()));
    KTEST_EXPECT_EQ(bitmap.FreePageCount(), MANAGED_PAGES - 1);

    // Plusieurs trames consecutives.
    const auto bloc = bitmap.AllocatePages(8);
    KTEST_ASSERT_TRUE(bloc.IsOk());
    for (std::uint64_t offset = 0; offset < 8; ++offset) {
        KTEST_ASSERT_FALSE(bitmap.IsFree(bloc.Value() + offset));
    }
    bitmap.FreePages(bloc.Value(), 8);
    KTEST_EXPECT_EQ(bitmap.FreePageCount(), MANAGED_PAGES - 1);

    // Un bloc d'ordre n doit etre aligne sur sa propre taille.
    const auto aligne = bitmap.AllocateOrder(3);
    KTEST_ASSERT_TRUE(aligne.IsOk());
    KTEST_EXPECT_EQ(aligne.Value().Index() % 8, 0u);
    bitmap.FreeOrder(aligne.Value(), 3);
}

REGISTER_TEST(bitmap, epuisement, aura::kernel::test::Phase::Pma, 2) {
    BootstrapAllocator storage;
    KTEST_ASSERT_TRUE(GiveStorage(storage, 1));

    BitmapAllocator bitmap;
    KTEST_ASSERT_TRUE(bitmap.Initialise(ManagedRange(), storage).IsOk());
    KTEST_ASSERT_TRUE(bitmap.Release(ManagedRange()).IsOk());

    const auto tout = bitmap.AllocatePages(MANAGED_PAGES);
    KTEST_ASSERT_TRUE(tout.IsOk());
    KTEST_EXPECT_EQ(bitmap.FreePageCount(), 0u);

    const auto trop = bitmap.AllocatePage();
    KTEST_ASSERT_TRUE(trop.IsError());
    KTEST_EXPECT_EQ(trop.Error(), MemoryError::OutOfMemory);

    bitmap.FreePages(tout.Value(), MANAGED_PAGES);
    KTEST_EXPECT_EQ(bitmap.FreePageCount(), MANAGED_PAGES);
}

REGISTER_TEST(bitmap, fragmentation, aura::kernel::test::Phase::Pma, 3) {
    BootstrapAllocator storage;
    KTEST_ASSERT_TRUE(GiveStorage(storage, 1));

    BitmapAllocator bitmap;
    KTEST_ASSERT_TRUE(bitmap.Initialise(ManagedRange(), storage).IsOk());
    KTEST_ASSERT_TRUE(bitmap.Release(ManagedRange()).IsOk());

    // Occuper une trame sur deux : il reste la moitie de la memoire, mais plus
    // aucune paire consecutive.
    for (std::uint64_t index = 0; index < MANAGED_PAGES; index += 2) {
        KTEST_ASSERT_TRUE(
            bitmap.Reserve(PhysicalRange::FromLength(
                               ManagedRange().Start() + index * Page::SIZE, Page::SIZE))
                .IsOk());
    }
    KTEST_EXPECT_EQ(bitmap.FreePageCount(), MANAGED_PAGES / 2);

    // Une trame isolee reste disponible...
    KTEST_EXPECT_TRUE(bitmap.AllocatePage().IsOk());

    // ...mais pas deux consecutives. L'erreur doit dire « pas de place » et non
    // « plus de memoire » : la nuance indique a l'appelant qu'une demande plus
    // modeste peut encore aboutir.
    const auto paire = bitmap.AllocatePages(2);
    KTEST_ASSERT_TRUE(paire.IsError());
    KTEST_EXPECT_EQ(paire.Error(), MemoryError::NoSpace);
}

// ============================================================================
// LISTE CHAINEE
// ============================================================================

REGISTER_TEST(free_list, pile, aura::kernel::test::Phase::Pma, 10) {
    BootstrapAllocator storage;
    KTEST_ASSERT_TRUE(GiveStorage(storage, 1));

    PageMetadataTable metadata;
    KTEST_ASSERT_TRUE(metadata.Initialise(ManagedRange(), storage).IsOk());

    FreeListAllocator liste;
    KTEST_ASSERT_TRUE(liste.Initialise(metadata).IsOk());
    KTEST_EXPECT_EQ(liste.FreePageCount(), 0u);

    KTEST_ASSERT_TRUE(liste.Release(ManagedRange()).IsOk());
    KTEST_EXPECT_EQ(liste.FreePageCount(), MANAGED_PAGES);

    const auto premiere = liste.AllocatePage();
    KTEST_ASSERT_TRUE(premiere.IsOk());
    KTEST_EXPECT_EQ(liste.FreePageCount(), MANAGED_PAGES - 1);
    KTEST_EXPECT_FALSE(metadata.HasFlag(premiere.Value(), PageFlag::Free));

    // Comportement de pile : la derniere trame rendue est la premiere reprise.
    liste.FreePage(premiere.Value());
    const auto reprise = liste.AllocatePage();
    KTEST_ASSERT_TRUE(reprise.IsOk());
    KTEST_EXPECT_EQ(reprise.Value().Index(), premiere.Value().Index());
}

REGISTER_TEST(free_list, refus_contiguite, aura::kernel::test::Phase::Pma, 11) {
    BootstrapAllocator storage;
    KTEST_ASSERT_TRUE(GiveStorage(storage, 1));

    PageMetadataTable metadata;
    KTEST_ASSERT_TRUE(metadata.Initialise(ManagedRange(), storage).IsOk());

    FreeListAllocator liste;
    KTEST_ASSERT_TRUE(liste.Initialise(metadata).IsOk());
    KTEST_ASSERT_TRUE(liste.Release(ManagedRange()).IsOk());

    // Une liste chainee ne conserve aucune information de voisinage : elle doit
    // refuser plutot que de rendre des trames dispersees à un appelant qui les
    // attend consecutives.
    KTEST_EXPECT_TRUE(liste.AllocatePages(2).IsError());
    KTEST_EXPECT_TRUE(liste.AllocateOrder(1).IsError());
    KTEST_EXPECT_TRUE(liste.AllocatePages(1).IsOk());
    KTEST_EXPECT_TRUE(liste.AllocateOrder(0).IsOk());
}

// ============================================================================
// ALLOCATEUR BINAIRE
// ============================================================================

REGISTER_TEST(buddy, versement, aura::kernel::test::Phase::Pma, 20) {
    BootstrapAllocator storage;
    KTEST_ASSERT_TRUE(GiveStorage(storage, 1));

    PageMetadataTable metadata;
    KTEST_ASSERT_TRUE(metadata.Initialise(ManagedRange(), storage).IsOk());

    BuddyAllocator buddy;
    KTEST_ASSERT_TRUE(buddy.Initialise(metadata).IsOk());
    KTEST_ASSERT_TRUE(buddy.Release(ManagedRange()).IsOk());

    // 32 trames alignees sur 32 : un seul bloc d'ordre 5, et rien d'autre.
    KTEST_EXPECT_EQ(buddy.FreePageCount(), MANAGED_PAGES);
    KTEST_EXPECT_EQ(buddy.FreeBlockCount(5), 1u);
    KTEST_EXPECT_EQ(buddy.LargestFreeOrder(), 5u);
    for (Order order = 0; order < 5; ++order) {
        KTEST_ASSERT_EQ(buddy.FreeBlockCount(order), 0u);
    }
}

REGISTER_TEST(buddy, decoupe, aura::kernel::test::Phase::Pma, 21) {
    BootstrapAllocator storage;
    KTEST_ASSERT_TRUE(GiveStorage(storage, 1));

    PageMetadataTable metadata;
    KTEST_ASSERT_TRUE(metadata.Initialise(ManagedRange(), storage).IsOk());

    BuddyAllocator buddy;
    KTEST_ASSERT_TRUE(buddy.Initialise(metadata).IsOk());
    KTEST_ASSERT_TRUE(buddy.Release(ManagedRange()).IsOk());

    // Prendre une seule trame force la descente de l'ordre 5 a l'ordre 0, en
    // remettant chaque moitie haute en circulation : il doit rester exactement
    // un bloc a chacun des ordres 0 a 4. C'est la signature de la decoupe
    // binaire, et toute erreur de boucle la fausserait.
    const auto page = buddy.AllocateOrder(0);
    KTEST_ASSERT_TRUE(page.IsOk());
    KTEST_EXPECT_EQ(buddy.FreePageCount(), MANAGED_PAGES - 1);

    for (Order order = 0; order <= 4; ++order) {
        KTEST_ASSERT_EQ(buddy.FreeBlockCount(order), 1u);
    }
    KTEST_EXPECT_EQ(buddy.FreeBlockCount(5), 0u);

    // La trame conservee est la moitie basse : son alignement est preserve.
    KTEST_EXPECT_EQ(page.Value().Index(), ManagedRange().Start().Value() >> Page::SHIFT);
}

REGISTER_TEST(buddy, fusion, aura::kernel::test::Phase::Pma, 22) {
    BootstrapAllocator storage;
    KTEST_ASSERT_TRUE(GiveStorage(storage, 1));

    PageMetadataTable metadata;
    KTEST_ASSERT_TRUE(metadata.Initialise(ManagedRange(), storage).IsOk());

    BuddyAllocator buddy;
    KTEST_ASSERT_TRUE(buddy.Initialise(metadata).IsOk());
    KTEST_ASSERT_TRUE(buddy.Release(ManagedRange()).IsOk());

    const auto page = buddy.AllocateOrder(0);
    KTEST_ASSERT_TRUE(page.IsOk());

    // Rendre la trame doit declencher cinq fusions successives et reconstituer
    // le bloc d'ordre 5 d'origine. Si une seule condition de fusion etait fausse
    // — compagnon hors plage, ordre different, drapeau mal pose — la memoire se
    // fragmenterait definitivement.
    buddy.FreeOrder(page.Value(), 0);

    KTEST_EXPECT_EQ(buddy.FreePageCount(), MANAGED_PAGES);
    KTEST_EXPECT_EQ(buddy.FreeBlockCount(5), 1u);
    KTEST_EXPECT_EQ(buddy.LargestFreeOrder(), 5u);
    for (Order order = 0; order < 5; ++order) {
        KTEST_ASSERT_EQ(buddy.FreeBlockCount(order), 0u);
    }
}

REGISTER_TEST(buddy, ordres_et_alignement, aura::kernel::test::Phase::Pma, 23) {
    BootstrapAllocator storage;
    KTEST_ASSERT_TRUE(GiveStorage(storage, 1));

    PageMetadataTable metadata;
    KTEST_ASSERT_TRUE(metadata.Initialise(ManagedRange(), storage).IsOk());

    BuddyAllocator buddy;
    KTEST_ASSERT_TRUE(buddy.Initialise(metadata).IsOk());
    KTEST_ASSERT_TRUE(buddy.Release(ManagedRange()).IsOk());

    // Tout bloc d'ordre n doit etre aligne sur 2^n trames : c'est ce que
    // reclament les tables de traduction et les controleurs DMA, et c'est aussi
    // ce qui rend le calcul du compagnon valide.
    PhysicalPage blocs[4];
    for (Order order = 0; order < 4; ++order) {
        const auto bloc = buddy.AllocateOrder(order);
        KTEST_ASSERT_TRUE(bloc.IsOk());
        KTEST_ASSERT_EQ(bloc.Value().Index() % aura::kernel::memory::PagesInOrder(order), 0u);
        blocs[order] = bloc.Value();
    }

    // Deux blocs distincts ne doivent jamais se recouvrir.
    for (Order left = 0; left < 4; ++left) {
        for (Order right = left + 1; right < 4; ++right) {
            const bool disjoints =
                blocs[left] + aura::kernel::memory::PagesInOrder(left) <= blocs[right] ||
                blocs[right] + aura::kernel::memory::PagesInOrder(right) <= blocs[left];
            KTEST_ASSERT_TRUE(disjoints);
        }
    }

    for (Order order = 0; order < 4; ++order) {
        buddy.FreeOrder(blocs[order], order);
    }
    KTEST_EXPECT_EQ(buddy.FreePageCount(), MANAGED_PAGES);
    KTEST_EXPECT_EQ(buddy.FreeBlockCount(5), 1u);
}

REGISTER_TEST(buddy, epuisement, aura::kernel::test::Phase::Pma, 24) {
    BootstrapAllocator storage;
    KTEST_ASSERT_TRUE(GiveStorage(storage, 1));

    PageMetadataTable metadata;
    KTEST_ASSERT_TRUE(metadata.Initialise(ManagedRange(), storage).IsOk());

    BuddyAllocator buddy;
    KTEST_ASSERT_TRUE(buddy.Initialise(metadata).IsOk());
    KTEST_ASSERT_TRUE(buddy.Release(ManagedRange()).IsOk());

    // Un bloc plus grand que tout ce que la reserve contient.
    const auto trop_grand = buddy.AllocateOrder(6);
    KTEST_ASSERT_TRUE(trop_grand.IsError());
    KTEST_EXPECT_EQ(trop_grand.Error(), MemoryError::OutOfMemory);

    // Au-dela de l'ordre maximal, l'erreur doit etre differente : ce n'est pas
    // un manque de memoire mais une demande que l'allocateur ne sait pas servir.
    const auto hors_bornes = buddy.AllocateOrder(BuddyAllocator::MAX_ORDER + 1);
    KTEST_ASSERT_TRUE(hors_bornes.IsError());
    KTEST_EXPECT_EQ(hors_bornes.Error(), MemoryError::UnsupportedPageSize);

    // Vider entierement la reserve, puis constater qu'il ne reste rien.
    const auto tout = buddy.AllocateOrder(5);
    KTEST_ASSERT_TRUE(tout.IsOk());
    KTEST_EXPECT_EQ(buddy.FreePageCount(), 0u);
    KTEST_EXPECT_TRUE(buddy.AllocatePage().IsError());

    buddy.FreeOrder(tout.Value(), 5);
    KTEST_EXPECT_EQ(buddy.FreePageCount(), MANAGED_PAGES);
}

// ============================================================================
// METADONNEES
// ============================================================================

REGISTER_TEST(metadata, references, aura::kernel::test::Phase::Pma, 30) {
    BootstrapAllocator storage;
    KTEST_ASSERT_TRUE(GiveStorage(storage, 1));

    PageMetadataTable metadata;
    KTEST_ASSERT_TRUE(metadata.Initialise(ManagedRange(), storage).IsOk());

    KTEST_EXPECT_EQ(metadata.Count(), MANAGED_PAGES);
    KTEST_EXPECT_EQ(metadata.FootprintBytes(), MANAGED_PAGES * 16);

    const PhysicalPage page = PhysicalPage::Containing(ManagedRange().Start());
    KTEST_ASSERT_TRUE(metadata.Covers(page));

    // Une trame hors de l'intervalle couvert doit etre signalee, et non provoquer
    // un acces hors bornes.
    KTEST_EXPECT_FALSE(metadata.Covers(page - 1));
    KTEST_EXPECT_FALSE(metadata.Covers(page + MANAGED_PAGES));

    // Toute trame est reservee par defaut : c'est l'allocateur qui la rend
    // distribuable, jamais l'inverse.
    KTEST_EXPECT_TRUE(metadata.HasFlag(page, PageFlag::Reserved));

    // Le compteur de references est le socle du Copy-on-Write : plusieurs
    // espaces d'adressage peuvent partager une trame, qui n'est rendue que
    // lorsque le dernier l'abandonne.
    KTEST_EXPECT_EQ(metadata.References(page), 0u);
    KTEST_EXPECT_EQ(metadata.Acquire(page), 1u);
    KTEST_EXPECT_EQ(metadata.Acquire(page), 2u);
    KTEST_EXPECT_EQ(metadata.References(page), 2u);
    KTEST_EXPECT_EQ(metadata.Release(page), 1u);
    KTEST_EXPECT_EQ(metadata.Release(page), 0u);
}

// ============================================================================
// GESTIONNAIRE COMPLET, SUR LA MEMOIRE REELLE
// ============================================================================

REGISTER_TEST(pma, etat_initial, aura::kernel::test::Phase::Pma, 40) {
    const auto& physical = aura::kernel::memory::PhysicalMemory();

    KTEST_ASSERT_TRUE(physical.IsReady());
    KTEST_EXPECT_GE(physical.TotalPageCount(), 1024u);
    KTEST_EXPECT_LE(physical.FreePageCount(), physical.TotalPageCount());

    // La somme des zones doit egaler le total : une trame comptee deux fois, ou
    // pas du tout, trahirait un decoupage errone de la carte memoire.
    std::uint64_t somme_libre = 0;
    std::uint64_t somme_totale = 0;
    for (std::size_t index = 0; index < aura::kernel::memory::ZONE_COUNT; ++index) {
        const auto zone = static_cast<PhysicalZone>(index);
        somme_libre += physical.FreePageCount(zone);
        somme_totale += physical.TotalPageCount(zone);
    }
    KTEST_EXPECT_EQ(somme_libre, physical.FreePageCount());
    KTEST_EXPECT_EQ(somme_totale, physical.TotalPageCount());

    // Les metadonnees ne doivent pas peser plus que de raison. Se dimensionner
    // sur la borne haute de la carte au lieu des seules regions utilisables
    // couterait ici plusieurs gigaoctets.
    KTEST_EXPECT_LT(physical.OverheadBytes(), 8u * 1024 * 1024);
}

REGISTER_TEST(pma, allocation_reelle, aura::kernel::test::Phase::Pma, 41) {
    auto& physical = aura::kernel::memory::PhysicalMemory();

    const std::uint64_t avant = physical.FreePageCount();

    const auto page = physical.AllocatePage();
    KTEST_ASSERT_TRUE(page.IsOk());
    KTEST_EXPECT_EQ(physical.FreePageCount(), avant - 1);

    // La trame rendue doit etre réellement de la RAM utilisable.
    KTEST_EXPECT_TRUE(physical.Metadata().Covers(page.Value()));

    physical.FreePage(page.Value());
    KTEST_EXPECT_EQ(physical.FreePageCount(), avant);

    // Un bloc contigu, aligne sur sa taille.
    const auto bloc = physical.AllocateOrder(4);
    KTEST_ASSERT_TRUE(bloc.IsOk());
    KTEST_EXPECT_EQ(bloc.Value().Index() % 16, 0u);
    physical.FreeOrder(bloc.Value(), 4);
    KTEST_EXPECT_EQ(physical.FreePageCount(), avant);
}

REGISTER_TEST(pma, contraintes, aura::kernel::test::Phase::Pma, 42) {
    auto& physical = aura::kernel::memory::PhysicalMemory();
    const std::uint64_t avant = physical.FreePageCount();

    // Une borne d'adresse doit etre honoree, sans quoi un controleur DMA
    // ecrirait hors de sa portee — panne silencieuse, et transfert perdu.
    aura::kernel::memory::PhysicalAllocationConstraints bornee{};
    bornee.max_address = PhysicalAddress{4ull * 1024 * 1024 * 1024 - 1};

    const auto page = physical.AllocatePages(1, bornee);
    KTEST_ASSERT_TRUE(page.IsOk());
    KTEST_EXPECT_LE(page.Value().Address(), bornee.max_address);
    physical.FreePage(page.Value());
    KTEST_EXPECT_EQ(physical.FreePageCount(), avant);

    // Un alignement plus severe que la taille du bloc doit etre satisfait en
    // servant un bloc plus grand, et non en echouant ni en rendant une adresse
    // mal alignee.
    aura::kernel::memory::PhysicalAllocationConstraints alignee{};
    alignee.alignment = 64 * 1024;

    const auto bloc = physical.AllocateOrder(0, alignee);
    KTEST_ASSERT_TRUE(bloc.IsOk());
    KTEST_EXPECT_TRUE(bloc.Value().Address().IsAlignedTo(64 * 1024));

    // Seize trames ont ete prises pour honorer l'alignement, pas une seule.
    KTEST_EXPECT_EQ(physical.FreePageCount(), avant - 16);

    // Et la liberation doit rendre les seize, en retrouvant l'ordre reel dans
    // les metadonnees plutot qu'en croyant l'ordre demande.
    physical.FreeOrder(bloc.Value(), 0);
    KTEST_EXPECT_EQ(physical.FreePageCount(), avant);

    // Un alignement qui n'est pas une puissance de deux doit etre refuse.
    aura::kernel::memory::PhysicalAllocationConstraints absurde{};
    absurde.alignment = 3 * 4096;
    const auto refus = physical.AllocateOrder(0, absurde);
    KTEST_ASSERT_TRUE(refus.IsError());
    KTEST_EXPECT_EQ(refus.Error(), MemoryError::InvalidAlignment);
}

REGISTER_TEST(pma, comptage_references, aura::kernel::test::Phase::Pma, 43) {
    auto& physical = aura::kernel::memory::PhysicalMemory();
    const std::uint64_t avant = physical.FreePageCount();

    const auto page = physical.AllocatePage();
    KTEST_ASSERT_TRUE(page.IsOk());

    // Une trame fraichement allouee appartient à un seul detenteur.
    KTEST_EXPECT_EQ(physical.References(page.Value()), 1u);

    // Un second detenteur — ce que produira un fork : la trame est partagee et
    // ne doit surtout pas etre rendue quand le premier l'abandonne.
    physical.Acquire(page.Value());
    KTEST_EXPECT_EQ(physical.References(page.Value()), 2u);

    physical.ReleaseReference(page.Value());
    KTEST_EXPECT_EQ(physical.References(page.Value()), 1u);
    KTEST_EXPECT_EQ(physical.FreePageCount(), avant - 1);

    // Le dernier detenteur parti, la trame retourne a sa zone.
    physical.ReleaseReference(page.Value());
    KTEST_EXPECT_EQ(physical.FreePageCount(), avant);
}
