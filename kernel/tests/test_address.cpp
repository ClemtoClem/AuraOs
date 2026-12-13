/**
 * @file test_address.cpp
 * @brief Tests des types forts d'adresses, des pages et des plages.
 *
 * Ces tests sont deliberement ecrits contre les constantes d'architecture et
 * non contre des valeurs en dur : c'est precisement ce qu'on veut verifier, le
 * fait que rien ne suppose 48 bits d'adresse virtuelle ni 4 Kio de page. Sur
 * RISC-V en Sv39, les memes tests s'exécutent avec 39 bits.
 */

#include "memory/core/address.hpp"
#include "memory/core/memory_attributes.hpp"
#include "memory/core/page.hpp"
#include "memory/core/range.hpp"
#include "test/framework.hpp"

using aura::kernel::memory::PhysicalAddress;
using aura::kernel::memory::PhysicalPage;
using aura::kernel::memory::PhysicalRange;
using aura::kernel::memory::VirtualAddress;
using aura::kernel::memory::VirtualPage;
using aura::kernel::memory::VirtualRange;
namespace Page = aura::kernel::memory::Page;

REGISTER_TEST(address, arithmetique, aura::kernel::test::Phase::Core, 50) {
    constexpr PhysicalAddress base{0x1000};

    KTEST_EXPECT_EQ(base.Value(), 0x1000u);
    KTEST_EXPECT_FALSE(base.IsNull());
    KTEST_EXPECT_TRUE(PhysicalAddress{}.IsNull());

    KTEST_EXPECT_EQ((base + 0x100).Value(), 0x1100u);
    KTEST_EXPECT_EQ((base - 0x100).Value(), 0x0F00u);

    // La soustraction de deux adresses donne une distance, pas une adresse :
    // c'est ce qui empeche d'additionner deux adresses par megarde.
    constexpr PhysicalAddress plus_loin{0x1800};
    KTEST_EXPECT_EQ(plus_loin - base, 0x800u);

    PhysicalAddress mobile{0x2000};
    mobile += 0x10;
    KTEST_EXPECT_EQ(mobile.Value(), 0x2010u);
    mobile -= 0x10;
    KTEST_EXPECT_EQ(mobile.Value(), 0x2000u);

    KTEST_EXPECT_TRUE(base < plus_loin);
    KTEST_EXPECT_TRUE(base <= base);
    KTEST_EXPECT_TRUE(plus_loin > base);
    KTEST_EXPECT_TRUE(base == PhysicalAddress{0x1000});
    KTEST_EXPECT_TRUE(base != plus_loin);
}

REGISTER_TEST(address, alignement, aura::kernel::test::Phase::Core, 51) {
    constexpr PhysicalAddress dans_la_page{0x1234};

    KTEST_EXPECT_FALSE(dans_la_page.IsAlignedTo(Page::SIZE));
    KTEST_EXPECT_TRUE(PhysicalAddress{0x1000}.IsAlignedTo(Page::SIZE));
    KTEST_EXPECT_TRUE(PhysicalAddress{0}.IsAlignedTo(Page::SIZE));

    KTEST_EXPECT_EQ(dans_la_page.AlignDown(Page::SIZE).Value(), 0x1000u);
    KTEST_EXPECT_EQ(dans_la_page.AlignUp(Page::SIZE).Value(), 0x2000u);
    KTEST_EXPECT_EQ(dans_la_page.OffsetIn(Page::SIZE), 0x234u);

    // Une adresse deja alignee ne doit pas etre deplacee par AlignUp : c'est
    // l'erreur classique du « +alignment » systematique.
    constexpr PhysicalAddress alignee{0x2000};
    KTEST_EXPECT_EQ(alignee.AlignUp(Page::SIZE).Value(), 0x2000u);
    KTEST_EXPECT_EQ(alignee.AlignDown(Page::SIZE).Value(), 0x2000u);
    KTEST_EXPECT_EQ(alignee.OffsetIn(Page::SIZE), 0u);

    // L'alignement fonctionne sur autre chose qu'une page.
    KTEST_EXPECT_EQ(PhysicalAddress{0x1001}.AlignUp(16).Value(), 0x1010u);
    KTEST_EXPECT_EQ(PhysicalAddress{0x1001}.AlignDown(16).Value(), 0x1000u);
}

