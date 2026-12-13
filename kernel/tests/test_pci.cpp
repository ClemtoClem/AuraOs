/**
 * @file test_pci.cpp
 * @brief Tests de l'énumération du bus PCI.
 *
 * Une partie de ces tests est **arithmétique** — l'encodage d'une adresse, la
 * cohérence d'un BAR — et ne dépend d'aucune machine. L'autre interroge le bus
 * réel, et doit donc rester vraie sur les trois plateformes émulées, qui
 * n'exposent ni le même nombre de périphériques ni le même mécanisme d'accès.
 *
 * Le principe suivi partout : n'affirmer que ce qui est vrai **par
 * construction**. « Il y a six fonctions » serait un test de QEMU, pas du
 * noyau ; « aucune fonction énumérée ne porte l'identifiant d'absence » est une
 * propriété de l'énumérateur, et elle casserait si celui-ci retenait des
 * fantômes.
 */
#include "dev/pci/pci.hpp"
#include "kernel/console.hpp"
#include "memory/dma/iommu.hpp"
#include "test/framework.hpp"

using aura::kernel::pci::ConfigMechanism;
using aura::kernel::pci::PciAddress;
using aura::kernel::pci::PciBar;
using aura::kernel::pci::PciDevice;
namespace Register = aura::kernel::pci::Register;

// ============================================================================
// Arithmétique d'adressage
// ============================================================================
REGISTER_TEST(pci, l_adresse_se_code_comme_le_materiel, aura::kernel::test::Phase::Pci, 0) {
    const PciAddress address{0, 0x03, 0x1F, 0x06};

    KTEST_EXPECT_EQ(address.Bus(), std::uint8_t{0x03});
    KTEST_EXPECT_EQ(address.Device(), std::uint8_t{0x1F});
    KTEST_EXPECT_EQ(address.Function(), std::uint8_t{0x06});

    // Cinq bits de périphérique, trois de fonction : c'est l'octet que le pont
    // hôte attend, et l'octet bas du BDF que l'IOMMU lira.
    KTEST_EXPECT_EQ(address.DeviceFunction(), std::uint8_t{0xFE});
    KTEST_EXPECT_EQ(address.Bdf(), std::uint16_t{0x03FE});

    // Les champs sont tronqués à leur largeur plutôt que de déborder sur le
    // voisin : un appelant distrait obtient une adresse fausse mais bornée, et
    // non l'adresse d'un autre périphérique.
    const PciAddress deborde{0, 0, 0xFF, 0xFF};
    KTEST_EXPECT_EQ(deborde.Device(), std::uint8_t{0x1F});
    KTEST_EXPECT_EQ(deborde.Function(), std::uint8_t{0x07});
}

REGISTER_TEST(pci, l_identite_iommu_suit_l_adresse, aura::kernel::test::Phase::Pci, 1) {
    // C'est le raccord entre les deux sous-systèmes : ce que le bus appelle une
    // adresse, l'IOMMU l'appelle un flux. Un décalage ici enverrait les accès
    // d'un périphérique dans les tables d'un autre — l'isolation tiendrait,
    // mais pas entre les bons.
    PciDevice device{};
    device.address = PciAddress{1, 0x02, 0x1D, 0x05};

    const auto stream = device.Stream();
    KTEST_EXPECT_EQ(stream.Segment(), std::uint16_t{1});
    KTEST_EXPECT_EQ(stream.Bus(), std::uint8_t{0x02});
    KTEST_EXPECT_EQ(stream.Device(), std::uint8_t{0x1D});
    KTEST_EXPECT_EQ(stream.Function(), std::uint8_t{0x05});
    KTEST_EXPECT_EQ(static_cast<std::uint16_t>(stream.Value()), device.address.Bdf());
}

