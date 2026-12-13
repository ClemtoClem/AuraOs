/**
 * @brief Tests de l'allocation paresseuse, du Copy-on-Write et de l'éviction.
 *
 * Deux familles s'y mêlent, et pour une raison :
 *
 * - Les espaces d'adressage détachés ne sont **pas actifs**. On ne peut pas y
 *   déréférencer une adresse virtuelle ; les fautes y sont donc simulées en
 *   appelant HandleFault, et le contenu des pages se lit par la projection
 *   directe. C'est ce qui permet de vérifier les compteurs de références et la
 *   duplication sans risquer d'emporter la machine.
 * - Un seul test emploie l'espace du noyau, qui lui est actif : il écrit
 *   réellement dans une plage paresseuse et laisse le matériel fauter. C'est le
 *   seul qui prouve que la chaîne complète fonctionne.
 */

#include "memory/pma/zone.hpp"
#include "memory/vmm/address_space.hpp"
#include "memory/vmm/kernel_space.hpp"
#include "test/framework.hpp"

namespace {

namespace Attributes = aura::kernel::memory::Attributes;
namespace Page       = aura::kernel::memory::Page;

using aura::kernel::memory::AccessType;
using aura::kernel::memory::BackingKind;
using aura::kernel::memory::FaultReason;
using aura::kernel::memory::MemoryBacking;
using aura::kernel::memory::PageFault;
using aura::kernel::memory::PhysicalPage;
using aura::kernel::memory::SwapSlot;
using aura::kernel::memory::VirtualAddress;
using aura::kernel::memory::VirtualRange;
using aura::kernel::memory::VmaFlag;

using Space = aura::kernel::memory::AddressSpace<arch::Paging>;

/// Adresse de travail, canonique sur les trois architectures — Sv39 compris.
constexpr std::uint64_t SCRATCH = 0x1200'0000;

VirtualRange At(std::uint64_t offset, std::uint64_t pages) {
    return VirtualRange::FromLength(VirtualAddress{SCRATCH + offset},
                                    pages * Page::SIZE);
}

/// Faute simulée : le gestionnaire ne se fie pas à la cause, mais aux tables.
PageFault Fault(VirtualAddress address, AccessType access) {
    PageFault fault{};
    fault.address = address;
    fault.access  = access;
    fault.reason  = FaultReason::Unknown;
    return fault;
}

/// Contenu d'une page, atteint par la projection directe.
std::uint8_t* Bytes(Space& space, VirtualAddress address) {
    const auto physical = space.Translate(address);
    if (physical.IsNone()) {
        return nullptr;
    }
    return aura::kernel::memory::DirectPointer<std::uint8_t>(physical.Unwrap());
}

std::uint32_t References(Space& space, VirtualAddress address) {
    const auto physical = space.Translate(address);
    if (physical.IsNone()) {
        return 0;
    }
    return aura::kernel::memory::PhysicalMemory().Metadata().References(
        PhysicalPage::Containing(physical.Unwrap()));
}

// ----------------------------------------------------------------------------
// Périphérique d'échange de test
// ----------------------------------------------------------------------------

/// Deux pages suffisent : le test n'évince qu'une page à la fois.
constexpr std::size_t SWAP_SLOTS = 2;

/// En .bss, et non dans l'objet : un espace d'adressage vit sur la pile des
/// tests, et huit kilo-octets de plus l'y feraient déborder.
std::uint8_t g_swap_storage[SWAP_SLOTS][Page::SIZE];
bool         g_swap_used[SWAP_SLOTS];

/**
 * @brief Un périphérique d'échange adossé à la RAM.
 *
 * Il ne prouve évidemment rien sur un vrai disque — mais il prouve tout ce que
 * le VMM doit garantir : que le contenu part, que la trame est rendue, que la
 * faute suivante le fait revenir intact, et que le jeton est restitué.
 */
class RamSwap {
public:
    [[nodiscard]] aura::kernel::memory::MemoryResult<SwapSlot> Store(const void* source) {
        for (std::size_t index = 0; index < SWAP_SLOTS; ++index) {
            if (!g_swap_used[index]) {
                memcpy(g_swap_storage[index], source, Page::SIZE);
                g_swap_used[index] = true;
                return aura::kernel::lib::Ok(SwapSlot{index});
            }
        }
        return aura::kernel::lib::Err(aura::kernel::memory::MemoryError::NoSpace);
    }

