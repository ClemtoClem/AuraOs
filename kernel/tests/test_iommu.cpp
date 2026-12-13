/**
 * @file test_iommu.cpp
 * @brief Tests de l'abstraction d'isolation des accès directs à la mémoire.
 *
 * Ces tests sont **indépendants du matériel** : ils vérifient le vocabulaire,
 * l'allocateur d'adresses de périphérique, le cycle de vie des domaines et les
 * règles de rattachement. Ils passent donc à l'identique sur une machine sans
 * IOMMU, et c'est voulu — le jour où un backend matériel s'interpose, un échec
 * ici désignera la couche générique et non le pilote.
 *
 * Les tests qui exigent une unité réelle vivent avec leur backend, et
 * commencent tous par constater sa présence.
 */
#include "dev/pci/pci.hpp"
#include "memory/dma/dma_allocator.hpp"
#include "memory/dma/iommu.hpp"
#include "test/framework.hpp"

using aura::kernel::memory::DeviceAddress;
using aura::kernel::memory::DeviceAddressAllocator;
using aura::kernel::memory::DeviceRange;
using aura::kernel::memory::DeviceStream;
using aura::kernel::memory::DmaDirection;
using aura::kernel::memory::DmaPermissions;
using aura::kernel::memory::IommuDevice;
using aura::kernel::memory::IommuDomain;
using aura::kernel::memory::MemoryError;
using aura::kernel::memory::PhysicalAddress;
using aura::kernel::memory::PhysicalChunk;
using aura::kernel::memory::ScatterList;
namespace Page = aura::kernel::memory::Page;

namespace {

/**
 * @brief Un périphérique que l'unité présente accepte de rattacher.
 *
 * Avec `NoIommu`, n'importe quelle identité fait l'affaire : le repli accepte
 * tout. Avec une unité réelle, non — et c'est voulu. Le firmware déclare
 * quelles fonctions chaque unité couvre, et une identité inventée n'y figure
 * pas : la rattacher réussirait en apparence alors que le matériel, lui, ne
 * filtrerait rien. Les tests prennent donc un périphérique réellement énuméré.
 *
 * @returns `false` si aucun ne convient — machine sans PCI, ou aucune fonction
 *          sous la portée d'une unité. Le test s'abstient alors plutôt que
 *          d'échouer sur une machine qui n'a rien à offrir.
 */
[[nodiscard]] bool PeripheriqueRattachable(IommuDevice& sortie) {
    if (!aura::kernel::memory::Iommu().IsPresent()) {
        sortie = IommuDevice{DeviceStream::FromPci(0, 2, 0, 0), 0, 1};
        return true;
    }

    // Sans pont hôte lié, il n'y a pas d'énumérateur à interroger.
    const auto trouve = aura::kernel::pci::Pci();
    if (trouve.IsNone()) {
        return false;
    }
    auto& bus = *trouve.Value();
    if (!bus.IsReady()) {
        return false;
    }

    for (const auto& fonction : bus) {
        const IommuDevice candidat{fonction.Stream(), 0,
                                   static_cast<std::uint16_t>(fonction.address.Bdf())};

        // Le seul moyen fiable de savoir si l'unité le couvre est de le lui
        // demander : les portées déclarées par le firmware ne sont pas toujours
        // exhaustives, et les relire ici dupliquerait la règle du backend.
        auto& iommu = aura::kernel::memory::Iommu();
        if (iommu.Attach(iommu.DefaultDomain(), candidat).IsOk()) {
            (void)iommu.Detach(iommu.DefaultDomain(), candidat);
            sortie = candidat;
            return true;
        }
    }

    return false;
}

} /* namespace */