// ============================================================================
// État du bus
// ============================================================================
REGISTER_TEST(pci, le_bus_est_dans_un_etat_coherent, aura::kernel::test::Phase::Pci, 10) {
    // Sans pont hôte lié, il n'y a pas d'énumérateur à interroger.
    const auto trouve = aura::kernel::pci::Pci();
    if (trouve.IsNone()) {
        return;
    }
    auto& bus = *trouve.Value();

    if (!bus.IsReady()) {
        // Une machine sans PCI est une machine valide. Elle ne doit simplement
        // rien prétendre avoir trouvé.
        KTEST_EXPECT_EQ(bus.DeviceCount(), std::size_t{0});
        KTEST_EXPECT_EQ(bus.SegmentCount(), std::size_t{0});
        return;
    }

    KTEST_EXPECT_TRUE(bus.SegmentCount() >= std::size_t{1});
    KTEST_EXPECT_TRUE(bus.SegmentAt(0).IsReady());
    KTEST_EXPECT_TRUE(bus.SegmentAt(0).Mechanism() != ConfigMechanism::None);

    // Le tableau est borné. Un écart entre ce qui a été vu et ce qui a été
    // retenu signifierait une machine plus grande que le tableau — ce qu'il
    // vaut mieux savoir que de croire la machine plus petite qu'elle n'est.
    KTEST_EXPECT_EQ(bus.SeenCount(), bus.DeviceCount());
    KTEST_EXPECT_TRUE(bus.DeviceCount() <= aura::kernel::pci::MAX_DEVICES);
}

REGISTER_TEST(pci, aucun_fantome_n_est_retenu, aura::kernel::test::Phase::Pci, 11) {
    // Sans pont hôte lié, il n'y a pas d'énumérateur à interroger.
    const auto trouve = aura::kernel::pci::Pci();
    if (trouve.IsNone()) {
        return;
    }
    auto& bus = *trouve.Value();
    if (!bus.IsReady()) {
        return;
    }

    // Le bus répond 0xFFFF là où personne n'écoute, faute de quelqu'un pour
    // tirer les lignes de données vers le bas. Un énumérateur qui ne teste pas
    // cette valeur retient 256 fonctions imaginaires par bus.
    for (const PciDevice& device : bus) {
        KTEST_ASSERT_TRUE(device.IsValid());
        KTEST_EXPECT_TRUE(device.vendor != aura::kernel::pci::INVALID_VENDOR);
        KTEST_EXPECT_TRUE(device.header_type <= aura::kernel::pci::HeaderType::CARDBUS);
    }
}

REGISTER_TEST(pci, chaque_fonction_est_unique, aura::kernel::test::Phase::Pci, 12) {
    // Sans pont hôte lié, il n'y a pas d'énumérateur à interroger.
    const auto trouve = aura::kernel::pci::Pci();
    if (trouve.IsNone()) {
        return;
    }
    auto& bus = *trouve.Value();
    if (!bus.IsReady()) {
        return;
    }

    // Un doublon trahirait soit un bus descendu deux fois — le garde-fou des
    // bus visités serait alors inopérant — soit deux fenêtres déclarées pour le
    // même segment.
    for (std::size_t left = 0; left < bus.DeviceCount(); ++left) {
        for (std::size_t right = left + 1; right < bus.DeviceCount(); ++right) {
            KTEST_EXPECT_FALSE(bus.DeviceAt(left).address == bus.DeviceAt(right).address);
        }
    }
}

REGISTER_TEST(pci, le_pont_hote_repond, aura::kernel::test::Phase::Pci, 13) {
    // Sans pont hôte lié, il n'y a pas d'énumérateur à interroger.
    const auto trouve = aura::kernel::pci::Pci();
    if (trouve.IsNone()) {
        return;
    }
    auto& bus = *trouve.Value();
    if (!bus.IsReady() || bus.DeviceCount() == 0) {
        return;
    }

    // La fonction 00:00.0 existe sur toute machine qui a un bus PCI : c'est le
    // pont hôte lui-même. Son absence signifierait que l'énumération n'a pas
    // atteint le bus, et non que la machine n'en a pas.
    const auto racine = bus.Find(PciAddress{bus.SegmentAt(0).Segment(),
                                            bus.SegmentAt(0).BusStart(), 0, 0});
    KTEST_ASSERT_TRUE(racine.IsSome());
    KTEST_EXPECT_TRUE(racine.Unwrap()->IsValid());

    // Et une recherche d'adresse inexistante doit rendre `NONE`, pas le premier
    // venu.
    KTEST_EXPECT_TRUE(bus.Find(PciAddress{0xFFFF, 0xFF, 0x1F, 0x07}).IsNone());}