    [[nodiscard]] aura::kernel::memory::MemoryStatus Load(SwapSlot slot, void* destination) {
        if (!slot.IsValid() || slot.Value() >= SWAP_SLOTS || !g_swap_used[slot.Value()]) {
            return aura::kernel::lib::Err(aura::kernel::memory::MemoryError::NotMapped);
        }
        memcpy(destination, g_swap_storage[slot.Value()], Page::SIZE);
        return {};
    }

    void Discard(SwapSlot slot) {
        if (slot.IsValid() && slot.Value() < SWAP_SLOTS) {
            g_swap_used[slot.Value()] = false;
        }
    }

    static std::size_t UsedSlots() {
        std::size_t used = 0;
        for (bool slot : g_swap_used) {
            used += slot ? 1 : 0;
        }
        return used;
    }
};

using SwapSpace = aura::kernel::memory::AddressSpace<
    arch::Paging, aura::kernel::memory::StaticVmaTable<16>, RamSwap, 4>;

} /* namespace */

// ============================================================================
// ALLOCATION PARESSEUSE
// ============================================================================

REGISTER_TEST(lazy, zone_declaree_sans_trame, aura::kernel::test::Phase::Late, 10) {
    auto& frames = aura::kernel::memory::PhysicalMemory();

    // Deux lignes de base : l'espace consomme ses tables dès sa création, et
    // c'est à la destruction qu'il les rend. Confondre les deux ferait paraître
    // une fuite là où il n'y a qu'une racine de table.
    const std::uint64_t avant_espace = frames.FreePageCount();

    Space space;
    KTEST_ASSERT_TRUE(space.Initialise(frames).IsOk());

    const std::uint64_t avant = frames.FreePageCount();
    const VirtualRange range  = At(0, 16);

    KTEST_ASSERT_TRUE(
        space.MapAt(range, Attributes::KernelData, MemoryBacking::Anonymous(),
                    VmaFlag::None, "paresseuse")
            .IsOk());

    // Seize pages déclarées, et pas une trame consommée : c'est tout l'objet.
    KTEST_EXPECT_EQ(space.AreaCount(), 1u);
    KTEST_EXPECT_EQ(frames.FreePageCount(), avant);
    KTEST_EXPECT_TRUE(space.Translate(range.Start()).IsNone());

    space.Destroy();
    KTEST_EXPECT_EQ(frames.FreePageCount(), avant_espace);
}

REGISTER_TEST(lazy, la_faute_peuple_une_seule_page, aura::kernel::test::Phase::Late, 11) {
    auto& frames = aura::kernel::memory::PhysicalMemory();

    const std::uint64_t avant_espace = frames.FreePageCount();

    Space space;
    KTEST_ASSERT_TRUE(space.Initialise(frames).IsOk());

    const std::uint64_t avant = frames.FreePageCount();
    const VirtualRange range  = At(0, 8);
    KTEST_ASSERT_TRUE(
        space.MapAt(range, Attributes::KernelData, MemoryBacking::Anonymous()).IsOk());

    const VirtualAddress troisieme = range.Start() + 2 * Page::SIZE;
    KTEST_ASSERT_TRUE(space.HandleFault(Fault(troisieme, AccessType::Read)).IsOk());

    // La page touchée existe, ses voisines non.
    KTEST_EXPECT_TRUE(space.Translate(troisieme).IsSome());
    KTEST_EXPECT_TRUE(space.Translate(range.Start()).IsNone());
    KTEST_EXPECT_TRUE(space.Translate(range.Start() + 3 * Page::SIZE).IsNone());

    // Une trame de contenu, plus les tables intermédiaires qu'elle a exigées.
    const std::uint64_t apres_faute = frames.FreePageCount();
    KTEST_EXPECT_LT(apres_faute, avant);

    // Une seconde faute sur une page déjà présente ne doit rien fabriquer :
    // sinon chaque faute parasite coûterait une trame, et la page précédente
    // fuirait en silence.
    (void)space.HandleFault(Fault(troisieme, AccessType::Read));
    KTEST_EXPECT_EQ(frames.FreePageCount(), apres_faute);

    // Une page neuve doit être nulle : sans cela, elle exposerait à son nouveau
    // propriétaire ce que le précédent y avait laissé.
    const std::uint8_t* octets = Bytes(space, troisieme);
    KTEST_ASSERT_NE(octets, nullptr);
    for (std::size_t index = 0; index < 128; ++index) {
        KTEST_ASSERT_EQ(octets[index], std::uint8_t{0});
    }

    space.Destroy();
    KTEST_EXPECT_EQ(frames.FreePageCount(), avant_espace);
}

