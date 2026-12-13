/**
 * @file test_paging.cpp
 * @brief Tests des backends de pagination.
 *
 * Tout se joue sur une table racine neuve, construite pour l'occasion et
 * detruite ensuite : les tables actives du noyau ne sont jamais modifiees, et un
 * test errone ne peut pas rendre la machine inutilisable.
 *
 * Un dernier test fait exception et interroge les tables *reelles*, celles que
 * le code d'amorçage a baties en assembleur. C'est la seule facon de verifier
 * que le backend lit correctement un format qu'il n'a pas ecrit lui-meme.
 */

#include "arch/current_paging.hpp"
#include "memory/pma/zone.hpp"
#include "memory/vmm/page_table.hpp"
#include "test/framework.hpp"

using aura::kernel::memory::MemoryAttributes;
using aura::kernel::memory::MemoryError;
using aura::kernel::memory::MemoryPermissions;
using aura::kernel::memory::MemoryType;
using aura::kernel::memory::PageTableRoot;
using aura::kernel::memory::PhysicalAddress;
using aura::kernel::memory::Privilege;
using aura::kernel::memory::VirtualAddress;
namespace Attributes = aura::kernel::memory::Attributes;
namespace Page = aura::kernel::memory::Page;

namespace {

    using Paging = arch::Paging;

    /// Adresse virtuelle de travail : canonique sur les trois architectures, y
    /// compris en Sv39 qui n'en offre que 39 bits.
    constexpr std::uint64_t SCRATCH = 0x1000'0000;

    /// Adresse alignee sur un gigaoctet, pour les tests de grandes pages.
    constexpr std::uint64_t SCRATCH_HUGE = 0x4000'0000;

    /// Adresse physique arbitraire mais valide, servant de cible aux mappages.
    /// Aucune ecriture n'y est faite : seules les traductions sont verifiees.
    PhysicalAddress Target() {
        return aura::kernel::memory::PhysicalMemory().Metadata().FirstPage().Address();
    }

} /* namespace */

REGISTER_TEST(paging, capacites, aura::kernel::test::Phase::Vmm, 0) {
    // Le concept est verifie à la compilation par arch/current_paging.hpp ; ce
    // test constate que le backend est bien celui de l'architecture courante.
    KTEST_EXPECT_GE(Paging::LEVELS, 3u);
    KTEST_EXPECT_LE(Paging::LEVELS, 4u);

    // Les trois tailles annoncees par l'architecture doivent etre mappables.
    KTEST_EXPECT_TRUE(Paging::Supports(Page::Small));
    KTEST_EXPECT_TRUE(Paging::Supports(Page::Large));
    KTEST_EXPECT_TRUE(Paging::Supports(Page::Huge));

    // Le nombre de niveaux doit concorder avec les bits d'adresse virtuelle
    // annonces : neuf bits par niveau, plus les douze du decalage de page.
    KTEST_EXPECT_EQ(Paging::LEVELS * 9u + 12u, VirtualAddress::BITS);
}

REGISTER_TEST(paging, cycle_de_vie_racine, aura::kernel::test::Phase::Vmm, 1) {
    auto& frames = aura::kernel::memory::PhysicalMemory();
    const std::uint64_t avant = frames.FreePageCount();

    const auto root = Paging::CreateRoot(frames);
    KTEST_ASSERT_TRUE(root.IsOk());
    KTEST_EXPECT_FALSE(root.Value().IsNull());
    KTEST_EXPECT_TRUE(root.Value().physical.IsAlignedTo(Page::SIZE));
    KTEST_EXPECT_EQ(frames.FreePageCount(), avant - 1);

    // Une racine neuve ne traduit rien.
    KTEST_EXPECT_TRUE(Paging::Translate(root.Value(), VirtualAddress{SCRATCH}).IsNone());

    Paging::DestroyRoot(root.Value(), frames);
    KTEST_EXPECT_EQ(frames.FreePageCount(), avant);
}

REGISTER_TEST(paging, mappage_page_de_base, aura::kernel::test::Phase::Vmm, 2) {
    auto& frames = aura::kernel::memory::PhysicalMemory();
    const std::uint64_t avant = frames.FreePageCount();

    const auto root = Paging::CreateRoot(frames);
    KTEST_ASSERT_TRUE(root.IsOk());

    const VirtualAddress  address = VirtualAddress{SCRATCH};
    const PhysicalAddress target  = Target();

    KTEST_ASSERT_TRUE(
        Paging::Map(root.Value(), address, target, Page::SIZE, Attributes::KernelData,
                    frames)
            .IsOk());

    const auto translated = Paging::Translate(root.Value(), address);
    KTEST_ASSERT_TRUE(translated.IsSome());
    KTEST_EXPECT_EQ(translated.Unwrap().Value(), target.Value());

    // Le decalage dans la page doit etre conserve : c'est ce qui distingue une
    // traduction d'une simple correspondance de numeros de trame.
    const auto milieu = Paging::Translate(root.Value(), address + 0x123);
    KTEST_ASSERT_TRUE(milieu.IsSome());
    KTEST_EXPECT_EQ(milieu.Unwrap().Value(), target.Value() + 0x123);

    // La page suivante n'a pas ete mappee.
    KTEST_EXPECT_TRUE(
        Paging::Translate(root.Value(), address + Page::SIZE).IsNone());

    Paging::DestroyRoot(root.Value(), frames);
    KTEST_EXPECT_EQ(frames.FreePageCount(), avant);
}