// ============================================================================
// Vocabulaire
// ============================================================================
REGISTER_TEST(iommu, les_droits_se_composent, aura::kernel::test::Phase::Iommu, 0) {
    KTEST_EXPECT_TRUE(IsReadable(DmaPermissions::Read));
    KTEST_EXPECT_FALSE(IsWritable(DmaPermissions::Read));
    KTEST_EXPECT_TRUE(IsWritable(DmaPermissions::Write));
    KTEST_EXPECT_FALSE(IsReadable(DmaPermissions::Write));

    KTEST_EXPECT_TRUE((DmaPermissions::Read | DmaPermissions::Write) ==
                      DmaPermissions::ReadWrite);

    // `Covers` est la question que pose tout contrôle d'accès : ce qui est
    // accordé suffit-il à ce qui est demandé ? Elle n'est pas symétrique, et
    // l'écrire à l'envers donnerait une IOMMU qui laisse tout passer.
    KTEST_EXPECT_TRUE(Covers(DmaPermissions::ReadWrite, DmaPermissions::Read));
    KTEST_EXPECT_FALSE(Covers(DmaPermissions::Read, DmaPermissions::ReadWrite));
    KTEST_EXPECT_TRUE(Covers(DmaPermissions::None, DmaPermissions::None));
    KTEST_EXPECT_FALSE(Covers(DmaPermissions::None, DmaPermissions::Read));
}

REGISTER_TEST(iommu, le_sens_dicte_les_droits, aura::kernel::test::Phase::Iommu, 1) {
    // C'est le principe du moindre privilège, rendu mécanique : un tampon que le
    // périphérique se contente de lire ne doit pas lui être accessible en
    // écriture. Déduire les droits du sens supprime la possibilité même
    // d'accorder plus que nécessaire par distraction.
    KTEST_EXPECT_TRUE(PermissionsFor(DmaDirection::ToDevice) == DmaPermissions::Read);
    KTEST_EXPECT_TRUE(PermissionsFor(DmaDirection::FromDevice) == DmaPermissions::Write);
    KTEST_EXPECT_TRUE(PermissionsFor(DmaDirection::Bidirectional) ==
                      DmaPermissions::ReadWrite);

    // Aucun sens de transfert ne doit produire des droits vides : ce serait un
    // mappage qui n'ouvre rien, donc un transfert qui échoue sans raison.
    KTEST_EXPECT_TRUE(PermissionsFor(DmaDirection::ToDevice) != DmaPermissions::None);
}

REGISTER_TEST(iommu, l_identite_pci_se_decode, aura::kernel::test::Phase::Iommu, 2) {
    // Le BDF se code comme le matériel l'émet. Une erreur d'un bit ici route les
    // accès d'un périphérique vers les tables d'un autre — l'isolation tiendrait
    // toujours, mais pas entre les bons.
    const auto stream = DeviceStream::FromPci(0, 0x01, 0x1F, 0x03);
    KTEST_EXPECT_EQ(stream.Bus(), std::uint8_t{0x01});
    KTEST_EXPECT_EQ(stream.Device(), std::uint8_t{0x1F});
    KTEST_EXPECT_EQ(stream.Function(), std::uint8_t{0x03});
    KTEST_EXPECT_EQ(stream.Value(), std::uint32_t{0x01FB});
    KTEST_EXPECT_EQ(stream.Segment(), std::uint16_t{0});

    // Deux segments différents ne se confondent pas, même à BDF identique : une
    // machine à plusieurs domaines PCI en héberge, sous deux unités distinctes.
    KTEST_EXPECT_FALSE(DeviceStream::FromPci(0, 1, 0, 0) ==
                       DeviceStream::FromPci(1, 1, 0, 0));
}