REGISTER_TEST(lazy, une_faute_hors_zone_est_refusee, aura::kernel::test::Phase::Late, 12) {
    auto& frames = aura::kernel::memory::PhysicalMemory();

    const std::uint64_t avant_espace = frames.FreePageCount();

    Space space;
    KTEST_ASSERT_TRUE(space.Initialise(frames).IsOk());

    // Aucune zone ne couvre l'adresse : le gestionnaire doit refuser, et non
    // fabriquer une page là où personne n'en a déclaré.
    KTEST_EXPECT_TRUE(space.HandleFault(Fault(At(0, 1).Start(), AccessType::Read)).IsError());

    // Une page de garde doit fauter pour toujours : la peupler supprimerait la
    // protection qu'elle incarne.
    const VirtualRange garde = At(0, 1);
    KTEST_ASSERT_TRUE(space
                          .MapAt(garde, Attributes::Guard, MemoryBacking::Anonymous(),
                                 VmaFlag::Guard, "garde")
                          .IsOk());
    KTEST_EXPECT_TRUE(space.HandleFault(Fault(garde.Start(), AccessType::Read)).IsError());
    KTEST_EXPECT_TRUE(space.Translate(garde.Start()).IsNone());

    space.Destroy();
    KTEST_EXPECT_EQ(frames.FreePageCount(), avant_espace);
}

REGISTER_TEST(lazy, support_fichier_sans_source_refuse, aura::kernel::test::Phase::Late, 13) {
    auto& frames = aura::kernel::memory::PhysicalMemory();

    Space space;
    KTEST_ASSERT_TRUE(space.Initialise(frames).IsOk());

    // Une zone projetée sans support est un état incohérent : le gestionnaire
    // de fautes n'aurait rien à qui demander la trame. Il doit le dire, plutôt
    // que de fabriquer une page de zéros qui passerait pour le fichier.
    aura::kernel::memory::MemoryBacking sans_source{};
    sans_source.kind = BackingKind::File;

    const auto status = space.MapAt(At(0, 1), Attributes::KernelData, sans_source,
                                    VmaFlag::Populated, "fichier");
    KTEST_ASSERT_TRUE(status.IsError());
    KTEST_EXPECT_EQ(status.Error(), aura::kernel::memory::MemoryError::InvalidState);
    KTEST_EXPECT_EQ(space.AreaCount(), 0u);

    space.Destroy();
}

// ============================================================================
// COPY-ON-WRITE
// ============================================================================