// ============================================================================
// Registres d'adresse de base
// ============================================================================
REGISTER_TEST(pci, les_fenetres_sont_bien_formees, aura::kernel::test::Phase::Pci, 20) {
    // Sans pont hôte lié, il n'y a pas d'énumérateur à interroger.
    const auto trouve = aura::kernel::pci::Pci();
    if (trouve.IsNone()) {
        return;
    }
    auto& bus = *trouve.Value();
    if (!bus.IsReady()) {
        return;
    }

    for (const PciDevice& device : bus) {
        for (const PciBar& bar : device.bars) {
            if (!bar.IsValid()) {
                continue;
            }

            // Une fenêtre PCI est toujours une puissance de deux : sa taille se
            // déduit du plus bas bit que le périphérique a gardé, et un tel bit
            // isolé ne peut valoir que cela. Une taille qui n'en serait pas une
            // dirait que le décodage s'est trompé.
            KTEST_EXPECT_EQ(bar.size & (bar.size - 1), std::uint64_t{0});
            // Et elle est alignée sur sa propre taille : le matériel n'a pas les
            // bits pour exprimer autre chose.
            KTEST_EXPECT_EQ(bar.base & (bar.size - 1), std::uint64_t{0});
            // Un pont n'a pas six BAR : les lire comme tels donnerait des
            // fenêtres imaginaires prises dans ses registres de translation.
            KTEST_EXPECT_FALSE(device.IsBridge());
        }
    }
}

REGISTER_TEST(pci, le_sondage_ne_laisse_pas_de_trace, aura::kernel::test::Phase::Pci, 21) {
    // Sans pont hôte lié, il n'y a pas d'énumérateur à interroger.
    const auto trouve = aura::kernel::pci::Pci();
    if (trouve.IsNone()) {
        return;
    }
    auto& bus = *trouve.Value();
    if (!bus.IsReady()) {
        return;
    }

    // Dimensionner un BAR consiste à y écrire des uns. C'est destructif, et la
    // valeur d'origine doit être remise — sinon le périphérique décoderait à une
    // adresse absurde et recouvrirait ce qui s'y trouve. Relire le registre
    // maintenant est la seule preuve que la restauration a bien eu lieu.
    for (const PciDevice& device : bus) {
        const auto* config = bus.ConfigFor(device.address);
        if (config == nullptr) {
            continue;
        }

        for (std::size_t index = 0; index < aura::kernel::pci::MAX_BARS; ++index) {
            const PciBar& bar = device.bars[index];
            if (!bar.IsValid() || bar.kind != aura::kernel::pci::BarKind::Memory32) {
                continue;
   // Un BAR 64 bits tient sur deux registres.
            }
            const auto brut = config->Read32(
                device.address,
                static_cast<std::uint16_t>(Register::BAR0 + index * 4));
            KTEST_ASSERT_TRUE(brut.IsSome());
            KTEST_EXPECT_EQ(static_cast<std::uint64_t>(brut.Unwrap() & ~0xFu), bar.base);
        }
    }
}