REGISTER_TEST(paging, grandes_pages, aura::kernel::test::Phase::Vmm, 3) {
    auto& frames = aura::kernel::memory::PhysicalMemory();
    const std::uint64_t avant = frames.FreePageCount();

    const auto root = Paging::CreateRoot(frames);
    KTEST_ASSERT_TRUE(root.IsOk());

    // Un gigaoctet aligne doit etre mappe par des blocs et non par 262144 pages
    // de base : sans ce choix, l'identity mapping du noyau epuiserait
    // l'allocateur avant d'avoir fini.
    const VirtualAddress  address = VirtualAddress{SCRATCH_HUGE};
    const PhysicalAddress target{SCRATCH_HUGE};
    const std::uint64_t   length = aura::kernel::memory::Bytes(Page::Huge);

    KTEST_ASSERT_TRUE(
        Paging::Map(root.Value(), address, target, length, Attributes::KernelData, frames)
            .IsOk());

    // Le cout doit rester modeste : quelques tables, pas des centaines.
    const std::uint64_t consommees = avant - frames.FreePageCount();
    KTEST_EXPECT_LE(consommees, 8u);

    // La traduction doit fonctionner en tout point du bloc, decalage compris.
    const auto debut = Paging::Translate(root.Value(), address);
    KTEST_ASSERT_TRUE(debut.IsSome());
    KTEST_EXPECT_EQ(debut.Unwrap().Value(), target.Value());

    const std::uint64_t loin = length - 0x1000;
    const auto fin = Paging::Translate(root.Value(), address + loin);
    KTEST_ASSERT_TRUE(fin.IsSome());
    KTEST_EXPECT_EQ(fin.Unwrap().Value(), target.Value() + loin);

    Paging::DestroyRoot(root.Value(), frames);
    KTEST_EXPECT_EQ(frames.FreePageCount(), avant);
}

REGISTER_TEST(paging, attributs, aura::kernel::test::Phase::Vmm, 4) {
    auto& frames = aura::kernel::memory::PhysicalMemory();
    const std::uint64_t avant = frames.FreePageCount();

    const auto root = Paging::CreateRoot(frames);
    KTEST_ASSERT_TRUE(root.IsOk());

    const VirtualAddress address = VirtualAddress{SCRATCH};

    // Code noyau : lisible et executable, jamais inscriptible. C'est la
    // traduction des attributs generiques vers les bits materiels qui est
    // eprouvee ici, et elle differe entierement d'une architecture a l'autre.
    KTEST_ASSERT_TRUE(Paging::Map(root.Value(), address, Target(), Page::SIZE,
                                  Attributes::KernelCode, frames)
                          .IsOk());

    const auto lus = Paging::Query(root.Value(), address);
    KTEST_ASSERT_TRUE(lus.IsSome());
    KTEST_EXPECT_TRUE(IsExecutable(lus.Unwrap().permissions));
    KTEST_EXPECT_FALSE(IsWritable(lus.Unwrap().permissions));
    KTEST_EXPECT_EQ(lus.Unwrap().privilege, Privilege::Kernel);

    // Changer les droits sans changer la cible.
    KTEST_ASSERT_TRUE(
        Paging::Protect(root.Value(), address, Page::SIZE, Attributes::KernelData).IsOk());

    const auto apres = Paging::Query(root.Value(), address);
    KTEST_ASSERT_TRUE(apres.IsSome());
    KTEST_EXPECT_TRUE(IsWritable(apres.Unwrap().permissions));
    KTEST_EXPECT_FALSE(IsExecutable(apres.Unwrap().permissions));

    const auto cible = Paging::Translate(root.Value(), address);
    KTEST_ASSERT_TRUE(cible.IsSome());
    KTEST_EXPECT_EQ(cible.Unwrap().Value(), Target().Value());

    // Les droits utilisateur doivent survivre a l'aller-retour.
    KTEST_ASSERT_TRUE(
        Paging::Protect(root.Value(), address, Page::SIZE, Attributes::UserData).IsOk());
    const auto utilisateur = Paging::Query(root.Value(), address);
    KTEST_ASSERT_TRUE(utilisateur.IsSome());
    KTEST_EXPECT_EQ(utilisateur.Unwrap().privilege, Privilege::User);

    Paging::DestroyRoot(root.Value(), frames);
    KTEST_EXPECT_EQ(frames.FreePageCount(), avant);
}