REGISTER_TEST(cow, le_partage_ne_copie_rien, aura::kernel::test::Phase::Late, 20) {
    auto& frames = aura::kernel::memory::PhysicalMemory();

    Space space;
    KTEST_ASSERT_TRUE(space.Initialise(frames).IsOk());

    const VirtualRange source = At(0, 2);
    KTEST_ASSERT_TRUE(space
                          .MapAt(source, Attributes::KernelData,
                                 MemoryBacking::Anonymous(), VmaFlag::Populated, "source")
                          .IsOk());

    std::uint8_t* origine = Bytes(space, source.Start());
    KTEST_ASSERT_NE(origine, nullptr);
    origine[0] = 0x5A;

    const std::uint64_t avant = frames.FreePageCount();

    const auto copie = space.ShareAsCopyOnWrite(source.Start());
    if (copie.IsError()) {
        KTEST_FAIL("partage refusé : %s", aura::kernel::memory::Describe(copie.Error()));
        return;
    }

    // Partager ne doit consommer aucune trame de données : c'est toute la
    // différence avec une copie. Seules des tables intermédiaires peuvent
    // s'ajouter, jamais des pages de contenu.
    KTEST_EXPECT_GE(frames.FreePageCount() + 2, avant);

    // Les deux zones désignent la même trame, qui a maintenant deux détenteurs.
    const auto physique_source = space.Translate(source.Start());
    const auto physique_copie  = space.Translate(copie.Value().Start());
    KTEST_ASSERT_TRUE(physique_source.IsSome());
    KTEST_ASSERT_TRUE(physique_copie.IsSome());
    KTEST_EXPECT_EQ(physique_source.Unwrap().Value(), physique_copie.Unwrap().Value());
    KTEST_EXPECT_EQ(References(space, source.Start()), std::uint32_t{2});

    // Et le contenu est bien celui de l'original.
    const std::uint8_t* vue = Bytes(space, copie.Value().Start());
    KTEST_ASSERT_NE(vue, nullptr);
    KTEST_EXPECT_EQ(vue[0], std::uint8_t{0x5A});

    // Les deux supports sont devenus Copy-on-Write : sans cela, une écriture du
    // côté de la source modifierait ce que la copie croit posséder.
    auto zone_source = space.FindArea(source.Start());
    KTEST_ASSERT_TRUE(zone_source.IsSome());
    KTEST_EXPECT_EQ(zone_source.Unwrap()->backing.kind, BackingKind::CopyOnWrite);

    space.Destroy();
}

REGISTER_TEST(cow, l_ecriture_duplique_la_page, aura::kernel::test::Phase::Late, 21) {
    auto& frames = aura::kernel::memory::PhysicalMemory();

    Space space;
    KTEST_ASSERT_TRUE(space.Initialise(frames).IsOk());

    const VirtualRange source = At(0, 1);
    KTEST_ASSERT_TRUE(space
                          .MapAt(source, Attributes::KernelData,
                                 MemoryBacking::Anonymous(), VmaFlag::Populated, "source")
                          .IsOk());
    Bytes(space, source.Start())[0] = 0x42;

    const auto copie = space.ShareAsCopyOnWrite(source.Start());
    KTEST_ASSERT_TRUE(copie.IsOk());
    const VirtualAddress vue = copie.Value().Start();

    const auto partagee = space.Translate(vue);
    KTEST_ASSERT_TRUE(partagee.IsSome());
    const std::uint64_t avant = frames.FreePageCount();

    // L'écriture côté copie doit fabriquer une trame neuve.
    KTEST_ASSERT_TRUE(space.HandleFault(Fault(vue, AccessType::Write)).IsOk());

    const auto propre = space.Translate(vue);
    KTEST_ASSERT_TRUE(propre.IsSome());
    KTEST_EXPECT_NE(propre.Unwrap().Value(), partagee.Unwrap().Value());
    KTEST_EXPECT_EQ(frames.FreePageCount(), avant - 1);

    // Le contenu doit avoir suivi, et l'original perdre un détenteur.
    KTEST_EXPECT_EQ(Bytes(space, vue)[0], std::uint8_t{0x42});
    KTEST_EXPECT_EQ(References(space, source.Start()), std::uint32_t{1});

    // Les deux pages sont maintenant indépendantes.
    Bytes(space, vue)[0] = 0x99;
    KTEST_EXPECT_EQ(Bytes(space, source.Start())[0], std::uint8_t{0x42});

    space.Destroy();
}

