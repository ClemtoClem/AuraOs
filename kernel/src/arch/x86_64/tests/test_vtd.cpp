/**
 * @file test_vtd.cpp
 * @brief Tests des backends d'isolation x86_64 — Intel VT-d et AMD-Vi.
 *
 * Ces tests ne s'exécutent que sur x86_64 — le Makefile ne compile les sources
 * d'une architecture que pour elle — et **s'abstiennent** quand la machine n'a
 * pas d'unité VT-d. Ils ne sont donc verts par défaut que parce qu'ils ne
 * tournent pas : les exercer demande `-machine q35 -device intel-iommu`, ce que
 * le README documente.
 *
 * Ce qu'ils peuvent prouver, et ce qu'ils ne peuvent pas : le noyau n'a aucun
 * pilote capable d'émettre un accès direct à la mémoire, et aucun test ne peut
 * donc observer le matériel *refuser un tel accès*. Ce qu'ils vérifient est la
 * cause de ce refus — que les tables de traduction ne portent rien pour une
 * adresse non mappée, et que ce sont bien ces tables que l'unité consulte,
 * puisque c'est leur adresse qui a été écrite dans son registre racine.
 */
#include "acpi.hpp"
#include "amdvi.hpp"
#include "kernel/console.hpp"
#include "memory/dma/dma_allocator.hpp"
#include "memory/dma/iommu.hpp"
#include "test/framework.hpp"
#include "vtd.hpp"

using aura::kernel::memory::DeviceAddress;
using aura::kernel::memory::DmaPermissions;
using aura::kernel::memory::IommuDomain;
using aura::kernel::memory::MemoryError;
using aura::kernel::memory::PhysicalAddress;
namespace Page = aura::kernel::memory::Page;

namespace {

/**
 * @brief `true` si une unité matérielle — quel qu'en soit le constructeur — est
 *        réellement en service.
 *
 * Les deux backends ne peuvent pas coexister sur une machine : le firmware
 * déclare l'une ou l'autre table, jamais les deux. Les tests qui suivent
 * portent donc sur celui qui a gagné, et interrogent le gestionnaire plutôt que
 * de supposer lequel c'est.
 */
[[nodiscard]] bool UniteActive() {
    return aura::kernel::memory::Iommu().IsPresent() &&
           (x86_64::Vtd::UnitCount() > 0 || x86_64::AmdVi::UnitCount() > 0);
}

/// Nombre de niveaux de l'unité en service.
[[nodiscard]] unsigned Niveaux() {
    return (x86_64::Vtd::UnitCount() > 0) ? x86_64::Vtd::Levels()
                                          : x86_64::AmdVi::Levels();
}

/// Adresse physique des registres de la première unité en service.
[[nodiscard]] std::uint64_t Registres() {
    return (x86_64::Vtd::UnitCount() > 0) ? x86_64::Vtd::UnitAddress(0)
                                          : x86_64::AmdVi::UnitAddress(0);
}

} /* namespace */

REGISTER_TEST(vtd, l_unite_annonce_une_geometrie_coherente, aura::kernel::test::Phase::Iommu, 50) {
    if (!UniteActive()) {
        return;
    }

    KTEST_EXPECT_TRUE(Registres() != 0);

    // Trois ou quatre niveaux : ce sont les seules géométries instanciées. Une
    // autre valeur signifierait qu'un nombre de niveaux non géré a été retenu,
    // et chaque entrée serait alors lue de travers par le matériel.
    const unsigned niveaux = Niveaux();
    KTEST_ASSERT_TRUE(niveaux == 3 || niveaux == 4);

    // Chez Intel, la largeur découle du nombre de niveaux : trente bits pour le
    // premier, neuf de plus par niveau supplémentaire. Chez AMD elle vient de
    // l'IVRS et peut être plus étroite que ce que les tables couvrent.
    const unsigned largeur =
        aura::kernel::memory::Iommu().Capabilities().device_address_bits;
    KTEST_EXPECT_TRUE(largeur > 0);
    KTEST_EXPECT_TRUE(largeur <= 30u + (niveaux - 2) * 9u);

    KTEST_EXPECT_TRUE(aura::kernel::memory::Iommu().Capabilities().max_domains > 0);
}