REGISTER_TEST(paging, suppression, aura::kernel::test::Phase::Vmm, 5) {
    auto& frames = aura::kernel::memory::PhysicalMemory();
    const std::uint64_t avant = frames.FreePageCount();

    const auto root = Paging::CreateRoot(frames);
    KTEST_ASSERT_TRUE(root.IsOk());

    const VirtualAddress address = VirtualAddress{SCRATCH};

    KTEST_ASSERT_TRUE(Paging::Map(root.Value(), address, Target(), 4 * Page::SIZE,
                                  Attributes::KernelData, frames)
                          .IsOk());
    KTEST_ASSERT_TRUE(Paging::Translate(root.Value(), address).IsSome());

    KTEST_ASSERT_TRUE(Paging::Unmap(root.Value(), address, 4 * Page::SIZE).IsOk());

    for (std::uint64_t index = 0; index < 4; ++index) {
        KTEST_ASSERT_TRUE(
            Paging::Translate(root.Value(), address + index * Page::SIZE).IsNone());
    }

    // Une plage deja absente ne doit pas etre une erreur : le demappage est
    // idempotent, ce qui simplifie tous les chemins de nettoyage.
    KTEST_EXPECT_TRUE(Paging::Unmap(root.Value(), address, 4 * Page::SIZE).IsOk());

    Paging::DestroyRoot(root.Value(), frames);
    KTEST_EXPECT_EQ(frames.FreePageCount(), avant);
}

REGISTER_TEST(paging, arguments_invalides, aura::kernel::test::Phase::Vmm, 6) {
    auto& frames = aura::kernel::memory::PhysicalMemory();
    const std::uint64_t avant = frames.FreePageCount();

    const auto root = Paging::CreateRoot(frames);
    KTEST_ASSERT_TRUE(root.IsOk());

    const VirtualAddress address = VirtualAddress{SCRATCH};

    // Adresses non alignees.
    const auto desalignee = Paging::Map(root.Value(), address + 1, Target(), Page::SIZE,
                                        Attributes::KernelData, frames);
    KTEST_ASSERT_TRUE(desalignee.IsError());
    KTEST_EXPECT_EQ(desalignee.Error(), MemoryError::InvalidAlignment);

    // Adresse virtuelle non canonique : sur x86_64 un tel acces ne produit meme
    // pas une faute de page mais une exception distincte.
    const VirtualAddress trou{VirtualAddress::LOW_MAXIMUM + 1};
    const auto non_canonique = Paging::Map(root.Value(), trou, Target(), Page::SIZE,
                                           Attributes::KernelData, frames);
    KTEST_ASSERT_TRUE(non_canonique.IsError());
    KTEST_EXPECT_EQ(non_canonique.Error(), MemoryError::InvalidAddress);

    // Ecraser une traduction existante doit etre refuse : le faire en silence
    // perdrait la trame precedente sans que personne ne le sache.
    KTEST_ASSERT_TRUE(Paging::Map(root.Value(), address, Target(), Page::SIZE,
                                  Attributes::KernelData, frames)
                          .IsOk());
    const auto deja = Paging::Map(root.Value(), address, Target(), Page::SIZE,
                                  Attributes::KernelData, frames);
    KTEST_ASSERT_TRUE(deja.IsError());
    KTEST_EXPECT_EQ(deja.Error(), MemoryError::AlreadyMapped);

    // Proteger une plage non mappee n'a pas de sens.
    const auto absente = Paging::Protect(root.Value(), address + Page::SIZE * 16,
                                         Page::SIZE, Attributes::KernelData);
    KTEST_ASSERT_TRUE(absente.IsError());
    KTEST_EXPECT_EQ(absente.Error(), MemoryError::NotMapped);

    KTEST_ASSERT_TRUE(Paging::Unmap(root.Value(), address, Page::SIZE).IsOk());
    Paging::DestroyRoot(root.Value(), frames);
    KTEST_EXPECT_EQ(frames.FreePageCount(), avant);
}

REGISTER_TEST(paging, tables_reelles, aura::kernel::test::Phase::Vmm, 10) {
    // Les tables actives ont ete baties par le code d'amorçage en assembleur,
    // puis par l'ancienne MMU de la HAL — jamais par ce backend. Les lire
    // correctement prouve que le decodage du format est juste, et pas seulement
    // symetrique de l'encodage.
    const PageTableRoot root = Paging::CurrentRoot();
    KTEST_ASSERT_FALSE(root.IsNull());
    KTEST_EXPECT_TRUE(root.physical.IsAlignedTo(Page::SIZE));

    // Le noyau s'execute en identity mapping : l'adresse virtuelle d'une de ses
    // fonctions doit se traduire en elle-meme.
    const auto probe = reinterpret_cast<std::uint64_t>(&Target);
    const auto traduite = Paging::Translate(root, VirtualAddress{probe});
    KTEST_ASSERT_TRUE(traduite.IsSome());
    KTEST_EXPECT_EQ(traduite.Unwrap().Value(), probe);

    // La memoire physique geree doit l'etre aussi.
    const auto donnee = aura::kernel::memory::PhysicalMemory().Metadata().FirstPage().Address();
    const auto mappee = Paging::Translate(root, VirtualAddress{donnee.Value()});
    KTEST_ASSERT_TRUE(mappee.IsSome());
    KTEST_EXPECT_EQ(mappee.Unwrap().Value(), donnee.Value());
}