REGISTER_TEST(cow, le_dernier_detenteur_ne_copie_pas, aura::kernel::test::Phase::Late, 22) {
    auto& frames = aura::kernel::memory::PhysicalMemory();

    Space space;
    KTEST_ASSERT_TRUE(space.Initialise(frames).IsOk());

    const VirtualRange source = At(0, 1);
    KTEST_ASSERT_TRUE(space
                          .MapAt(source, Attributes::KernelData,
                                 MemoryBacking::Anonymous(), VmaFlag::Populated, "source")
                          .IsOk());

    const auto copie = space.ShareAsCopyOnWrite(source.Start());
    KTEST_ASSERT_TRUE(copie.IsOk());

    // La copie écrit : elle se détache, et la source redevient seule détentrice.
    KTEST_ASSERT_TRUE(
        space.HandleFault(Fault(copie.Value().Start(), AccessType::Write)).IsOk());
    KTEST_ASSERT_EQ(References(space, source.Start()), std::uint32_t{1});

    const auto trame = space.Translate(source.Start());
    KTEST_ASSERT_TRUE(trame.IsSome());
    const std::uint64_t avant = frames.FreePageCount();

    // La source écrit à son tour. Il n'y a plus personne à préserver : dupliquer
    // serait du gaspillage pur, indéfiniment répété à chaque écriture.
    KTEST_ASSERT_TRUE(space.HandleFault(Fault(source.Start(), AccessType::Write)).IsOk());

    KTEST_EXPECT_EQ(frames.FreePageCount(), avant);
    const auto apres = space.Translate(source.Start());
    KTEST_ASSERT_TRUE(apres.IsSome());
    KTEST_EXPECT_EQ(apres.Unwrap().Value(), trame.Unwrap().Value());

    space.Destroy();
}

REGISTER_TEST(cow, la_destruction_ne_perd_aucune_trame, aura::kernel::test::Phase::Late, 23) {
    auto& frames = aura::kernel::memory::PhysicalMemory();
    const std::uint64_t avant = frames.FreePageCount();

    {
        Space space;
        KTEST_ASSERT_TRUE(space.Initialise(frames).IsOk());

        const VirtualRange source = At(0, 4);
        KTEST_ASSERT_TRUE(space
                              .MapAt(source, Attributes::KernelData,
                                     MemoryBacking::Anonymous(), VmaFlag::Populated, "s")
                              .IsOk());
        const auto copie = space.ShareAsCopyOnWrite(source.Start());
        KTEST_ASSERT_TRUE(copie.IsOk());

        // Une page dupliquée, trois encore partagées : le compte doit tomber
        // juste dans les deux cas.
        KTEST_ASSERT_TRUE(
            space.HandleFault(Fault(copie.Value().Start(), AccessType::Write)).IsOk());

        space.Destroy();
    }

    // Rien ne doit avoir fui, et rien ne doit avoir été rendu deux fois — une
    // double libération ferait exploser le compte au-delà de sa valeur initiale.
    KTEST_EXPECT_EQ(frames.FreePageCount(), avant);
}

// ============================================================================
// ÉVICTION
// ============================================================================

REGISTER_TEST(swap, aucun_peripherique_par_defaut, aura::kernel::test::Phase::Late, 30) {
    auto& frames = aura::kernel::memory::PhysicalMemory();

    Space space;
    KTEST_ASSERT_TRUE(space.Initialise(frames).IsOk());

    const VirtualRange range = At(0, 1);
    KTEST_ASSERT_TRUE(space
                          .MapAt(range, Attributes::KernelData,
                                 MemoryBacking::Anonymous(), VmaFlag::Populated)
                          .IsOk());

    // NoSwap refuse franchement plutôt que de faire semblant : le noyau n'a ni
    // pilote de bloc ni système de fichiers où ranger une page.
    const auto status = space.Evict(range.Start());
    KTEST_ASSERT_TRUE(status.IsError());
    KTEST_EXPECT_EQ(status.Error(), aura::kernel::memory::MemoryError::NotSupported);
    KTEST_EXPECT_TRUE(space.Translate(range.Start()).IsSome());

    space.Destroy();
}