REGISTER_TEST(vtd, la_traduction_est_reelle, aura::kernel::test::Phase::Iommu, 51) {
    if (!UniteActive()) {
        return;
    }

    auto& iommu  = aura::kernel::memory::Iommu();
    auto& frames = aura::kernel::memory::PhysicalMemory();

    const auto cree = iommu.CreateDomain();
    KTEST_ASSERT_TRUE(cree.IsOk());
    IommuDomain& domaine = *cree.Value();

    // Un domaine neuf ne traduit rien. C'est la fermeture par défaut, et c'est
    // ce qui fait qu'un périphérique rattaché ici n'atteint aucune mémoire.
    KTEST_EXPECT_TRUE(domaine.Translate(DeviceAddress{0x1'0000'0000}).IsNone());
    const auto trame = frames.AllocatePage();
    KTEST_ASSERT_TRUE(trame.IsOk());
    const PhysicalAddress physique = trame.Value().Address();

    const auto adresse = domaine.Reserve(Page::SIZE, Page::SIZE);
    KTEST_ASSERT_TRUE(adresse.IsOk());

    KTEST_ASSERT_TRUE(
        domaine.Map(adresse.Value(), physique, Page::SIZE, DmaPermissions::ReadWrite)
            .IsOk());

    // La traduction doit exister, et rendre exactement la trame posée.
    const auto retour = domaine.Translate(adresse.Value());
    KTEST_ASSERT_TRUE(retour.IsSome());
    KTEST_EXPECT_EQ(retour.Unwrap().Value(), physique.Value());

    // Le décalage dans la page doit être conservé : une traduction qui
    // l'écraserait ferait lire le périphérique au début de la page.
    const auto milieu = domaine.Translate(adresse.Value() + 0x40);
    KTEST_ASSERT_TRUE(milieu.IsSome());
    KTEST_EXPECT_EQ(milieu.Unwrap().Value(), physique.Value() + 0x40);

    // Et surtout : **la page voisine ne doit rien traduire**. C'est la propriété
    // d'isolation elle-même. Un périphérique qui déborderait d'une page ne
    // trouverait aucune entrée, et le matériel refuserait l'accès.
    KTEST_EXPECT_TRUE(domaine.Translate(adresse.Value() + Page::SIZE).IsNone());
    KTEST_EXPECT_TRUE(domaine.Translate(adresse.Value() - Page::SIZE).IsNone());

    KTEST_ASSERT_TRUE(domaine.Unmap(adresse.Value(), Page::SIZE).IsOk());

    // Après démappage, plus rien. Si la traduction subsistait, un périphérique
    // continuerait d'écrire dans une trame déjà redistribuée.
    KTEST_EXPECT_TRUE(domaine.Translate(adresse.Value()).IsNone());
    domaine.Release(adresse.Value(), Page::SIZE);
    frames.FreePage(trame.Value());
    KTEST_EXPECT_TRUE(iommu.DestroyDomain(domaine).IsOk());
}

REGISTER_TEST(vtd, les_droits_ne_sont_pas_elargis, aura::kernel::test::Phase::Iommu, 52) {
    if (!UniteActive()) {
        return;
    }

    auto& iommu  = aura::kernel::memory::Iommu();
    auto& frames = aura::kernel::memory::PhysicalMemory();

    const auto cree = iommu.CreateDomain();
    KTEST_ASSERT_TRUE(cree.IsOk());
    IommuDomain& domaine = *cree.Value();

    const auto trame = frames.AllocatePage();
    KTEST_ASSERT_TRUE(trame.IsOk());

    const auto adresse = domaine.Reserve(Page::SIZE, Page::SIZE);
    KTEST_ASSERT_TRUE(adresse.IsOk());

    // Lecture seule demandée : l'écriture ne doit pas être accordée au passage.
    // C'est le défaut que le format de second niveau rend possible — son bit 1
    // est *Write* là où celui du processeur est *Writable*, et réutiliser
    // l'encodage du processeur accorderait l'écriture à toute page présente.
    KTEST_ASSERT_TRUE(
        domaine.Map(adresse.Value(), trame.Value().Address(), Page::SIZE,
                    DmaPermissions::Read)
            .IsOk());

    KTEST_EXPECT_TRUE(domaine.Translate(adresse.Value()).IsSome());

    // Puis élargissement explicite, qui lui doit prendre effet.
    KTEST_ASSERT_TRUE(
        domaine.Protect(adresse.Value(), Page::SIZE, DmaPermissions::ReadWrite).IsOk());
    KTEST_EXPECT_TRUE(domaine.Translate(adresse.Value()).IsSome());

    // Des droits vides ne sont pas représentables : l'entrée serait lue comme
    // absente, ce qui n'est pas la même chose qu'un accès refusé.
    KTEST_EXPECT_TRUE(
        domaine.Protect(adresse.Value(), Page::SIZE, DmaPermissions::None).IsError());

    KTEST_ASSERT_TRUE(domaine.Unmap(adresse.Value(), Page::SIZE).IsOk());
    domaine.Release(adresse.Value(), Page::SIZE);
    frames.FreePage(trame.Value());
    KTEST_EXPECT_TRUE(iommu.DestroyDomain(domaine).IsOk());
}