REGISTER_TEST(iommu, une_liste_dispersee_se_mesure, aura::kernel::test::Phase::Iommu, 3) {
    const PhysicalChunk morceaux[] = {
        {PhysicalAddress{0x10'0000}, Page::SIZE},
        {PhysicalAddress{0x74'0000}, 2 * Page::SIZE},
        {PhysicalAddress{0x1A0'0000}, Page::SIZE},
    };
    const ScatterList liste{morceaux};

    KTEST_EXPECT_EQ(liste.Count(), std::size_t{3});
    KTEST_EXPECT_EQ(liste.TotalBytes(), 4u * Page::SIZE);
    KTEST_EXPECT_TRUE(liste.IsAlignedTo(Page::SIZE));

    // Un morceau mal aligné doit se voir : posé tel quel, il ferait déborder la
    // traduction sur la page voisine, que le périphérique n'a pas à voir.
    const PhysicalChunk boiteux[] = {{PhysicalAddress{0x10'0800}, Page::SIZE}};
    KTEST_EXPECT_FALSE(ScatterList{boiteux}.IsAlignedTo(Page::SIZE));

    const ScatterList vide;
    KTEST_EXPECT_TRUE(vide.IsEmpty());
    KTEST_EXPECT_EQ(vide.TotalBytes(), std::uint64_t{0});
}

// ============================================================================
// Allocateur d'adresses de périphérique
// ============================================================================
REGISTER_TEST(iommu, l_allocateur_sert_et_reprend, aura::kernel::test::Phase::Iommu, 10) {
    DeviceAddressAllocator allocateur;
    allocateur.Initialise(DeviceRange::FromLength(DeviceAddress{0x4000'0000},
                                                  1024 * Page::SIZE));

    const std::uint64_t total = allocateur.FreeBytes();
    KTEST_ASSERT_EQ(total, 1024u * Page::SIZE);

    const auto premier = allocateur.Allocate(4 * Page::SIZE, Page::SIZE);
    KTEST_ASSERT_TRUE(premier.IsOk());
    KTEST_EXPECT_EQ(premier.Value().Value(), std::uint64_t{0x4000'0000});
    KTEST_EXPECT_EQ(allocateur.FreeBytes(), total - 4 * Page::SIZE);

    const auto second = allocateur.Allocate(Page::SIZE, Page::SIZE);
    KTEST_ASSERT_TRUE(second.IsOk());

    // Deux allocations vivantes ne doivent jamais se recouvrir : c'est la
    // propriété dont dépend toute l'isolation entre deux tampons d'un même
    // domaine.
    KTEST_EXPECT_TRUE(second.Value() >= premier.Value() + 4 * Page::SIZE);
    allocateur.Free(premier.Value(), 4 * Page::SIZE);
    allocateur.Free(second.Value(), Page::SIZE);

    // Après restitution intégrale, la fenêtre doit être revenue d'un seul
    // tenant : un allocateur qui rend la place sans refusionner se fragmente
    // jusqu'à refuser une demande que son espace libre pourrait servir.
    KTEST_EXPECT_EQ(allocateur.FreeBytes(), total);
    KTEST_EXPECT_EQ(allocateur.FragmentCount(), std::size_t{1});
}

REGISTER_TEST(iommu, l_allocateur_honore_l_alignement, aura::kernel::test::Phase::Iommu, 11) {
    DeviceAddressAllocator allocateur;
    // Fenêtre volontairement mal placée : elle ne commence pas sur un multiple
    // de 2 Mio, ce qui oblige l'allocateur à décaler réellement.
    allocateur.Initialise(DeviceRange::FromLength(DeviceAddress{0x4000'1000},
                                                  4096 * Page::SIZE));

    constexpr std::uint64_t DEUX_MIO = 2ull * 1024 * 1024;
    const auto aligne = allocateur.Allocate(Page::SIZE, DEUX_MIO);
    KTEST_ASSERT_TRUE(aligne.IsOk());
    KTEST_EXPECT_TRUE(aligne.Value().IsAlignedTo(DEUX_MIO));

    // L'espace perdu devant ne doit pas être abandonné : il retourne dans la
    // liste et reste servable.
    const auto petit = allocateur.Allocate(Page::SIZE, Page::SIZE);
    KTEST_ASSERT_TRUE(petit.IsOk());
    KTEST_EXPECT_TRUE(petit.Value() < aligne.Value());

    // Un alignement qui n'est pas une puissance de deux n'a pas de sens.
    const auto absurde = allocateur.Allocate(Page::SIZE, 3);
    KTEST_ASSERT_TRUE(absurde.IsError());
    KTEST_EXPECT_EQ(absurde.Error(), MemoryError::InvalidAlignment);
}

REGISTER_TEST(iommu, l_allocateur_refuse_l_impossible, aura::kernel::test::Phase::Iommu, 12) {
    DeviceAddressAllocator allocateur;
    allocateur.Initialise(DeviceRange::FromLength(DeviceAddress{0x4000'0000},
                                                  16 * Page::SIZE));

    KTEST_EXPECT_TRUE(allocateur.Allocate(0, Page::SIZE).IsError());

    // Plus grand que la fenêtre : refus franc, et non une adresse qui déborde.
    const auto trop = allocateur.Allocate(64 * Page::SIZE, Page::SIZE);
    KTEST_ASSERT_TRUE(trop.IsError());
    KTEST_EXPECT_EQ(trop.Error(), MemoryError::NoSpace);

    // Une demande démesurée ne doit pas passer par débordement d'entier : le
    // calcul se fait sur les bornes, jamais sur `début + taille`.
    const auto demesure = allocateur.Allocate(~std::uint64_t{0} - Page::SIZE, Page::SIZE);
    KTEST_ASSERT_TRUE(demesure.IsError());
    KTEST_EXPECT_EQ(demesure.Error(), MemoryError::NoSpace);

    // Un allocateur non initialisé ne sert rien plutôt que de servir zéro.
    DeviceAddressAllocator vierge;
    const auto rien = vierge.Allocate(Page::SIZE, Page::SIZE);
    KTEST_ASSERT_TRUE(rien.IsError());
    KTEST_EXPECT_EQ(rien.Error(), MemoryError::InvalidState);
}

REGISTER_TEST(iommu, l_adresse_nulle_n_est_jamais_servie, aura::kernel::test::Phase::Iommu, 13) {
    // Une adresse de périphérique nulle doit rester reconnaissable comme
    // invalide, exactement comme un pointeur nul. Si la première page était
    // distribuée, « pas encore alloué » et « alloué tout en bas » deviendraient
    // indiscernables.
    DeviceAddressAllocator allocateur;
    allocateur.Initialise(DeviceRange::FromLength(DeviceAddress{0}, 16 * Page::SIZE));

    const auto premier = allocateur.Allocate(Page::SIZE, Page::SIZE);
    KTEST_ASSERT_TRUE(premier.IsOk());
    KTEST_EXPECT_FALSE(premier.Value().IsNull());
}

REGISTER_TEST(iommu, la_fusion_recolle_les_voisins, aura::kernel::test::Phase::Iommu, 14) {
    DeviceAddressAllocator allocateur;
    allocateur.Initialise(DeviceRange::FromLength(DeviceAddress{0x4000'0000},
                                                  8 * Page::SIZE));

    DeviceAddress pages[8]{};
    for (int index = 0; index < 8; ++index) {
        const auto page = allocateur.Allocate(Page::SIZE, Page::SIZE);
        KTEST_ASSERT_TRUE(page.IsOk());
        pages[index] = page.Value();
    }
    KTEST_EXPECT_EQ(allocateur.FreeBytes(), std::uint64_t{0});

    // Restitution dans le désordre : la fusion doit recoller aussi bien par la
    // gauche que par la droite, et par les deux à la fois.
    const int ordre[8] = {3, 0, 7, 1, 5, 2, 6, 4};
    for (const int index : ordre) {
        allocateur.Free(pages[index], Page::SIZE);
    }

    KTEST_EXPECT_EQ(allocateur.FreeBytes(), 8u * Page::SIZE);
    KTEST_EXPECT_EQ(allocateur.FragmentCount(), std::size_t{1});
}

// ============================================================================
// Gestionnaire et domaines
// ============================================================================
REGISTER_TEST(iommu, le_gestionnaire_est_en_service, aura::kernel::test::Phase::Iommu, 20) {
    auto& iommu = aura::kernel::memory::Iommu();

    KTEST_ASSERT_TRUE(iommu.IsReady());
    KTEST_EXPECT_TRUE(iommu.Name() != nullptr);

    // Le domaine de repli existe toujours, qu'il y ait une unité ou non.
    KTEST_EXPECT_TRUE(iommu.DefaultDomain().IsLive());
    KTEST_EXPECT_EQ(iommu.DefaultDomain().Id(), aura::kernel::memory::DEFAULT_DOMAIN);
    KTEST_EXPECT_TRUE(iommu.LiveDomains() >= std::size_t{1});

    // Et il est **vide**. C'est la fermeture par défaut, et elle n'a de valeur
    // que si rien n'y est jamais mappé : un périphérique que personne n'a
    // réclamé ne doit atteindre aucune mémoire.
    KTEST_EXPECT_EQ(iommu.DefaultDomain().MappedBytes(), std::uint64_t{0});
    KTEST_EXPECT_EQ(iommu.DefaultDomain().DeviceCount(), std::size_t{0});

    // Une unité annonce au moins la page de base ; sans cela elle ne saurait
    // rien mapper du tout.
    KTEST_EXPECT_TRUE(iommu.Capabilities().Supports(Page::SHIFT));
    KTEST_EXPECT_TRUE(iommu.Capabilities().device_address_bits > 0);
}

REGISTER_TEST(iommu, les_domaines_naissent_et_meurent, aura::kernel::test::Phase::Iommu, 21) {
    auto& iommu = aura::kernel::memory::Iommu();
    const std::size_t avant = iommu.LiveDomains();

    const auto cree = iommu.CreateDomain();
    KTEST_ASSERT_TRUE(cree.IsOk());

    IommuDomain& domaine = *cree.Value();
    KTEST_EXPECT_TRUE(domaine.IsLive());
    KTEST_EXPECT_TRUE(domaine.Id() != aura::kernel::memory::DEFAULT_DOMAIN);
    KTEST_EXPECT_EQ(iommu.LiveDomains(), avant + 1);

    // Un domaine neuf est vide : aucune adresse n'y est traduite tant qu'un
    // pilote n'a rien demandé.
    KTEST_EXPECT_EQ(domaine.MappedBytes(), std::uint64_t{0});
    // On doit le retrouver par son identifiant : c'est ainsi qu'une faute
    // matérielle, qui ne porte qu'un numéro, remonte jusqu'à son domaine.
    const auto retrouve = iommu.Find(domaine.Id());
    KTEST_ASSERT_TRUE(retrouve.IsSome());
    KTEST_EXPECT_TRUE(retrouve.Unwrap() == &domaine);

    KTEST_EXPECT_TRUE(iommu.DestroyDomain(domaine).IsOk());
    KTEST_EXPECT_FALSE(domaine.IsLive());
    KTEST_EXPECT_EQ(iommu.LiveDomains(), avant);
    KTEST_EXPECT_TRUE(iommu.Find(domaine.Id()).IsNone());
}

REGISTER_TEST(iommu, le_domaine_de_repli_est_indestructible, aura::kernel::test::Phase::Iommu, 22) {
    auto& iommu = aura::kernel::memory::Iommu();

    // Le détruire laisserait les périphériques non réclamés sans domaine,
    // c'est-à-dire sans isolation du tout.
    const auto refus = iommu.DestroyDomain(iommu.DefaultDomain());
    KTEST_ASSERT_TRUE(refus.IsError());
    KTEST_EXPECT_EQ(refus.Error(), MemoryError::InvalidState);
    KTEST_EXPECT_TRUE(iommu.DefaultDomain().IsLive());
}

REGISTER_TEST(iommu, un_domaine_habite_ne_se_detruit_pas, aura::kernel::test::Phase::Iommu, 23) {
    auto& iommu = aura::kernel::memory::Iommu();

    const auto cree = iommu.CreateDomain();
    KTEST_ASSERT_TRUE(cree.IsOk());
    IommuDomain& domaine = *cree.Value();

    IommuDevice carte{};
    if (!PeripheriqueRattachable(carte)) {
        KTEST_EXPECT_TRUE(iommu.DestroyDomain(domaine).IsOk());
        return;
    }
    KTEST_ASSERT_TRUE(iommu.Attach(domaine, carte).IsOk());
    KTEST_EXPECT_EQ(domaine.DeviceCount(), std::size_t{1});

    // Détacher à la place du pilote masquerait son oubli, et le matériel
    // continuerait de router vers des tables qu'on vient de rendre.
    const auto refus = iommu.DestroyDomain(domaine);
    KTEST_ASSERT_TRUE(refus.IsError());
    KTEST_EXPECT_EQ(refus.Error(), MemoryError::Busy);

    KTEST_EXPECT_TRUE(iommu.Detach(domaine, carte).IsOk());
    KTEST_EXPECT_EQ(domaine.DeviceCount(), std::size_t{0});
    KTEST_EXPECT_TRUE(iommu.DestroyDomain(domaine).IsOk());
}

REGISTER_TEST(iommu, un_peripherique_n_a_qu_un_domaine, aura::kernel::test::Phase::Iommu, 24) {
    auto& iommu = aura::kernel::memory::Iommu();

    const auto premier = iommu.CreateDomain();
    const auto second  = iommu.CreateDomain();
    KTEST_ASSERT_TRUE(premier.IsOk());
    KTEST_ASSERT_TRUE(second.IsOk());

    IommuDevice carte{};
    if (!PeripheriqueRattachable(carte)) {
        KTEST_EXPECT_TRUE(iommu.DestroyDomain(*premier.Value()).IsOk());
        KTEST_EXPECT_TRUE(iommu.DestroyDomain(*second.Value()).IsOk());
        return;
    }

    KTEST_ASSERT_TRUE(iommu.Attach(*premier.Value(), carte).IsOk());

    // Rattacher deux fois au même domaine ne doit rien changer : le matériel ne
    // garde qu'une association par source, et une seconde entrée ferait diverger
    // le compte du noyau de celui du matériel.
    KTEST_EXPECT_TRUE(iommu.Attach(*premier.Value(), carte).IsOk());
    KTEST_EXPECT_EQ(premier.Value()->DeviceCount(), std::size_t{1});

    // Le rattacher ailleurs sans l'avoir détaché doit échouer. Réussir
    // silencieusement laisserait croire à une isolation qui n'aurait pas lieu :
    // le matériel n'aurait retenu que la dernière association.
    const auto conflit = iommu.Attach(*second.Value(), carte);
    KTEST_ASSERT_TRUE(conflit.IsError());
    KTEST_EXPECT_EQ(conflit.Error(), MemoryError::Busy);
    KTEST_EXPECT_EQ(second.Value()->DeviceCount(), std::size_t{0});

    // Détacher ce qui n'est pas rattaché est une erreur, pas un silence.
    const auto absent = iommu.Detach(*second.Value(), carte);
    KTEST_ASSERT_TRUE(absent.IsError());
    KTEST_EXPECT_EQ(absent.Error(), MemoryError::InvalidDevice);

    KTEST_EXPECT_TRUE(iommu.Detach(*premier.Value(), carte).IsOk());
    KTEST_EXPECT_TRUE(iommu.Attach(*second.Value(), carte).IsOk());
    KTEST_EXPECT_TRUE(iommu.Detach(*second.Value(), carte).IsOk());

    KTEST_EXPECT_TRUE(iommu.DestroyDomain(*premier.Value()).IsOk());
    KTEST_EXPECT_TRUE(iommu.DestroyDomain(*second.Value()).IsOk());
}

REGISTER_TEST(iommu, les_domaines_s_epuisent_proprement, aura::kernel::test::Phase::Iommu, 25) {
    auto& iommu = aura::kernel::memory::Iommu();

    IommuDomain* domaines[aura::kernel::memory::MAX_DOMAINS]{};
    std::size_t  obtenus = 0;

    while (obtenus < aura::kernel::memory::MAX_DOMAINS) {
        const auto cree = iommu.CreateDomain();
        if (cree.IsError()) {
            // L'épuisement doit être franc et nommé, non une adresse nulle.
            KTEST_EXPECT_EQ(cree.Error(), MemoryError::NoSpace);
            break;
        }
        domaines[obtenus++] = cree.Value();
    }

    // Le domaine de repli occupe une place : on ne peut donc pas en créer
    // MAX_DOMAINS de plus.
    KTEST_EXPECT_TRUE(obtenus < aura::kernel::memory::MAX_DOMAINS);
    KTEST_EXPECT_TRUE(obtenus > std::size_t{0});

    for (std::size_t index = 0; index < obtenus; ++index) {
        KTEST_EXPECT_TRUE(iommu.DestroyDomain(*domaines[index]).IsOk());
    }

    // Et la place doit être réellement rendue, sinon le noyau s'étranglerait
    // après quelques créations et destructions.
    const auto apres = iommu.CreateDomain();
    KTEST_ASSERT_TRUE(apres.IsOk());
    KTEST_EXPECT_TRUE(iommu.DestroyDomain(*apres.Value()).IsOk());
}

// ============================================================================
// Traduction : ce que la couche générique refuse avant même le backend
// ============================================================================
REGISTER_TEST(iommu, les_demandes_mal_formees_sont_refusees, aura::kernel::test::Phase::Iommu, 30) {
    auto& iommu = aura::kernel::memory::Iommu();

    const auto cree = iommu.CreateDomain();
    KTEST_ASSERT_TRUE(cree.IsOk());
    IommuDomain& domaine = *cree.Value();

    const DeviceAddress   adresse{0x1'0000'0000};
    const PhysicalAddress trame{0x20'0000};

    // Taille nulle : rien à faire, donc rien à accepter.
    KTEST_EXPECT_EQ(domaine.Map(adresse, trame, 0, DmaPermissions::ReadWrite).Error(),
                    MemoryError::InvalidRange);

    // Adresse de périphérique non alignée : le matériel ne sait pas traduire
    // plus finement qu'une page, et arrondir en silence rendrait visible au
    // périphérique le reste de la page, que personne ne lui a accordé.
    KTEST_EXPECT_EQ(
        domaine.Map(adresse + 1, trame, Page::SIZE, DmaPermissions::ReadWrite).Error(),
        MemoryError::InvalidAlignment);

    // Longueur non multiple d'une page : même raison.
    KTEST_EXPECT_EQ(
        domaine.Map(adresse, trame, Page::SIZE + 8, DmaPermissions::ReadWrite).Error(),
        MemoryError::InvalidAlignment);

    // Adresse physique non alignée.
    KTEST_EXPECT_EQ(
        domaine.Map(adresse, trame + 8, Page::SIZE, DmaPermissions::ReadWrite).Error(),
        MemoryError::InvalidAlignment);

    // Droits vides : le mappage n'ouvrirait rien tout en consommant une entrée
    // de table. C'est toujours une erreur d'appel, jamais une intention — pour
    // interdire un accès, il suffit de ne pas mapper.
    KTEST_EXPECT_EQ(domaine.Map(adresse, trame, Page::SIZE, DmaPermissions::None).Error(),
                    MemoryError::InvalidArgument);

    KTEST_EXPECT_TRUE(iommu.DestroyDomain(domaine).IsOk());
}

REGISTER_TEST(iommu, un_domaine_mort_ne_traduit_rien, aura::kernel::test::Phase::Iommu, 31) {
    // Un domaine qui n'a jamais été créé ne doit ni mapper ni traduire. Sans ce
    // garde-fou, une erreur de cycle de vie écrirait dans des tables inexistantes.
    IommuDomain orphelin;
    KTEST_EXPECT_FALSE(orphelin.IsLive());
    KTEST_EXPECT_EQ(orphelin.Map(DeviceAddress{0x1'0000'0000},
                                 PhysicalAddress{0x20'0000}, Page::SIZE,
                                 DmaPermissions::Read)
                        .Error(),
                    MemoryError::InvalidState);
    KTEST_EXPECT_EQ(orphelin.Unmap(DeviceAddress{0x1'0000'0000}, Page::SIZE).Error(),
                    MemoryError::InvalidState);
    KTEST_EXPECT_TRUE(orphelin.Translate(DeviceAddress{0x1'0000'0000}).IsNone());
    KTEST_EXPECT_FALSE(orphelin.Contains(DeviceAddress{0x1'0000'0000}));
    KTEST_EXPECT_TRUE(orphelin.Flush().IsError());
}

REGISTER_TEST(iommu, la_reservation_arrondit_a_la_page, aura::kernel::test::Phase::Iommu, 32) {
    auto& iommu = aura::kernel::memory::Iommu();

    const auto cree = iommu.CreateDomain();
    KTEST_ASSERT_TRUE(cree.IsOk());
    IommuDomain& domaine = *cree.Value();

    // Un pilote qui demande cent octets obtient une page entière : servir une
    // adresse au milieu d'une page rendrait le reste de cette page visible du
    // périphérique.
    const auto petite = domaine.Reserve(100, 1);
    KTEST_ASSERT_TRUE(petite.IsOk());
    KTEST_EXPECT_TRUE(petite.Value().IsAlignedTo(Page::SIZE));

    const auto suivante = domaine.Reserve(100, 1);
    KTEST_ASSERT_TRUE(suivante.IsOk());
    KTEST_EXPECT_TRUE(suivante.Value() != petite.Value());

    // Les deux réservations ne doivent pas partager de page.
    const std::uint64_t ecart = (suivante.Value() > petite.Value())
                                    ? (suivante.Value() - petite.Value())
                                    : (petite.Value() - suivante.Value());
    KTEST_EXPECT_TRUE(ecart >= Page::SIZE);

    domaine.Release(petite.Value(), 100);
    domaine.Release(suivante.Value(), 100);

    KTEST_EXPECT_TRUE(iommu.DestroyDomain(domaine).IsOk());
}

REGISTER_TEST(iommu, un_peripherique_hors_portee_est_refuse, aura::kernel::test::Phase::Iommu, 26) {
    auto& iommu = aura::kernel::memory::Iommu();
    if (!iommu.IsPresent()) {
        return;
        // Le repli accepte tout : il n'y a rien à refuser.
    }
    // Un périphérique qu'aucune unité ne couvre ne peut pas être isolé.
    // Accepter le rattachement laisserait croire à une protection que le
    // matériel n'applique pas — le mensonge exact que la fermeture par défaut
    // interdit.
    //
    // Le segment sert de critère, et non le BDF : les deux constructeurs ne
    // délimitent pas leurs unités de la même façon. Intel déclare des portées
    // de périphériques, et un BDF absent de la liste n'est couvert par personne ;
    // AMD, lui, donne à chaque unité un segment entier, et tout BDF de ce
    // segment lui appartient. Un segment que le firmware n'a jamais déclaré est
    // hors de portée dans les deux cas.
    const IommuDevice fantome{DeviceStream::FromPci(0xFFFE, 0xFE, 0x1F, 0x07), 0,
                              0xFFFF};

    const auto refus = iommu.Attach(iommu.DefaultDomain(), fantome);
    KTEST_ASSERT_TRUE(refus.IsError());
    KTEST_EXPECT_EQ(refus.Error(), MemoryError::InvalidDevice);
    KTEST_EXPECT_EQ(iommu.DefaultDomain().DeviceCount(), std::size_t{0});
}

REGISTER_TEST(iommu, les_fautes_se_comptent_sans_paniquer, aura::kernel::test::Phase::Iommu, 40) {
    auto& iommu = aura::kernel::memory::Iommu();
    const std::uint64_t avant = iommu.FaultCount();

    // Une faute d'IOMMU n'est pas un bogue du noyau : c'est la preuve que
    // l'isolation a fonctionné. Un périphérique a voulu sortir de son domaine et
    // en a été empêché. Paniquer offrirait à n'importe quelle carte fautive le
    // moyen d'arrêter la machine.
    const aura::kernel::memory::DmaFault faute{
        DeviceStream::FromPci(0, 4, 0, 0),
        DeviceAddress{0xDEAD'B000},
        aura::kernel::memory::DmaAccess::Write,
        aura::kernel::memory::DmaFaultReason::NotMapped,
    };
    iommu.ReportFault(faute);

    KTEST_EXPECT_EQ(iommu.FaultCount(), avant + 1);
    KTEST_EXPECT_EQ(iommu.LastFault().address.Value(), std::uint64_t{0xDEAD'B000});
    KTEST_EXPECT_TRUE(iommu.LastFault().device == faute.device);
}