REGISTER_TEST(swap, aller_retour_conserve_le_contenu, aura::kernel::test::Phase::Late, 31) {
    auto& frames = aura::kernel::memory::PhysicalMemory();

    const std::uint64_t avant_espace = frames.FreePageCount();

    SwapSpace space;
    KTEST_ASSERT_TRUE(space.Initialise(frames).IsOk());

    const VirtualRange range = At(0, 1);
    KTEST_ASSERT_TRUE(space
                          .MapAt(range, Attributes::KernelData,
                                 MemoryBacking::Anonymous(), VmaFlag::Populated, "évincible")
                          .IsOk());

    const auto physique = space.Translate(range.Start());
    KTEST_ASSERT_TRUE(physique.IsSome());
    auto* contenu = aura::kernel::memory::DirectPointer<std::uint8_t>(physique.Unwrap());
    for (std::size_t index = 0; index < 256; ++index) {
        contenu[index] = static_cast<std::uint8_t>(index);
    }

    const std::uint64_t avant = frames.FreePageCount();

    // --- Départ ---
    KTEST_ASSERT_TRUE(space.Evict(range.Start()).IsOk());
    KTEST_EXPECT_TRUE(space.Translate(range.Start()).IsNone());
    KTEST_EXPECT_EQ(space.SwappedCount(), std::size_t{1});
    KTEST_EXPECT_EQ(RamSwap::UsedSlots(), std::size_t{1});
    // La trame est rendue : c'est le seul intérêt de l'opération.
    KTEST_EXPECT_EQ(frames.FreePageCount(), avant + 1);

    // La zone, elle, existe toujours : c'est la page qui est absente, pas la
    // déclaration.
    KTEST_EXPECT_EQ(space.AreaCount(), 1u);

    // --- Retour ---
    KTEST_ASSERT_TRUE(space.HandleFault(Fault(range.Start(), AccessType::Read)).IsOk());
    KTEST_EXPECT_TRUE(space.Translate(range.Start()).IsSome());
    KTEST_EXPECT_EQ(space.SwappedCount(), std::size_t{0});
    // Le jeton doit avoir été rendu, faute de quoi le périphérique se remplirait
    // de pages que plus personne ne réclamera.
    KTEST_EXPECT_EQ(RamSwap::UsedSlots(), std::size_t{0});

    const auto revenue = space.Translate(range.Start());
    KTEST_ASSERT_TRUE(revenue.IsSome());
    const auto* relu = aura::kernel::memory::DirectPointer<const std::uint8_t>(revenue.Unwrap());
    for (std::size_t index = 0; index < 256; ++index) {
        KTEST_ASSERT_EQ(relu[index], static_cast<std::uint8_t>(index));
    }

    space.Destroy();
    KTEST_EXPECT_EQ(frames.FreePageCount(), avant_espace);
}

REGISTER_TEST(swap, la_destruction_rend_les_jetons, aura::kernel::test::Phase::Late, 32) {
    auto& frames = aura::kernel::memory::PhysicalMemory();

    {
        SwapSpace space;
        KTEST_ASSERT_TRUE(space.Initialise(frames).IsOk());

        const VirtualRange range = At(0, 1);
        KTEST_ASSERT_TRUE(space
                              .MapAt(range, Attributes::KernelData,
                                     MemoryBacking::Anonymous(), VmaFlag::Populated)
                              .IsOk());
        KTEST_ASSERT_TRUE(space.Evict(range.Start()).IsOk());
        KTEST_ASSERT_EQ(RamSwap::UsedSlots(), std::size_t{1});

        space.Destroy();
    }

    // Détruire un espace doit rendre ce qu'il occupait sur le périphérique : un
    // jeton oublié est une fuite qu'aucun compte de trames ne révélerait.
    KTEST_EXPECT_EQ(RamSwap::UsedSlots(), std::size_t{0});
}