REGISTER_TEST(address, bornes_physiques, aura::kernel::test::Phase::Core, 52) {
    // Toute valeur sur 64 bits n'est pas une adresse physique valide.
    KTEST_EXPECT_TRUE(PhysicalAddress{0}.IsValid());
    KTEST_EXPECT_TRUE(PhysicalAddress{PhysicalAddress::MAXIMUM}.IsValid());

    if constexpr (PhysicalAddress::BITS < 64) {
        KTEST_EXPECT_FALSE(PhysicalAddress{PhysicalAddress::MAXIMUM + 1}.IsValid());
        KTEST_EXPECT_FALSE(PhysicalAddress{~std::uint64_t{0}}.IsValid());
    }

    // La borne doit correspondre au nombre de bits annonce par l'architecture.
    KTEST_EXPECT_GE(PhysicalAddress::BITS, 32u);
    KTEST_EXPECT_LE(PhysicalAddress::BITS, 64u);
}

REGISTER_TEST(address, forme_canonique, aura::kernel::test::Phase::Core, 53) {
    // La moitie basse est canonique jusqu'a LOW_MAXIMUM.
    KTEST_EXPECT_TRUE(VirtualAddress{0}.IsCanonical());
    KTEST_EXPECT_TRUE(VirtualAddress{VirtualAddress::LOW_MAXIMUM}.IsCanonical());
    KTEST_EXPECT_TRUE(VirtualAddress{0}.IsUserSpace());

    // La moitie haute l'est a partir de HIGH_MINIMUM.
    KTEST_EXPECT_TRUE(VirtualAddress{VirtualAddress::HIGH_MINIMUM}.IsCanonical());
    KTEST_EXPECT_TRUE(VirtualAddress{~std::uint64_t{0}}.IsCanonical());
    KTEST_EXPECT_TRUE(VirtualAddress{VirtualAddress::HIGH_MINIMUM}.IsKernelSpace());

    // Le trou entre les deux ne l'est pas. Sur x86_64 un acces à une telle
    // adresse leve #GP et non une faute de page : mieux vaut le detecter avant.
    const VirtualAddress trou{VirtualAddress::LOW_MAXIMUM + 1};
    KTEST_EXPECT_FALSE(trou.IsCanonical());
    KTEST_EXPECT_FALSE(trou.IsValid());

    // Canonicalise doit ramener le trou dans la moitie haute, en propageant le
    // bit de poids fort.
    const VirtualAddress reparee = trou.Canonicalise();
    KTEST_EXPECT_TRUE(reparee.IsCanonical());
    KTEST_EXPECT_TRUE(reparee.IsKernelSpace());

    // Une adresse deja canonique doit rester inchangee.
    KTEST_EXPECT_EQ(VirtualAddress{0x1000}.Canonicalise().Value(), 0x1000u);
}

REGISTER_TEST(page, tailles, aura::kernel::test::Phase::Core, 54) {
    using aura::kernel::memory::Bytes;
    using aura::kernel::memory::PageSize;
    using aura::kernel::memory::Shift;

    KTEST_EXPECT_EQ(Shift(PageSize::Size4KiB), 12u);
    KTEST_EXPECT_EQ(Bytes(PageSize::Size4KiB), 4096u);
    KTEST_EXPECT_EQ(Bytes(PageSize::Size2MiB), 2u * 1024 * 1024);
    KTEST_EXPECT_EQ(Bytes(PageSize::Size1GiB), 1024u * 1024 * 1024);
    KTEST_EXPECT_EQ(aura::kernel::memory::Mask(PageSize::Size4KiB), 4095u);

    // Les trois tailles de l'architecture doivent etre strictement croissantes.
    KTEST_EXPECT_LT(Shift(Page::Small), Shift(Page::Large));
    KTEST_EXPECT_LT(Shift(Page::Large), Shift(Page::Huge));

    KTEST_EXPECT_TRUE(aura::kernel::memory::IsSupported(Page::Small));
    KTEST_EXPECT_TRUE(aura::kernel::memory::IsSupported(Page::Huge));

    KTEST_EXPECT_EQ(Page::SIZE, Bytes(Page::Small));
    KTEST_EXPECT_EQ(aura::kernel::memory::PagesIn(Page::Small), 1u);
    KTEST_EXPECT_EQ(aura::kernel::memory::PagesIn(Page::Large),
                    Bytes(Page::Large) / Page::SIZE);
}