// ============================================================================
// Accès à l'espace de configuration
// ============================================================================
REGISTER_TEST(pci, les_acces_mal_formes_sont_refuses, aura::kernel::test::Phase::Pci, 30) {
    // Sans pont hôte lié, il n'y a pas d'énumérateur à interroger.
    const auto trouve = aura::kernel::pci::Pci();
    if (trouve.IsNone()) {
        return;
    }
    auto& bus = *trouve.Value();
    if (!bus.IsReady() || bus.DeviceCount() == 0) {
        return;
    }

    const auto& config  = bus.SegmentAt(0);
    const PciAddress racine{config.Segment(), config.BusStart(), 0, 0};

    // Au-delà de la fenêtre : `NONE`, et non `0xFFFF`. Les deux se
    // confondraient — 0xFFFF est aussi ce que répond un emplacement vide — et
    // l'appelant ne saurait pas s'il a posé une mauvaise question ou reçu une
    // réponse honnête.
    KTEST_EXPECT_TRUE(config.Read32(racine, config.ConfigSize()).IsNone());
    KTEST_EXPECT_TRUE(config.Read16(racine, config.ConfigSize()).IsNone());

    // Un mot de 32 bits à un décalage impair : le pont hôte ignore les bits bas
    // de l'adresse et rendrait silencieusement le registre aligné qui précède.
    KTEST_EXPECT_TRUE(config.Read32(racine, 2).IsNone());
    KTEST_EXPECT_TRUE(config.Read16(racine, 1).IsNone());

    // Un segment qui n'est pas le sien ne le concerne pas.
    KTEST_EXPECT_FALSE(config.Covers(PciAddress{0xFFFF, 0, 0, 0}));
    // Les accès bien formés, eux, doivent passer.
    KTEST_EXPECT_TRUE(config.Read32(racine, 0).IsSome());
    KTEST_EXPECT_TRUE(config.Read16(racine, Register::VENDOR_ID).IsSome());
    KTEST_EXPECT_TRUE(config.Read8(racine, Register::REVISION).IsSome());
}

REGISTER_TEST(pci, l_etendue_suit_le_mecanisme, aura::kernel::test::Phase::Pci, 31) {
    // Sans pont hôte lié, il n'y a pas d'énumérateur à interroger.
    const auto trouve = aura::kernel::pci::Pci();
    if (trouve.IsNone()) {
        return;
    }
    auto& bus = *trouve.Value();
    if (!bus.IsReady()) {
        return;
    }

    // Les ports n'atteignent que les 256 premiers octets ; l'ECAM en atteint
    // 4096. Annoncer 4096 sur un accès par ports ferait lire, pour les
    // capacités étendues, le début de l'espace au lieu de rien.
    const auto& config = bus.SegmentAt(0);
    if (config.Mechanism() == ConfigMechanism::PortIo) {
        KTEST_EXPECT_EQ(config.ConfigSize(), aura::kernel::pci::LEGACY_CONFIG_SIZE);
    } else {
        KTEST_EXPECT_EQ(config.ConfigSize(), aura::kernel::pci::EXTENDED_CONFIG_SIZE);
    }
}

REGISTER_TEST(pci, la_maitrise_du_bus_se_demande, aura::kernel::test::Phase::Pci, 32) {
    // Sans pont hôte lié, il n'y a pas d'énumérateur à interroger.
    const auto trouve = aura::kernel::pci::Pci();
    if (trouve.IsNone()) {
        return;
    }
    auto& bus = *trouve.Value();
    if (!bus.IsReady() || bus.DeviceCount() == 0) {
        return;
    }

    // Le registre de commande doit être lisible sur tout ce qui a été énuméré :
    // c'est par lui que passe l'autorisation d'émettre du DMA.
    for (const PciDevice& device : bus) {
        KTEST_EXPECT_TRUE(bus.ReadCommand(device).IsSome());
    }

    // Et une fonction qu'aucune fenêtre ne couvre ne doit pas pouvoir être
    // manipulée : sans cela, on écrirait dans l'espace de configuration de
    // quelqu'un d'autre.
    PciDevice inconnu{};
    inconnu.address = PciAddress{0xFFFF, 0xFF, 0x1F, 0x07};

    KTEST_EXPECT_TRUE(bus.ReadCommand(inconnu).IsNone());
    KTEST_EXPECT_EQ(bus.EnableBusMaster(inconnu).Error(),
                    aura::kernel::memory::MemoryError::InvalidDevice);
    KTEST_EXPECT_EQ(bus.Quiesce(inconnu).Error(),
                    aura::kernel::memory::MemoryError::InvalidDevice);
}