// ============================================================================
// PROJECTION ANONYME, SUR L'ESPACE ACTIF
// ============================================================================

REGISTER_TEST(mmap, reserve_sans_consommer_puis_faute, aura::kernel::test::Phase::Late, 40) {
    auto& space  = aura::kernel::memory::KernelSpace();
    auto& frames = aura::kernel::memory::PhysicalMemory();

    constexpr std::uint64_t LONGUEUR = 4 * 1024 * 1024;   // 1024 pages
    constexpr std::uint64_t LOIN     = 512;               // page d'une autre table

    // Cycle de chauffe : les tables intermédiaires créées par le premier
    // mappage sont conservées par conception. Sans lui, la ligne de base
    // compterait leur création comme une fuite.
    {
        const auto chauffe = space.Mmap(LONGUEUR, Attributes::KernelData,
                                        VmaFlag::None, "chauffe");
        KTEST_ASSERT_TRUE(chauffe.IsOk());
        auto* premiere = reinterpret_cast<volatile std::uint8_t*>(
            chauffe.Value().Start().Value());
        auto* lointaine = reinterpret_cast<volatile std::uint8_t*>(
            (chauffe.Value().Start() + LOIN * Page::SIZE).Value());
        premiere[0]  = 0;
        lointaine[0] = 0;
        KTEST_ASSERT_TRUE(space.Munmap(chauffe.Value().Start()).IsOk());
    }

    const std::uint64_t avant    = frames.FreePageCount();
    const std::uint64_t resolues = aura::kernel::memory::ResolvedFaultCount();

    // Quatre méga-octets réservés, et pas une trame prise.
    const auto plage = space.Mmap(LONGUEUR, Attributes::KernelData, VmaFlag::None,
                                  "test mmap");
    KTEST_ASSERT_TRUE(plage.IsOk());
    KTEST_EXPECT_EQ(plage.Value().PageCount(), std::uint64_t{1024});
    KTEST_EXPECT_EQ(frames.FreePageCount(), avant);
    KTEST_EXPECT_TRUE(space.Translate(plage.Value().Start()).IsNone());

    // Ici la faute est réelle : l'espace du noyau est actif, et c'est le
    // matériel qui la déclenche. Rien d'autre dans ces tests ne prouve que la
    // chaîne complète — exception, décodage, résolution, reprise — fonctionne.
    auto* octets = reinterpret_cast<volatile std::uint8_t*>(plage.Value().Start().Value());
    octets[0]    = 0xC3;
    KTEST_EXPECT_EQ(octets[0], std::uint8_t{0xC3});

    KTEST_EXPECT_GT(aura::kernel::memory::ResolvedFaultCount(), resolues);
    KTEST_EXPECT_TRUE(space.Translate(plage.Value().Start()).IsSome());

    // Une seule page fabriquée sur les mille vingt-quatre : ses voisines
    // n'existent toujours pas.
    KTEST_EXPECT_EQ(frames.FreePageCount(), avant - 1);
    KTEST_EXPECT_TRUE(space.Translate(plage.Value().Start() + Page::SIZE).IsNone());

    // Cinq cent douze pages plus loin, la même chose.
    auto* loin = reinterpret_cast<volatile std::uint8_t*>(
        (plage.Value().Start() + LOIN * Page::SIZE).Value());
    loin[0] = 0x7E;
    KTEST_EXPECT_EQ(loin[0], std::uint8_t{0x7E});
    KTEST_EXPECT_EQ(frames.FreePageCount(), avant - 2);

    KTEST_ASSERT_TRUE(space.Munmap(plage.Value().Start()).IsOk());
    KTEST_EXPECT_TRUE(space.Translate(plage.Value().Start()).IsNone());
    KTEST_EXPECT_EQ(frames.FreePageCount(), avant);
}