REGISTER_TEST(page, numeros_de_trame, aura::kernel::test::Phase::Core, 55) {
    const PhysicalAddress adresse{Page::SIZE * 5};
    const PhysicalPage    trame = PhysicalPage::Containing(adresse);

    KTEST_EXPECT_EQ(trame.Index(), 5u);
    KTEST_EXPECT_EQ(trame.Address().Value(), adresse.Value());

    // Une adresse au milieu d'une page appartient à la meme trame que son debut.
    KTEST_EXPECT_EQ(PhysicalPage::Containing(adresse + 1).Index(), 5u);
    KTEST_EXPECT_EQ(PhysicalPage::Containing(adresse + Page::SIZE - 1).Index(), 5u);
    KTEST_EXPECT_EQ(PhysicalPage::Containing(adresse + Page::SIZE).Index(), 6u);

    KTEST_EXPECT_EQ((trame + 3).Index(), 8u);
    KTEST_EXPECT_EQ((trame - 2).Index(), 3u);
    KTEST_EXPECT_EQ(PhysicalPage{8} - trame, 3u);
    KTEST_EXPECT_TRUE(trame < PhysicalPage{6});

    // PagesFor arrondit vers le haut : une page partiellement occupee compte.
    KTEST_EXPECT_EQ(aura::kernel::memory::PagesFor(0), 0u);
    KTEST_EXPECT_EQ(aura::kernel::memory::PagesFor(1), 1u);
    KTEST_EXPECT_EQ(aura::kernel::memory::PagesFor(Page::SIZE), 1u);
    KTEST_EXPECT_EQ(aura::kernel::memory::PagesFor(Page::SIZE + 1), 2u);

    // Une page virtuelle construite dans la moitie haute doit rester canonique.
    const VirtualPage haute =
        VirtualPage::Containing(VirtualAddress{VirtualAddress::HIGH_MINIMUM});
    KTEST_EXPECT_TRUE(haute.Address().IsCanonical());
}

REGISTER_TEST(range, bornes, aura::kernel::test::Phase::Core, 56) {
    const auto plage = PhysicalRange::FromLength(PhysicalAddress{0x1000}, 0x1000);

    KTEST_EXPECT_EQ(plage.Start().Value(), 0x1000u);
    KTEST_EXPECT_EQ(plage.End().Value(), 0x2000u);
    KTEST_EXPECT_EQ(plage.Length(), 0x1000u);
    KTEST_EXPECT_EQ(plage.Last().Value(), 0x1FFFu);
    KTEST_EXPECT_FALSE(plage.IsEmpty());

    // La borne de fin est exclue : c'est ce qui rend Length() exact et permet
    // aux plages adjacentes de ne pas se recouvrir.
    KTEST_EXPECT_TRUE(plage.Contains(PhysicalAddress{0x1000}));
    KTEST_EXPECT_TRUE(plage.Contains(PhysicalAddress{0x1FFF}));
    KTEST_EXPECT_FALSE(plage.Contains(PhysicalAddress{0x2000}));
    KTEST_EXPECT_FALSE(plage.Contains(PhysicalAddress{0x0FFF}));

    const auto vide = PhysicalRange::FromLength(PhysicalAddress{0x1000}, 0);
    KTEST_EXPECT_TRUE(vide.IsEmpty());
    KTEST_EXPECT_EQ(vide.Length(), 0u);
    KTEST_EXPECT_FALSE(vide.Contains(PhysicalAddress{0x1000}));
}

REGISTER_TEST(range, recouvrement, aura::kernel::test::Phase::Core, 57) {
    const auto premiere = PhysicalRange::FromBounds(PhysicalAddress{0x1000},
                                                    PhysicalAddress{0x2000});
    const auto adjacente = PhysicalRange::FromBounds(PhysicalAddress{0x2000},
                                                     PhysicalAddress{0x3000});
    const auto chevauche = PhysicalRange::FromBounds(PhysicalAddress{0x1800},
                                                     PhysicalAddress{0x2800});
    const auto incluse = PhysicalRange::FromBounds(PhysicalAddress{0x1200},
                                                   PhysicalAddress{0x1400});

    // Deux plages qui se touchent ne se recouvrent pas : la borne de fin est
    // exclue. C'est l'erreur d'une unite la plus courante d'un allocateur.
    KTEST_EXPECT_FALSE(premiere.Overlaps(adjacente));
    KTEST_EXPECT_TRUE(premiere.Overlaps(chevauche));
    KTEST_EXPECT_TRUE(chevauche.Overlaps(premiere));
    KTEST_EXPECT_TRUE(premiere.Overlaps(incluse));

    KTEST_EXPECT_TRUE(premiere.Contains(incluse));
    KTEST_EXPECT_FALSE(premiere.Contains(chevauche));

    // Une plage vide ne recouvre rien, meme situee a l'interieur d'une autre.
    const auto vide = PhysicalRange::FromLength(PhysicalAddress{0x1500}, 0);
    KTEST_EXPECT_FALSE(premiere.Overlaps(vide));
    KTEST_EXPECT_FALSE(vide.Overlaps(premiere));

    const auto commune = premiere.Intersection(chevauche);
    KTEST_EXPECT_EQ(commune.Start().Value(), 0x1800u);
    KTEST_EXPECT_EQ(commune.End().Value(), 0x2000u);

    KTEST_EXPECT_TRUE(premiere.Intersection(adjacente).IsEmpty());
}