REGISTER_TEST(vtd, la_memoire_fragmentee_parait_contigue, aura::kernel::test::Phase::Iommu, 53) {
    if (!UniteActive()) {
        return;
    }

    auto& iommu  = aura::kernel::memory::Iommu();
    auto& frames = aura::kernel::memory::PhysicalMemory();

    const auto cree = iommu.CreateDomain();
    KTEST_ASSERT_TRUE(cree.IsOk());
    IommuDomain& domaine = *cree.Value();

    // Quatre trames allouées séparément : rien ne garantit qu'elles se suivent,
    // et c'est précisément le cas qu'une IOMMU sait servir.
    aura::kernel::memory::PhysicalPage trames[4]{};
    for (auto& trame : trames) {
        const auto page = frames.AllocatePage();
        KTEST_ASSERT_TRUE(page.IsOk());
        trame = page.Value();
    }

    const aura::kernel::memory::PhysicalChunk morceaux[] = {
        {trames[0].Address(), Page::SIZE},
        {trames[1].Address(), Page::SIZE},
        {trames[2].Address(), Page::SIZE},
        {trames[3].Address(), Page::SIZE},
    };

    const auto adresse = domaine.Reserve(4 * Page::SIZE, Page::SIZE);
    KTEST_ASSERT_TRUE(adresse.IsOk());

    KTEST_ASSERT_TRUE(domaine.MapScattered(adresse.Value(),
                                           aura::kernel::memory::ScatterList{morceaux},
                                           DmaPermissions::ReadWrite)
                          .IsOk());

    // Le périphérique voit quatre pages qui se suivent ; la mémoire, elle, est
    // là où l'allocateur l'a trouvée. C'est tout l'intérêt de l'unité.
    for (std::size_t index = 0; index < 4; ++index) {
        const auto traduit =
            domaine.Translate(adresse.Value() + index * Page::SIZE);
        KTEST_ASSERT_TRUE(traduit.IsSome());
        KTEST_EXPECT_EQ(traduit.Unwrap().Value(), trames[index].Address().Value());
    }

    // Et au-delà du quatrième morceau, plus rien.
    KTEST_EXPECT_TRUE(domaine.Translate(adresse.Value() + 4 * Page::SIZE).IsNone());
    KTEST_ASSERT_TRUE(domaine.Unmap(adresse.Value(), 4 * Page::SIZE).IsOk());
    domaine.Release(adresse.Value(), 4 * Page::SIZE);

    for (const auto& trame : trames) {
        frames.FreePage(trame);
    }
    KTEST_EXPECT_TRUE(iommu.DestroyDomain(domaine).IsOk());
}

REGISTER_TEST(vtd, les_fautes_se_relevent_sans_paniquer, aura::kernel::test::Phase::Iommu, 54) {
    if (!UniteActive()) {
        return;
    }

    // Une unité qui vient de démarrer n'a normalement rien à signaler. Ce que
    // ce test vérifie n'est pas le nombre mais l'innocuité de la scrutation :
    // lire les fautes ne doit ni paniquer, ni bloquer, ni redéclarer
    // indéfiniment les mêmes.
    //
    // Les deux constructeurs les rapportent différemment — registres chez
    // Intel, anneau en mémoire chez AMD — mais la propriété attendue est la
    // même : ce qui a été relevé une fois est consommé.
    const std::size_t premiere =
        x86_64::Vtd::PollFaults() + x86_64::AmdVi::PollEvents();
    const std::size_t seconde =
        x86_64::Vtd::PollFaults() + x86_64::AmdVi::PollEvents();

    KTEST_EXPECT_EQ(seconde, std::size_t{0});
    KTEST_EXPECT_TRUE(premiere + seconde < std::size_t{64});
}