// ============================================================================
// Découverte matérielle
// ============================================================================
REGISTER_TEST(pci, la_decouverte_materielle, aura::kernel::test::Phase::Pci, 90) {
    aura::kernel::Console::Printf("\n  --- Périphériques PCI ---\n");

    const auto trouve = aura::kernel::pci::Pci();
    if (trouve.IsNone() || !trouve.Value()->IsReady()) {
        aura::kernel::Console::Printf("  Aucun bus PCI sur cette machine.\n");
        return;
    }
    auto& bus = *trouve.Value();

    for (std::size_t index = 0; index < bus.SegmentCount(); ++index) {
        const auto& config = bus.SegmentAt(index);
        aura::kernel::Console::Printf("  Segment %u : bus %u..%u, acces %s\n",
                                static_cast<unsigned>(config.Segment()),
                                static_cast<unsigned>(config.BusStart()),
                                static_cast<unsigned>(config.BusEnd()),
                                aura::kernel::pci::Describe(config.Mechanism()));
    }

    for (const PciDevice& device : bus) {
        const char* vendeur = aura::kernel::pci::VendorName(device.vendor);

        aura::kernel::Console::Printf("  %02x:%02x.%u  %04x:%04x  %s\n",
                                static_cast<unsigned>(device.address.Bus()),
                                static_cast<unsigned>(device.address.Device()),
                                static_cast<unsigned>(device.address.Function()),
                                static_cast<unsigned>(device.vendor),
                                static_cast<unsigned>(device.device),
                                aura::kernel::pci::ClassName(device.class_code,
                                                       device.subclass));

        aura::kernel::Console::Printf(
            "            classe %02x.%02x.%02x  rev %02x  %s%s\n",
            static_cast<unsigned>(device.class_code),
            static_cast<unsigned>(device.subclass),
            static_cast<unsigned>(device.prog_interface),
            static_cast<unsigned>(device.revision),
            (vendeur != nullptr) ? vendeur : "constructeur inconnu",
            device.multifunction ? ", multifonction" : "");

        if (device.IsBridge()) {
            aura::kernel::Console::Printf("            pont vers les bus %u..%u\n",
                                    static_cast<unsigned>(device.secondary_bus),
                                    static_cast<unsigned>(device.subordinate_bus));
        }

        for (std::size_t slot = 0; slot < aura::kernel::pci::MAX_BARS; ++slot) {
            const PciBar& bar = device.bars[slot];
            if (!bar.IsValid()) {
                continue;
            }
            // Les fenêtres de ports se comptent en octets — seize pour un
            // contrôleur IDE — et les arrondir au kibioctet les afficherait
            // toutes comme nulles.
            const bool
        petite = bar.size < 1024;
            const char* const unite  = petite ? "octet(s)" : "Kio";
            const auto
        montant =
                static_cast<unsigned long long>(petite ? bar.size : bar.size / 1024);

            aura::kernel::Console::Printf(
                "            BAR%u %-6s 0x%016llx  %llu %s%s\n",
                static_cast<unsigned>(slot), aura::kernel::pci::Describe(bar.kind),
                static_cast<unsigned long long>(bar.base), montant, unite,
                bar.prefetchable ? " (prechargeable)" : "");
        }

        if (device.iommu_unit != PciDevice::HAS_NO_UNIT) {
            aura::kernel::Console::Printf("            IOMMU : unite %u\n",
                                    static_cast<unsigned>(device.iommu_unit));
        }
    }

    aura::kernel::Console::Printf("  Isolation DMA : %s\n", aura::kernel::memory::Iommu().Name());

    // Le test ne juge pas ce qu'il a trouvé : il le montre. Sa seule assertion
    // est que le parcours d'affichage n'a rien lu d'incohérent.
    KTEST_EXPECT_EQ(bus.SeenCount(), bus.DeviceCount());}