REGISTER_TEST(range, alignement, aura::kernel::test::Phase::Core, 58) {
    // Une plage partielle : de 0x1234 a 0x2ABC.
    const auto brute = PhysicalRange::FromBounds(PhysicalAddress{0x1234},
                                                 PhysicalAddress{0x2ABC});

    // Vers l'exterieur : sert a *reserver*, la plage grandit et contient l'originale.
    const auto reservee = brute.AlignedOutward(Page::SIZE);
    KTEST_EXPECT_EQ(reservee.Start().Value(), 0x1000u);
    KTEST_EXPECT_EQ(reservee.End().Value(), 0x3000u);
    KTEST_EXPECT_TRUE(reservee.Contains(brute));
    KTEST_EXPECT_TRUE(reservee.IsAlignedTo(Page::SIZE));

    // Vers l'interieur : sert a *distribuer*, la plage retrecit et reste incluse.
    const auto distribuable = brute.AlignedInward(Page::SIZE);
    KTEST_EXPECT_EQ(distribuable.Start().Value(), 0x2000u);
    KTEST_EXPECT_EQ(distribuable.End().Value(), 0x2000u);
    KTEST_EXPECT_TRUE(distribuable.IsEmpty());

    // Une plage plus large donne bien des pages entieres a distribuer.
    const auto large = PhysicalRange::FromBounds(PhysicalAddress{0x1234},
                                                 PhysicalAddress{0x5000});
    const auto pages = large.AlignedInward(Page::SIZE);
    KTEST_EXPECT_EQ(pages.Start().Value(), 0x2000u);
    KTEST_EXPECT_EQ(pages.End().Value(), 0x5000u);
    KTEST_EXPECT_EQ(pages.PageCount(), 3u);
}

REGISTER_TEST(attributes, permissions, aura::kernel::test::Phase::Core, 59) {
    using aura::kernel::memory::MemoryPermissions;
    using aura::kernel::memory::MemoryType;
    namespace Attributes = aura::kernel::memory::Attributes;

    KTEST_EXPECT_FALSE(IsReadable(MemoryPermissions::None));
    KTEST_EXPECT_TRUE(IsReadable(MemoryPermissions::Read));
    KTEST_EXPECT_FALSE(IsWritable(MemoryPermissions::Read));
    KTEST_EXPECT_TRUE(IsWritable(MemoryPermissions::ReadWrite));
    KTEST_EXPECT_FALSE(IsExecutable(MemoryPermissions::ReadWrite));
    KTEST_EXPECT_TRUE(IsExecutable(MemoryPermissions::ReadExecute));

    // Les combinaisons usuelles doivent respecter les regles de securite
    // annoncees : le code n'est jamais inscriptible, les donnees jamais
    // executables, et le MMIO ni l'un ni l'autre.
    KTEST_EXPECT_FALSE(IsWritable(Attributes::KernelCode.permissions));
    KTEST_EXPECT_TRUE(IsExecutable(Attributes::KernelCode.permissions));

    KTEST_EXPECT_TRUE(IsWritable(Attributes::KernelData.permissions));
    KTEST_EXPECT_FALSE(IsExecutable(Attributes::KernelData.permissions));

    KTEST_EXPECT_FALSE(IsExecutable(Attributes::DeviceRegisters.permissions));
    KTEST_EXPECT_EQ(Attributes::DeviceRegisters.type, MemoryType::Device);

    // Une page de garde ne doit rien autoriser du tout.
    KTEST_EXPECT_FALSE(IsReadable(Attributes::Guard.permissions));

    // La memoire de peripherique ne se cache jamais et garde l'ordre du programme.
    KTEST_EXPECT_FALSE(IsCacheable(MemoryType::Device));
    KTEST_EXPECT_TRUE(IsStronglyOrdered(MemoryType::Device));
    KTEST_EXPECT_TRUE(IsCacheable(MemoryType::Normal));
    KTEST_EXPECT_FALSE(IsStronglyOrdered(MemoryType::Normal));
}