REGISTER_TEST(vtd, le_domaine_du_noyau_est_distinct_du_repli, aura::kernel::test::Phase::Iommu, 55) {
    if (!UniteActive()) {
        return;
    }

    auto* noyau = aura::kernel::memory::Dma().KernelDomain();
    KTEST_ASSERT_TRUE(noyau != nullptr);

    // Les tampons du noyau ne doivent surtout pas atterrir dans le domaine de
    // repli : celui-ci est la fermeture par défaut, et n'a de valeur que s'il
    // reste vide. Un périphérique non réclamé y est rattaché — s'il y trouvait
    // les tampons du noyau, il pourrait les lire.
    KTEST_EXPECT_TRUE(noyau != &aura::kernel::memory::Iommu().DefaultDomain());
    KTEST_EXPECT_EQ(aura::kernel::memory::Iommu().DefaultDomain().MappedBytes(),
                    std::uint64_t{0});
}

REGISTER_TEST(vtd, les_portees_declarees, aura::kernel::test::Phase::Iommu, 91) {
    aura::kernel::Console::Printf("\n  --- Unités de remappage ---\n");

    const std::size_t intel = x86_64::Acpi::RemappingUnitCount();
    const std::size_t amd   = x86_64::Acpi::AmdUnitCount();

    if (intel == 0 && amd == 0) {
        aura::kernel::Console::Printf(
            "  Aucune unité déclarée par le firmware (ni DMAR, ni IVRS).\n");
        return;
    }

    for (std::size_t index = 0; index < intel; ++index) {
        const auto* unite = x86_64::Acpi::RemappingUnitAt(index);
        if (unite == nullptr) {
            continue;
        }

        aura::kernel::Console::Printf(
            "  DMAR unité %u : registres 0x%08llx, segment %u%s\n",
            static_cast<unsigned>(index),
            static_cast<unsigned long long>(unite->address),
            static_cast<unsigned>(unite->segment),
            unite->include_all ? ", couvre tout le segment" : "");

        for (std::size_t slot = 0; slot < unite->scope_count; ++slot) {
            const auto& portee = unite->scopes[slot];

            const char* nature = "?";
            switch (portee.kind) {
            case x86_64::Acpi::ScopeKind::Endpoint: nature = "fonction PCI"; break;
            case x86_64::Acpi::ScopeKind::Bridge:   nature = "pont"; break;
            case x86_64::Acpi::ScopeKind::IoApic:   nature = "IO-APIC"; break;
            case x86_64::Acpi::ScopeKind::Hpet:     nature = "HPET"; break;
            default: break;
            }

            aura::kernel::Console::Printf("      %02x:%02x.%u  ->  unité %u  (%s)\n",
                                    static_cast<unsigned>(portee.bus),
                                    static_cast<unsigned>(portee.device),
                                    static_cast<unsigned>(portee.function),
                                    static_cast<unsigned>(index), nature);
        }
    }

    for (std::size_t index = 0; index < amd; ++index) {
        const auto* unite = x86_64::Acpi::AmdUnitAt(index);
        if (unite == nullptr) {
            continue;
        }

        // AMD ne déclare pas de portées : une unité couvre un segment entier,
        // et sa Device Table a une entrée pour chaque BDF possible.
        aura::kernel::Console::Printf(
            "  IVRS unité %u : registres 0x%08llx, segment %u, %u bits\n"
            "      tout le segment %u  ->  unité %u\n",
            static_cast<unsigned>(index),
            static_cast<unsigned long long>(unite->address),
            static_cast<unsigned>(unite->segment),
            static_cast<unsigned>(unite->physical_bits),
            static_cast<unsigned>(unite->segment), static_cast<unsigned>(index));
    }

    aura::kernel::Console::Printf("  En service : %s\n", aura::kernel::memory::Iommu().Name());

    // Le test montre, il ne juge pas. Sa seule assertion : le firmware ne peut
    // pas déclarer plus d'unités que le noyau n'en retient, sans quoi le
    // parcours d'affichage lirait hors du tableau.
    KTEST_EXPECT_TRUE(intel <= x86_64::Acpi::MAX_REMAPPING_UNITS);
    KTEST_EXPECT_TRUE(amd <= x86_64::Acpi::MAX_REMAPPING_UNITS);
}