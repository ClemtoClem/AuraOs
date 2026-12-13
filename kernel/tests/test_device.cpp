/**
 * @brief Tests du modèle de périphériques et du devfs.
 *
 * Trois étages :
 * - `Span` et `BasicString`, sans dépendance, en phase Core ;
 * - l'appariement, sur un `DriverManager` **isolé**, réinitialisé à chaque
 *   test : les pilotes factices n'y croisent jamais les vrais périphériques ;
 * - la chaîne complète — bus, pilote, `/dev`, VFS — sur les instances du noyau.
 */

#include "dev/drivers/pci_host.hpp"
#include "dev/drivers/ram_disk.hpp"
#include "dev/drivers/rtc.hpp"
#include "dev/virtio/virtio.hpp"
#include "dev/manager.hpp"
#include "dev/pci/pci.hpp"
#include "fs/devfs.hpp"
#include "fs/vfs.hpp"
#include "hal/boot_info.hpp"
#include "kernel/device_tree.hpp"
#include "kernel/memory.hpp"
#include "lib/text.hpp"
#include "lib/span.hpp"
#include "memory/pma/zone.hpp"
#include "memory/vmm/page_table.hpp"
#include "test/framework.hpp"

namespace {

using aura::kernel::dev::BusKind;
using aura::kernel::dev::Device;
using aura::kernel::dev::DeviceDescription;
using aura::kernel::dev::DeviceError;
using aura::kernel::dev::DeviceState;
using aura::kernel::dev::DeviceStatus;
using aura::kernel::dev::DriverManager;
using aura::kernel::dev::ResourceKind;
using aura::kernel::fs::FsError;
using aura::kernel::fs::NodeKind;
using aura::kernel::fs::OpenMode;
using aura::kernel::lib::Span;
using aura::kernel::lib::StringView;

aura::kernel::fs::Vfs& Vfs() { return aura::kernel::fs::VirtualFileSystem(); }

// ----------------------------------------------------------------------------
// Gestionnaire isolé
// ----------------------------------------------------------------------------

alignas(DriverManager) std::uint8_t g_manager_storage[sizeof(DriverManager)];

/// Un gestionnaire neuf. Les pilotes du test précédent, qui vivaient sur sa
/// pile, sont oubliés avec l'ancien.
DriverManager& FreshManager() {
    return *new (static_cast<void*>(g_manager_storage)) DriverManager();
}

DeviceDescription Describe(const char* name, StringView compatible, Device* parent = nullptr) {
    DeviceDescription description{};
    description.name       = StringView{name};
    description.bus        = BusKind::Virtual;
    description.compatible = compatible;
    description.parent     = parent;
    return description;
}

/// Pilote factice : reconnaît une chaîne, compte ce qu'on lui fait, et échoue
/// ou reporte sur demande.
class FakeDriver final : public aura::kernel::dev::Driver {
public:
    explicit FakeDriver(const char* compatible,
                        aura::kernel::dev::DeviceClass device_class =
                            aura::kernel::dev::DeviceClass::Generic)
        : m_compatible(compatible), m_class(device_class) {}

    const char* Name() const override { return "factice"; }

    aura::kernel::dev::DeviceClass Class() const override { return m_class; }

    DeviceStatus Suspend(Device& /*device*/) override {
        ++suspends;
        return aura::kernel::lib::Err(aura::kernel::dev::DeviceError::NotSupported);
    }

    DeviceStatus Resume(Device& /*device*/) override {
        ++resumes;
        return {};
    }

    void Shutdown(Device& /*device*/) override { ++shutdowns; }

    bool Match(const Device& device) const override {
        return device.IsCompatible(StringView{m_compatible});
    }

    DeviceStatus Bind(Device& device) override {
        ++binds;
        // Posé avant l'échec éventuel : le gestionnaire doit l'effacer.
        device.SetDriverData(this);
        if (fail_with_hardware_error) {
            return aura::kernel::lib::Err(DeviceError::HardwareError);
        }
        if (wait_for != nullptr && !*wait_for) {
            return aura::kernel::lib::Err(DeviceError::ProbeDeferred);
        }
        if (signal != nullptr) {
            *signal = true;
        }
        return {};
    }

    void Unbind(Device& /*device*/) override { ++unbinds; }

    int   binds                    = 0;
    int   unbinds                  = 0;
    int   suspends                 = 0;
    int   resumes                  = 0;
    int   shutdowns                = 0;
    bool  fail_with_hardware_error = false;
    bool* wait_for                 = nullptr;  ///< Reporte tant que la cible est fausse.
    bool* signal                   = nullptr;  ///< Passée à vrai à chaque liaison.

private:
    const char*              m_compatible;
    aura::kernel::dev::DeviceClass m_class;
};

/// Pilote générique : il reconnaît une fonction, pas un modèle précis.
class GenericClassDriver final : public aura::kernel::dev::ClassDriver {
public:
    explicit GenericClassDriver(aura::kernel::dev::DeviceClass device_class)
        : ClassDriver(device_class, "generique") {}

    DeviceStatus Bind(Device& device) override {
        ++binds;
        device.SetDriverData(this);
        return {};
    }

    void Unbind(Device& /*device*/) override { ++unbinds; }

    int binds   = 0;
    int unbinds = 0;
};

/// Flux factice pour le retrait sous un fichier ouvert.
class EchoDevice final : public aura::kernel::dev::CharDevice {
public:
    aura::kernel::dev::DeviceResult<std::size_t> Read(Span<std::uint8_t> destination) override {
        for (std::uint8_t& byte : destination) {
            byte = 'e';
        }
        return aura::kernel::lib::Ok(destination.Size());
    }
    aura::kernel::dev::DeviceResult<std::size_t> Write(Span<const std::uint8_t> source) override {
        return aura::kernel::lib::Ok(source.Size());
    }
};

/**
 * @brief Instance témoin : compte ses vivantes, et sait échouer à mi-chemin.
 *
 * C'est le motif de tous les pilotes, réduit à ce qu'il garantit : une
 * instance créée par `Create`, détruite au détachement — et détruite aussi
 * quand `Create` échoue après l'avoir bâtie.
 */
class Sonde final : public aura::kernel::dev::DriverInstance {
public:
    static constexpr const char*       NAME         = "sonde";
    static constexpr const char* const COMPATIBLE[] = {"test,sonde"};

    inline static int vivantes = 0;

    static aura::kernel::dev::DeviceResult<aura::kernel::lib::Box<Sonde>> Create(Device& device) {
        auto sonde = aura::kernel::lib::Box<Sonde>::TryMake();
        if (sonde.IsNone()) {
            return aura::kernel::lib::Err(DeviceError::NoMemory);
        }
        // Échec après acquisition : le `Box` doit détruire ce qui a été bâti.
        if (device.IsCompatible("test,sonde-defaillante")) {
            return aura::kernel::lib::Err(DeviceError::HardwareError);
        }
        return aura::kernel::lib::Ok(std::move(sonde.Value()));
    }

    Sonde() { ++vivantes; }
    ~Sonde() override { --vivantes; }
};

/// Nombre de descendants d'un périphérique, à toute profondeur.
std::size_t DescendantCount(const Device& ancetre) {
    std::size_t count = 0;
    for (std::size_t index = 0;; ++index) {
        const auto device = aura::kernel::dev::Devices().DeviceAt(index);
        if (device.IsNone()) {
            return count;
        }
        for (const Device* parent = device.Value()->Parent(); parent != nullptr;
             parent = parent->Parent()) {
            if (parent == &ancetre) {
                ++count;
                break;
            }
        }
    }
}

/// Lit un fichier entier — ou ses `capacity` premiers octets — dans `buffer`.
std::uint64_t ReadFile(const char* path, std::uint64_t offset, void* buffer, std::uint64_t length) {
    auto file = aura::kernel::fs::VirtualFileSystem().Open(path, OpenMode::Read);
    if (file.IsError()) {
        return 0;
    }
    file.Value().Seek(offset);
    const auto read = file.Value().Read(buffer, length);
    return read.IsOk() ? read.Value() : 0;
}

/// Nombre de périphériques déclarés sur le bus PCI.
std::size_t PciDeviceCount() {
    std::size_t count = 0;
    for (std::size_t index = 0;; ++index) {
        const auto device = aura::kernel::dev::Devices().DeviceAt(index);
        if (device.IsNone()) {
            return count;
        }
        if (device.Value()->Bus() == BusKind::Pci) {
            ++count;
        }
    }
}

/// Cherche un nom dans un répertoire.
bool DirectoryContains(const char* directory, StringView name) {
    for (std::size_t index = 0;; ++index) {
        const auto entry = Vfs().ReadDirectory(directory, index);
        if (entry.IsError() || entry.Value().IsNone()) {
            return false;
        }
        if (entry.Value().Value().name == name) {
            return true;
        }
    }
}

} /* namespace */

// ============================================================================
// VUES ET NOMS — aucune dépendance
// ============================================================================

REGISTER_TEST(span, vue_bornee, aura::kernel::test::Phase::Core, 90) {
    int valeurs[] = {1, 2, 3, 4, 5};
    Span<int> vue{valeurs};
    KTEST_EXPECT_EQ(vue.Size(), std::size_t{5});
    KTEST_EXPECT_EQ(vue.SizeBytes(), sizeof(valeurs));
    KTEST_EXPECT_EQ(vue[4], 5);

    const Span<int> milieu = vue.Subspan(1, 3);
    KTEST_EXPECT_EQ(milieu.Size(), std::size_t{3});
    KTEST_EXPECT_EQ(milieu[0], 2);
    KTEST_EXPECT_EQ(vue.Subspan(5).Size(), std::size_t{0});
    KTEST_EXPECT_EQ(vue.First(2)[1], 2);

    // L'écriture par la vue atteint le tableau : elle ne copie rien.
    milieu[0] = 20;
    KTEST_EXPECT_EQ(valeurs[1], 20);

    // `Span<T>` devient `Span<const T>`, et ses octets se lisent.
    const Span<const int> lecture = vue;
    KTEST_EXPECT_EQ(lecture.Data(), vue.Data());
    KTEST_EXPECT_EQ(aura::kernel::lib::AsBytes(lecture).Size(), sizeof(valeurs));

    int total = 0;
    for (int valeur : lecture) {
        total += valeur;
    }
    KTEST_EXPECT_EQ(total, 1 + 20 + 3 + 4 + 5);
}

REGISTER_TEST(fixed_string, noms_fabriques, aura::kernel::test::Phase::Core, 91) {
    aura::kernel::lib::BasicString<16> nom;
    nom.Append("pci:").AppendHex(0x1f, 2).Append('.').AppendHex(3, 1);
    KTEST_EXPECT_TRUE(nom.View() == StringView{"pci:1f.3"});
    KTEST_EXPECT_FALSE(nom.IsTruncated());

    nom.Clear();
    nom.Append("disk").AppendDecimal(12);
    KTEST_EXPECT_TRUE(nom.View() == StringView{"disk12"});

    // Un zéro reste un chiffre, et le remplissage ne tronque pas une valeur
    // plus longue que demandé.
    nom.Clear();
    nom.AppendDecimal(0).AppendHex(0, 4).AppendHex(0x12345, 2);
    KTEST_EXPECT_TRUE(nom.View() == StringView{"0000012345"});

    // Le débordement se voit.
    aura::kernel::lib::BasicString<4> court;
    court.Append("abcdef");
    KTEST_EXPECT_TRUE(court.IsTruncated());
    KTEST_EXPECT_EQ(court.Length(), std::size_t{4});
}

// ============================================================================
// APPARIEMENT — gestionnaire isolé
// ============================================================================

REGISTER_TEST(device_manager, la_liste_compatible_est_parcourue, aura::kernel::test::Phase::Device, 0) {
    DriverManager& manager = FreshManager();
    FakeDriver     generique{"test,widget"};
    KTEST_ASSERT_TRUE(manager.RegisterDriver(generique).IsOk());

    // Le pilote générique reconnaît un modèle qu'il ignore par la seconde
    // chaîne de la liste.
    const char liste[] = "test,widget-v2\0test,widget";
    const auto precis  = manager.AddDevice(Describe("w0", StringView{liste, sizeof(liste) - 1}));
    KTEST_ASSERT_TRUE(precis.IsOk());
    KTEST_EXPECT_EQ(precis.Value()->State(), DeviceState::Bound);
    KTEST_EXPECT_EQ(precis.Value()->BoundDriver(), &generique);
    KTEST_EXPECT_EQ(precis.Value()->DriverData(), static_cast<void*>(&generique));
    KTEST_EXPECT_TRUE(precis.Value()->CompatibleAt(0).Value() == StringView{"test,widget-v2"});
    KTEST_EXPECT_TRUE(precis.Value()->CompatibleAt(2).IsNone());

    // Un préfixe n'est pas une correspondance.
    const auto autre = manager.AddDevice(Describe("w1", "test,widgetX"));
    KTEST_ASSERT_TRUE(autre.IsOk());
    KTEST_EXPECT_EQ(autre.Value()->State(), DeviceState::Unbound);
    KTEST_EXPECT_EQ(generique.binds, 1);
    KTEST_EXPECT_EQ(manager.BoundCount(), std::size_t{1});
}

REGISTER_TEST(device_manager, l_ordre_d_arrivee_est_indifferent, aura::kernel::test::Phase::Device, 1) {
    DriverManager& manager = FreshManager();

    // Périphérique d'abord : il attend, libre.
    const auto device = manager.AddDevice(Describe("tard", "test,late"));
    KTEST_ASSERT_TRUE(device.IsOk());
    KTEST_EXPECT_FALSE(device.Value()->IsBound());

    // Le pilote qui arrive ensuite le trouve.
    FakeDriver pilote{"test,late"};
    KTEST_ASSERT_TRUE(manager.RegisterDriver(pilote).IsOk());
    KTEST_EXPECT_TRUE(device.Value()->IsBound());
    KTEST_EXPECT_EQ(pilote.binds, 1);

    // Un second enregistrement du même pilote est refusé, pas dédoublé.
    KTEST_EXPECT_EQ(manager.RegisterDriver(pilote).Error(), DeviceError::AlreadyExists);
    KTEST_EXPECT_EQ(manager.DriverCount(), std::size_t{1});
}

REGISTER_TEST(device_manager, la_liaison_reportee_est_rejouee, aura::kernel::test::Phase::Device, 2) {
    DriverManager& manager = FreshManager();

    bool       fournisseur_pret = false;
    FakeDriver consommateur{"test,consumer"};
    FakeDriver fournisseur{"test,supplier"};
    consommateur.wait_for = &fournisseur_pret;
    fournisseur.signal    = &fournisseur_pret;
    KTEST_ASSERT_TRUE(manager.RegisterDriver(consommateur).IsOk());
    KTEST_ASSERT_TRUE(manager.RegisterDriver(fournisseur).IsOk());

    // Le consommateur est découvert avant ce dont il dépend : il attend.
    const auto client = manager.AddDevice(Describe("client", "test,consumer"));
    KTEST_ASSERT_TRUE(client.IsOk());
    KTEST_EXPECT_EQ(client.Value()->State(), DeviceState::Deferred);
    KTEST_EXPECT_EQ(client.Value()->DriverData(), nullptr);
    KTEST_EXPECT_EQ(manager.DeferredCount(), std::size_t{1});

    // La liaison du fournisseur relance l'attente, sans autre intervention.
    KTEST_ASSERT_TRUE(manager.AddDevice(Describe("source", "test,supplier")).IsOk());
    KTEST_EXPECT_EQ(client.Value()->State(), DeviceState::Bound);
    KTEST_EXPECT_EQ(consommateur.binds, 2);
    KTEST_EXPECT_EQ(manager.DeferredCount(), std::size_t{0});
}

REGISTER_TEST(device_manager, un_echec_rend_le_peripherique_libre, aura::kernel::test::Phase::Device, 3) {
    DriverManager& manager = FreshManager();

    FakeDriver defaillant{"test,flaky"};
    defaillant.fail_with_hardware_error = true;
    KTEST_ASSERT_TRUE(manager.RegisterDriver(defaillant).IsOk());

    const auto device = manager.AddDevice(Describe("flaky0", "test,flaky"));
    KTEST_ASSERT_TRUE(device.IsOk());
    KTEST_EXPECT_EQ(device.Value()->State(), DeviceState::Unbound);
    KTEST_EXPECT_EQ(device.Value()->BoundDriver(), nullptr);
    // Ce que le pilote avait posé avant d'échouer n'a pas survécu.
    KTEST_EXPECT_EQ(device.Value()->DriverData(), nullptr);

    // Un autre pilote peut s'en saisir.
    FakeDriver secours{"test,flaky"};
    KTEST_ASSERT_TRUE(manager.RegisterDriver(secours).IsOk());
    KTEST_EXPECT_EQ(device.Value()->BoundDriver(), &secours);
    // Le pilote défaillant n'a pas été rappelé : seul le nouveau est proposé.
    KTEST_EXPECT_EQ(defaillant.binds, 1);
}

REGISTER_TEST(device_manager, le_retrait_descend_l_arbre, aura::kernel::test::Phase::Device, 4) {
    DriverManager& manager = FreshManager();
    FakeDriver     pilote{"test,node"};
    KTEST_ASSERT_TRUE(manager.RegisterDriver(pilote).IsOk());

    const auto controleur = manager.AddDevice(Describe("ctrl", "test,node"));
    KTEST_ASSERT_TRUE(controleur.IsOk());
    const auto disque = manager.AddDevice(Describe("ctrl-disk", "test,node", controleur.Value()));
    KTEST_ASSERT_TRUE(disque.IsOk());
    const auto partition =
        manager.AddDevice(Describe("ctrl-disk-p1", "test,node", disque.Value()));
    KTEST_ASSERT_TRUE(partition.IsOk());
    KTEST_EXPECT_EQ(manager.ChildCount(*controleur.Value()), std::size_t{1});
    KTEST_EXPECT_EQ(manager.DeviceCount(), std::size_t{3});

    // Retirer le contrôleur emporte tout ce qui est derrière lui, chacun
    // détaché de son pilote.
    KTEST_ASSERT_TRUE(manager.RemoveDevice(*controleur.Value()).IsOk());
    KTEST_EXPECT_EQ(manager.DeviceCount(), std::size_t{0});
    KTEST_EXPECT_EQ(pilote.unbinds, 3);
    KTEST_EXPECT_TRUE(manager.Find("ctrl-disk-p1").IsNone());

    // Un enfant ne peut pas naître d'un parent déjà retiré.
    KTEST_EXPECT_EQ(manager.AddDevice(Describe("orphelin", "test,node", controleur.Value())).Error(),
                    DeviceError::NotPresent);
}

REGISTER_TEST(device_manager, desenregistrer_detache, aura::kernel::test::Phase::Device, 5) {
    DriverManager& manager = FreshManager();
    FakeDriver     pilote{"test,unplug"};
    KTEST_ASSERT_TRUE(manager.RegisterDriver(pilote).IsOk());
    const auto a = manager.AddDevice(Describe("u0", "test,unplug"));
    const auto b = manager.AddDevice(Describe("u1", "test,unplug"));
    KTEST_ASSERT_TRUE(a.IsOk() && b.IsOk());
    KTEST_EXPECT_EQ(manager.BoundCount(), std::size_t{2});

    KTEST_ASSERT_TRUE(manager.UnregisterDriver(pilote).IsOk());
    KTEST_EXPECT_EQ(pilote.unbinds, 2);
    KTEST_EXPECT_EQ(manager.BoundCount(), std::size_t{0});
    KTEST_EXPECT_EQ(a.Value()->State(), DeviceState::Unbound);
    KTEST_EXPECT_EQ(manager.UnregisterDriver(pilote).Error(), DeviceError::NotFound);

    // Réenregistré, il les retrouve.
    KTEST_ASSERT_TRUE(manager.RegisterDriver(pilote).IsOk());
    KTEST_EXPECT_EQ(manager.BoundCount(), std::size_t{2});
}

REGISTER_TEST(device_manager, classes_et_cycle_de_vie, aura::kernel::test::Phase::Device, 9) {
    DriverManager& manager = FreshManager();
    FakeDriver     pilote{"test,classe", aura::kernel::dev::DeviceClass::Block};
    KTEST_ASSERT_TRUE(manager.RegisterDriver(pilote).IsOk());

    auto declared = Describe("classe-declaree", "test,classe");
    declared.device_class = aura::kernel::dev::DeviceClass::Stream;
    const auto first = manager.AddDevice(declared);
    KTEST_ASSERT_TRUE(first.IsOk());

    // La classe déclarée par le bus prime : le pilote sait peut-être mieux
    // parler au matériel, mais il ne change pas sa fonction.
    KTEST_EXPECT_EQ(first.Value()->Class(), aura::kernel::dev::DeviceClass::Stream);
    KTEST_EXPECT_EQ(manager.DeviceCount(aura::kernel::dev::DeviceClass::Stream),
                    std::size_t{1});
    KTEST_EXPECT_EQ(manager.DeviceCount(aura::kernel::dev::DeviceClass::Block),
                    std::size_t{0});

    const auto second = manager.AddDevice(Describe("classe-pilote", "test,classe"));
    KTEST_ASSERT_TRUE(second.IsOk());
    KTEST_EXPECT_EQ(second.Value()->Class(), aura::kernel::dev::DeviceClass::Block);
    KTEST_EXPECT_EQ(manager.BoundCount(aura::kernel::dev::DeviceClass::Block),
                    std::size_t{1});

    const auto found = manager.FindByClass(aura::kernel::dev::DeviceClass::Block);
    KTEST_ASSERT_TRUE(found.IsSome());
    KTEST_EXPECT_EQ(found.Unwrap(), second.Value());

    // Les crochets de cycle de vie sont facultatifs et appelés hors verrou.
    KTEST_EXPECT_EQ(manager.SuspendAll().Error(), DeviceError::NotSupported);
    KTEST_EXPECT_EQ(pilote.suspends, 2);
    KTEST_ASSERT_TRUE(manager.ResumeAll().IsOk());
    KTEST_EXPECT_EQ(pilote.resumes, 2);
    manager.ShutdownAll();
    KTEST_EXPECT_EQ(pilote.shutdowns, 2);

    KTEST_ASSERT_TRUE(manager.UnregisterDriver(pilote).IsOk());

    // Sans pilote, la classe de repli disparaît ; la classe déclarée reste.
    KTEST_EXPECT_EQ(first.Value()->Class(), aura::kernel::dev::DeviceClass::Stream);
    KTEST_EXPECT_EQ(second.Value()->Class(), aura::kernel::dev::DeviceClass::Generic);
    KTEST_EXPECT_EQ(manager.DeviceCount(aura::kernel::dev::DeviceClass::Block),
                    std::size_t{0});
}

REGISTER_TEST(device_manager, le_specifique_prime_sur_le_generique, aura::kernel::test::Phase::Device, 10) {
    DriverManager& manager = FreshManager();
    GenericClassDriver generic{aura::kernel::dev::DeviceClass::Block};
    FakeDriver         specific{"test,disk"};

    // Le générique est enregistré en premier : sans rang, il capturerait le
    // disque avant que le pilote spécifique ne soit seulement consulté.
    KTEST_ASSERT_TRUE(manager.RegisterDriver(generic).IsOk());
    KTEST_ASSERT_TRUE(manager.RegisterDriver(specific).IsOk());

    auto description = Describe("disque-specifique", "test,disk");
    description.device_class = aura::kernel::dev::DeviceClass::Block;
    const auto special = manager.AddDevice(description);
    KTEST_ASSERT_TRUE(special.IsOk());
    KTEST_EXPECT_EQ(special.Value()->BoundDriver(), static_cast<aura::kernel::dev::Driver*>(&specific));
    KTEST_EXPECT_EQ(specific.binds, 1);
    KTEST_EXPECT_EQ(generic.binds, 0);

    // Un périphérique de la même classe mais sans identité connue revient au
    // pilote générique : c'est exactement son rôle.
    auto fallback = Describe("disque-inconnu", "");
    fallback.device_class = aura::kernel::dev::DeviceClass::Block;
    const auto unknown = manager.AddDevice(fallback);
    KTEST_ASSERT_TRUE(unknown.IsOk());
    KTEST_EXPECT_EQ(unknown.Value()->BoundDriver(),
                    static_cast<aura::kernel::dev::Driver*>(&generic));
    KTEST_EXPECT_EQ(generic.binds, 1);
}

REGISTER_TEST(device_manager, les_declarations_mal_formees_sont_refusees, aura::kernel::test::Phase::Device, 6) {
    DriverManager& manager = FreshManager();

    KTEST_ASSERT_TRUE(manager.AddDevice(Describe("unique", "")).IsOk());
    KTEST_EXPECT_EQ(manager.AddDevice(Describe("unique", "")).Error(), DeviceError::AlreadyExists);
    KTEST_EXPECT_EQ(manager.AddDevice(Describe("", "")).Error(), DeviceError::InvalidArgument);

    // Refusé, jamais tronqué : deux noms coupés au même endroit se confondraient.
    const char* long_nom = "un-nom-de-peripherique-bien-trop-long-pour-la-table-du-gestionnaire";
    KTEST_EXPECT_EQ(manager.AddDevice(Describe(long_nom, "")).Error(), DeviceError::InvalidArgument);

    DeviceDescription pleine = Describe("ressources", "");
    for (std::size_t index = 0; index < aura::kernel::dev::MAX_RESOURCES; ++index) {
        KTEST_ASSERT_TRUE(pleine.AddResource({ResourceKind::Memory, 0x1000 * index, 0x1000}).IsOk());
    }
    KTEST_EXPECT_EQ(pleine.AddResource({ResourceKind::Memory, 0, 1}).Error(), DeviceError::NoSpace);
    KTEST_EXPECT_EQ(pleine.AddResource({ResourceKind::None, 0, 1}).Error(),
                    DeviceError::InvalidArgument);

    const auto device = manager.AddDevice(pleine);
    KTEST_ASSERT_TRUE(device.IsOk());
    KTEST_EXPECT_EQ(device.Value()->Resources().Size(), aura::kernel::dev::MAX_RESOURCES);
    KTEST_EXPECT_EQ(device.Value()->FindResource(ResourceKind::Memory, 3).Value().base,
                    std::uint64_t{0x3000});
    KTEST_EXPECT_TRUE(device.Value()->FindResource(ResourceKind::Interrupt).IsNone());
}

REGISTER_TEST(device_manager, appariement_pci_avec_jokers, aura::kernel::test::Phase::Device, 7) {
    using aura::kernel::dev::PCI_ANY;
    using aura::kernel::dev::PciMatch;

    DeviceDescription description = Describe("pci-test", "");
    description.bus            = BusKind::Pci;
    description.pci.vendor     = 0x8086;
    description.pci.device     = 0x100E;
    description.pci.class_code = 0x02;
    description.pci.subclass   = 0x00;

    DriverManager& manager = FreshManager();
    const auto     device  = manager.AddDevice(description);
    KTEST_ASSERT_TRUE(device.IsOk());

    const PciMatch exact[]    = {{0x8086, 0x100E, PCI_ANY, PCI_ANY}};
    const PciMatch classe[]   = {{PCI_ANY, PCI_ANY, 0x02, PCI_ANY}};
    const PciMatch autre[]    = {{0x8086, 0x10D3, PCI_ANY, PCI_ANY}, {0x1AF4, PCI_ANY, PCI_ANY, PCI_ANY}};
    KTEST_EXPECT_TRUE(aura::kernel::dev::MatchPci(*device.Value(), exact));
    KTEST_EXPECT_TRUE(aura::kernel::dev::MatchPci(*device.Value(), classe));
    KTEST_EXPECT_FALSE(aura::kernel::dev::MatchPci(*device.Value(), autre));

    // Hors du bus PCI, une table PCI ne reconnaît rien, même toute en jokers.
    const auto virtuel = manager.AddDevice(Describe("pas-pci", ""));
    const PciMatch tout[] = {{}};
    KTEST_ASSERT_TRUE(virtuel.IsOk());
    KTEST_EXPECT_FALSE(aura::kernel::dev::MatchPci(*virtuel.Value(), tout));
}

REGISTER_TEST(device_manager, le_motif_des_pilotes_ne_fuit_rien, aura::kernel::test::Phase::Device, 8) {
    DriverManager&                   manager = FreshManager();
    aura::kernel::dev::InstanceDriver<Sonde> pilote;
    Sonde::vivantes = 0;

    KTEST_EXPECT_TRUE(StringView{pilote.Name()} == StringView{"sonde"});
    KTEST_ASSERT_TRUE(manager.RegisterDriver(pilote).IsOk());

    // Liaison = construction : l'instance est rangée dans l'état privé.
    const auto lie = manager.AddDevice(Describe("s0", "test,sonde"));
    KTEST_ASSERT_TRUE(lie.IsOk());
    KTEST_EXPECT_TRUE(lie.Value()->IsBound());
    KTEST_EXPECT_EQ(Sonde::vivantes, 1);
    KTEST_EXPECT_EQ(&aura::kernel::dev::InstanceDriver<Sonde>::InstanceOf(*lie.Value()),
                    static_cast<Sonde*>(lie.Value()->DriverData()));

    // Un échec après acquisition ne laisse rien derrière lui.
    const char defaillante[] = "test,sonde-defaillante\0test,sonde";
    const auto rate = manager.AddDevice(Describe("s1", StringView{defaillante, sizeof(defaillante) - 1}));
    KTEST_ASSERT_TRUE(rate.IsOk());
    KTEST_EXPECT_FALSE(rate.Value()->IsBound());
    KTEST_EXPECT_EQ(Sonde::vivantes, 1);

    // Détachement = destruction.
    KTEST_ASSERT_TRUE(manager.RemoveDevice(*lie.Value()).IsOk());
    KTEST_EXPECT_EQ(Sonde::vivantes, 0);
}

// ============================================================================
// PÉRIPHÉRIQUE DE BLOC
// ============================================================================

REGISTER_TEST(block, les_controles_sont_communs, aura::kernel::test::Phase::Device, 20) {
    // Mesuré avant l'objet lui-même : ses huit kilooctets viennent du tas,
    // qui les prend au gestionnaire physique et les lui rend à la destruction.
    const std::uint64_t libres = aura::kernel::memory::PhysicalMemory().FreePageCount();

    // Refusé, pas tronqué.
    KTEST_EXPECT_EQ(aura::kernel::dev::RamDiskStorage::Create(aura::kernel::memory::PhysicalMemory(), 0).Error(),
                    DeviceError::InvalidArgument);

    auto cree = aura::kernel::dev::RamDiskStorage::Create(aura::kernel::memory::PhysicalMemory(), 4);
    KTEST_ASSERT_TRUE(cree.IsOk());
    auto disque = std::move(cree.Value());
    KTEST_EXPECT_EQ(disque->BlockCount(), std::uint64_t{4 * 4096 / 512});
    KTEST_EXPECT_EQ(disque->Capacity(), std::uint64_t{4 * 4096});

    auto* tampon = static_cast<std::uint8_t*>(malloc(4096 + 512));
    KTEST_ASSERT_TRUE(tampon != nullptr);
    for (std::size_t index = 0; index < 4096 + 512; ++index) {
        tampon[index] = static_cast<std::uint8_t>(index * 7);
    }

    // Du bloc 7 au bloc 15 : le transfert enjambe une frontière de trame, et
    // les trames ne sont pas contiguës.
    KTEST_EXPECT_TRUE(disque->WriteBlocks(7, Span<const std::uint8_t>{tampon, 4096 + 512}).IsOk());
    memset(tampon, 0, 4096 + 512);
    KTEST_EXPECT_TRUE(disque->ReadBlocks(7, Span<std::uint8_t>{tampon, 4096 + 512}).IsOk());
    bool intact = true;
    for (std::size_t index = 0; index < 4096 + 512; ++index) {
        intact = intact && tampon[index] == static_cast<std::uint8_t>(index * 7);
    }
    KTEST_EXPECT_TRUE(intact);

    // Les refus : rien n'est transféré.
    Span<std::uint8_t> un_bloc{tampon, 512};
    KTEST_EXPECT_EQ(disque->ReadBlocks(32, un_bloc).Error(), DeviceError::OutOfRange);
    KTEST_EXPECT_EQ(disque->ReadBlocks(31, Span<std::uint8_t>{tampon, 1024}).Error(),
                    DeviceError::OutOfRange);
    // `first + count` déborderait : la borne doit tenir quand même.
    KTEST_EXPECT_EQ(disque->ReadBlocks(~std::uint64_t{0}, un_bloc).Error(), DeviceError::OutOfRange);
    KTEST_EXPECT_EQ(disque->ReadBlocks(0, Span<std::uint8_t>{tampon, 100}).Error(),
                    DeviceError::Unaligned);
    KTEST_EXPECT_EQ(disque->ReadBlocks(0, Span<std::uint8_t>{}).Error(), DeviceError::Unaligned);

    free(tampon);
    disque.Reset();
    // Chaque trame est rendue, par le seul destructeur.
    KTEST_EXPECT_EQ(aura::kernel::memory::PhysicalMemory().FreePageCount(), libres);
}

// ============================================================================
// CHAÎNE COMPLÈTE — instances du noyau
// ============================================================================

REGISTER_TEST(devices, le_bus_virtuel_est_lie, aura::kernel::test::Phase::Device, 40) {
    auto& manager = aura::kernel::dev::Devices();
    KTEST_EXPECT_GE(manager.DriverCount(), std::size_t{3});
    KTEST_EXPECT_EQ(manager.RejectedCount(), std::size_t{0});

    const auto racine = manager.FindBusRoot("virtual");
    KTEST_ASSERT_TRUE(racine.IsSome());
    KTEST_EXPECT_EQ(racine.Value()->Bus(), BusKind::Root);
    KTEST_EXPECT_EQ(manager.ChildCount(*racine.Value()), std::size_t{6});

    const char* const virtuels[] = {"null", "zero", "full", "console", "ram0", "rtc"};
    for (const char* nom : virtuels) {
        const auto device = manager.Find(nom);
        KTEST_ASSERT_TRUE(device.IsSome());
        KTEST_EXPECT_TRUE(device.Value()->IsBound());
        KTEST_EXPECT_EQ(device.Value()->Parent(), racine.Value());
    }
    KTEST_EXPECT_EQ(manager.DeferredCount(), std::size_t{0});
}

REGISTER_TEST(devfs, les_flux_se_lisent_comme_des_fichiers, aura::kernel::test::Phase::Device, 41) {
    std::uint8_t tampon[64];
    memset(tampon, 0xAA, sizeof(tampon));

    auto zero = Vfs().Open("/dev/zero", OpenMode::ReadWrite);
    KTEST_ASSERT_TRUE(zero.IsOk());
    const auto lus = zero.Value().Read(tampon, sizeof(tampon));
    KTEST_ASSERT_TRUE(lus.IsOk());
    KTEST_EXPECT_EQ(lus.Value(), std::uint64_t{sizeof(tampon)});
    bool nuls = true;
    for (std::uint8_t octet : tampon) {
        nuls = nuls && octet == 0;
    }
    KTEST_EXPECT_TRUE(nuls);

    auto null = Vfs().Open("/dev/null", OpenMode::ReadWrite);
    KTEST_ASSERT_TRUE(null.IsOk());
    KTEST_EXPECT_EQ(null.Value().Read(tampon, sizeof(tampon)).Value(), std::uint64_t{0});
    KTEST_EXPECT_EQ(null.Value().Write(tampon, sizeof(tampon)).Value(), std::uint64_t{sizeof(tampon)});

    // L'échec d'une écriture remonte, traduit dans le domaine du fichier.
    auto full = Vfs().Open("/dev/full", OpenMode::Write);
    KTEST_ASSERT_TRUE(full.IsOk());
    KTEST_EXPECT_EQ(full.Value().Write(tampon, 1).Error(), FsError::NoSpace);

    const auto attributs = Vfs().Stat("/dev/console");
    KTEST_ASSERT_TRUE(attributs.IsOk());
    KTEST_EXPECT_EQ(attributs.Value().kind, NodeKind::Device);
}

REGISTER_TEST(devfs, un_noeud_nait_d_un_pilote, aura::kernel::test::Phase::Device, 42) {
    // Ni fichier, ni répertoire, ni suppression d'un nœud de pilote.
    KTEST_EXPECT_EQ(Vfs().Create("/dev/fichier", OpenMode::Write).Error(), FsError::PermissionDenied);
    KTEST_EXPECT_EQ(Vfs().MakeDirectory("/dev/sous").Error(), FsError::PermissionDenied);
    KTEST_EXPECT_EQ(Vfs().Remove("/dev/null").Error(), FsError::PermissionDenied);
    KTEST_EXPECT_TRUE(Vfs().Stat("/dev/null").IsOk());

    // Un lien, en revanche, se crée et s'efface librement.
    KTEST_ASSERT_TRUE(Vfs().MakeSymlink("/dev/vide", "null").IsOk());
    KTEST_EXPECT_EQ(Vfs().Stat("/dev/vide").Value().kind, NodeKind::Device);
    KTEST_ASSERT_TRUE(Vfs().Remove("/dev/vide").IsOk());
    KTEST_EXPECT_EQ(Vfs().Stat("/dev/vide").Error(), FsError::NotFound);
    KTEST_EXPECT_TRUE(Vfs().Stat("/dev/null").IsOk());

    // `/dev` se voit depuis la racine, et se liste.
    KTEST_EXPECT_TRUE(DirectoryContains("/", "dev"));
    const char* const attendus[] = {"null", "zero", "full", "console", "ram0", "disk0"};
    for (const char* nom : attendus) {
        KTEST_EXPECT_TRUE(DirectoryContains("/dev", StringView{nom}));
    }
}

REGISTER_TEST(devfs, le_disque_en_ram_et_son_nom_convivial, aura::kernel::test::Phase::Device, 43) {
    const auto brut = Vfs().Stat("/dev/ram0");
    KTEST_ASSERT_TRUE(brut.IsOk());
    KTEST_EXPECT_EQ(brut.Value().kind, NodeKind::Device);
    KTEST_EXPECT_EQ(brut.Value().size,
                    std::uint64_t{aura::kernel::dev::RAMDISK_DEFAULT_PAGES * 4096});

    // `/dev/disk0` est un lien, et le suivre mène au même disque.
    KTEST_EXPECT_EQ(Vfs().Stat("/dev/disk0", false).Value().kind, NodeKind::SymLink);
    KTEST_EXPECT_TRUE(Vfs().ReadSymlink("/dev/disk0").Value() == StringView{"ram0"});

    auto* secteur = static_cast<std::uint8_t*>(malloc(1024));
    KTEST_ASSERT_TRUE(secteur != nullptr);
    for (std::size_t index = 0; index < 512; ++index) {
        secteur[index] = static_cast<std::uint8_t>(index ^ 0x5A);
    }

    auto ecriture = Vfs().Open("/dev/ram0", OpenMode::ReadWrite);
    KTEST_ASSERT_TRUE(ecriture.IsOk());
    ecriture.Value().Seek(1024);
    KTEST_EXPECT_EQ(ecriture.Value().Write(secteur, 512).Value(), std::uint64_t{512});
    KTEST_EXPECT_EQ(ecriture.Value().Offset(), std::uint64_t{1536});

    // Un accès qui ne tombe pas sur un bloc entier est refusé, pas corrigé.
    KTEST_EXPECT_EQ(ecriture.Value().Write(secteur, 100).Error(), FsError::InvalidArgument);
    ecriture.Value().Seek(100);
    KTEST_EXPECT_EQ(ecriture.Value().Read(secteur, 512).Error(), FsError::InvalidArgument);

    // Au-delà de la fin : une lecture rend zéro, une écriture est refusée.
    ecriture.Value().Seek(brut.Value().size);
    KTEST_EXPECT_EQ(ecriture.Value().Read(secteur, 512).Value(), std::uint64_t{0});
    KTEST_EXPECT_EQ(ecriture.Value().Write(secteur, 512).Error(), FsError::NoSpace);
    // Une écriture qui déborde est écourtée à ce qui tient.
    ecriture.Value().Seek(brut.Value().size - 512);
    KTEST_EXPECT_EQ(ecriture.Value().Write(secteur, 1024).Value(), std::uint64_t{512});

    // Relu par le nom convivial.
    auto lecture = Vfs().Open("/dev/disk0", OpenMode::Read);
    KTEST_ASSERT_TRUE(lecture.IsOk());
    lecture.Value().Seek(1024);
    memset(secteur, 0, 1024);
    KTEST_EXPECT_EQ(lecture.Value().Read(secteur, 512).Value(), std::uint64_t{512});
    bool relu = true;
    for (std::size_t index = 0; index < 512; ++index) {
        relu = relu && secteur[index] == static_cast<std::uint8_t>(index ^ 0x5A);
    }
    KTEST_EXPECT_TRUE(relu);
    KTEST_EXPECT_EQ(lecture.Value().Write(secteur, 512).Error(), FsError::PermissionDenied);

    free(secteur);
}

REGISTER_TEST(devfs, un_retrait_sous_un_fichier_ouvert, aura::kernel::test::Phase::Device, 44) {
    aura::kernel::fs::DevFs& devfs = aura::kernel::fs::DeviceFileSystem();
    EchoDevice         echo;
    const std::size_t  noeuds = devfs.NodeCount();

    auto publication = devfs.Publish("echo", echo);
    KTEST_ASSERT_TRUE(publication.IsOk());
    KTEST_EXPECT_TRUE(publication.Value().Name() == StringView{"echo"});
    KTEST_EXPECT_EQ(devfs.Publish("echo", echo).Error(), FsError::AlreadyExists);

    auto fichier = Vfs().Open("/dev/echo", OpenMode::Read);
    KTEST_ASSERT_TRUE(fichier.IsOk());
    std::uint8_t octet = 0;
    KTEST_EXPECT_EQ(fichier.Value().Read(&octet, 1).Value(), std::uint64_t{1});
    KTEST_EXPECT_EQ(octet, std::uint8_t{'e'});

    // Le pilote se retire pendant que le fichier est ouvert : le nom disparaît,
    // le fichier survit, et ce qu'il désignait ne répond plus.
    publication.Value().Reset();
    KTEST_EXPECT_FALSE(publication.Value().IsActive());
    KTEST_EXPECT_EQ(Vfs().Stat("/dev/echo").Error(), FsError::NotFound);
    KTEST_EXPECT_EQ(fichier.Value().Read(&octet, 1).Error(), FsError::NoDevice);
    KTEST_EXPECT_EQ(devfs.NodeCount(), noeuds);
    fichier.Value().Close();

    // La publication se retire d'elle-même en sortant de portée.
    {
        auto portee = devfs.Publish("echo", echo);
        KTEST_ASSERT_TRUE(portee.IsOk());
        KTEST_EXPECT_TRUE(Vfs().Stat("/dev/echo").IsOk());
    }
    KTEST_EXPECT_EQ(Vfs().Stat("/dev/echo").Error(), FsError::NotFound);
    KTEST_EXPECT_EQ(devfs.Withdraw("echo").Error(), FsError::NotFound);
}

REGISTER_TEST(devices, le_bus_pci_est_traduit, aura::kernel::test::Phase::Device, 50) {
    auto&      manager = aura::kernel::dev::Devices();
    const auto trouve  = aura::kernel::pci::Pci();
    if (trouve.IsNone()) {
        // Pas de pont hôte lié : aucune fonction ne doit avoir été déclarée.
        KTEST_EXPECT_TRUE(manager.Find("pci-host").IsNone() ||
                          !manager.Find("pci-host").Value()->IsBound());
        return;
    }
    const aura::kernel::pci::PciBus& bus = *trouve.Value();

    // Le pont hôte est un périphérique comme un autre, lié par son pilote.
    const auto hote = manager.Find("pci-host");
    KTEST_ASSERT_TRUE(hote.IsSome());
    KTEST_EXPECT_TRUE(hote.Value()->IsBound());
    KTEST_EXPECT_TRUE(hote.Value()->BoundDriver() != nullptr);

    std::size_t traduits = 0;
    for (std::size_t index = 0;; ++index) {
        const auto device = manager.DeviceAt(index);
        if (device.IsNone()) {
            break;
        }
        const Device& periph = *device.Value();
        if (periph.Bus() != BusKind::Pci) {
            continue;
        }
        ++traduits;

        // L'objet du bus est celui de l'énumérateur, jamais une copie.
        const aura::kernel::pci::PciDevice* fonction = aura::kernel::dev::PciFunction(periph);
        KTEST_ASSERT_TRUE(fonction != nullptr);

        // Toute fonction descend du pont hôte, directement ou par ses ponts.
        const Device* ancetre = periph.Parent();
        while (ancetre != nullptr && ancetre->Bus() == BusKind::Pci) {
            ancetre = ancetre->Parent();
        }
        KTEST_EXPECT_EQ(ancetre, hote.Value());
        KTEST_EXPECT_TRUE(fonction >= bus.begin() && fonction < bus.end());
        KTEST_EXPECT_EQ(periph.Pci().vendor, fonction->vendor);
        KTEST_EXPECT_EQ(periph.Pci().class_code, fonction->class_code);

        // Aucune plage MMIO à l'adresse zéro : un BAR non placé n'est pas déclaré.
        for (const auto& ressource : periph.Resources()) {
            if (ressource.kind == ResourceKind::Memory) {
                KTEST_EXPECT_NE(ressource.base, std::uint64_t{0});
            }
        }
    }
    KTEST_EXPECT_EQ(traduits, bus.DeviceCount());
}

REGISTER_TEST(devices, le_device_tree_est_relu, aura::kernel::test::Phase::Device, 51) {
    auto&               manager  = aura::kernel::dev::Devices();
    const std::uint64_t physique = HAL::GetBootInfo().platform_blob;
    const auto          blob     = reinterpret_cast<std::uintptr_t>(
        aura::kernel::memory::DirectPointer<const void>(aura::kernel::memory::PhysicalAddress{physique}));

    if (physique == 0 || aura::kernel::DeviceTree::BlobSize(blob) == 0) {
        // Pas de Device Tree (x86_64) : pas de bus de plateforme.
        KTEST_EXPECT_TRUE(manager.FindBusRoot("platform").IsNone());
        return;
    }

    // Le blob a survécu à la mise en service du gestionnaire physique : c'est
    // ce que garantit sa réservation dans la carte mémoire.
    const auto racine = manager.FindBusRoot("platform");
    KTEST_ASSERT_TRUE(racine.IsSome());
    KTEST_EXPECT_GT(manager.ChildCount(*racine.Value()), std::size_t{0});

    // Une UART est déclarée sur les deux machines `virt`, avec sa plage MMIO.
    bool uart = false;
    for (std::size_t index = 0;; ++index) {
        const auto device = manager.DeviceAt(index);
        if (device.IsNone()) {
            break;
        }
        const Device& periph = *device.Value();
        if (periph.Bus() != BusKind::Platform ||
            !(periph.IsCompatible("ns16550a") || periph.IsCompatible("arm,pl011"))) {
            continue;
        }
        const auto mmio = periph.FindResource(ResourceKind::Memory);
        KTEST_ASSERT_TRUE(mmio.IsSome());
        KTEST_EXPECT_NE(mmio.Value().base, std::uint64_t{0});
        KTEST_EXPECT_GE(mmio.Value().length, std::uint64_t{0x100});
        KTEST_EXPECT_GT(periph.Interrupts().count, std::size_t{0});
        uart = true;
    }
    KTEST_EXPECT_TRUE(uart);
}

REGISTER_TEST(devices, le_pilote_pci_se_detache_et_revient, aura::kernel::test::Phase::Device, 52) {
    auto& manager = aura::kernel::dev::Devices();
    if (aura::kernel::pci::Pci().IsNone()) {
        return;
    }

    aura::kernel::dev::Driver* pilote = nullptr;
    for (std::size_t index = 0;; ++index) {
        const auto driver = manager.DriverAt(index);
        if (driver.IsNone()) {
            break;
        }
        if (StringView{driver.Value()->Name()} == StringView{"pci-host"}) {
            pilote = driver.Value();
        }
    }
    KTEST_ASSERT_TRUE(pilote != nullptr);

    const std::size_t fonctions   = PciDeviceCount();
    const std::size_t descendants = DescendantCount(*manager.Find("pci-host").Value());
    const std::size_t total       = manager.DeviceCount();
    KTEST_ASSERT_GT(fonctions, std::size_t{0});
    // Les fonctions, et ce que leurs pilotes ont déclaré à leur tour — les
    // périphériques virtio sur PC.
    KTEST_EXPECT_GE(descendants, fonctions);

    // Détaché : tout ce qui descend du pont disparaît avec l'énumérateur, et
    // ses fenêtres ECAM sont démappées par leur destructeur.
    KTEST_ASSERT_TRUE(manager.UnregisterDriver(*pilote).IsOk());
    KTEST_EXPECT_TRUE(aura::kernel::pci::Pci().IsNone());
    KTEST_EXPECT_EQ(PciDeviceCount(), std::size_t{0});
    KTEST_EXPECT_EQ(manager.DeviceCount(), total - descendants);
    KTEST_EXPECT_FALSE(manager.Find("pci-host").Value()->IsBound());

    // Réenregistré : le bus est de nouveau parcouru, à l'identique.
    KTEST_ASSERT_TRUE(manager.RegisterDriver(*pilote).IsOk());
    KTEST_ASSERT_TRUE(aura::kernel::pci::Pci().IsSome());
    KTEST_EXPECT_EQ(PciDeviceCount(), fonctions);
    KTEST_EXPECT_EQ(manager.DeviceCount(), total);
    KTEST_EXPECT_TRUE(manager.Find("pci-host").Value()->IsBound());
}

// ============================================================================
// PILOTES ESSENTIELS — virtio et horloge
// ============================================================================
//
// Le Makefile branche sur chaque machine un disque virtio d'un mébioctet, dont
// le premier secteur porte `AURAOS-DISK-v1`, et une source d'entropie virtio.
// Il recrée l'image à chaque passage : les tests partent toujours du même
// contenu.

REGISTER_TEST(virtio, les_peripheriques_sont_lies, aura::kernel::test::Phase::Device, 60) {
    auto& manager = aura::kernel::dev::Devices();

    // La liaison a été reportée faute de DMA, puis relancée : plus rien n'attend.
    KTEST_EXPECT_EQ(manager.DeferredCount(), std::size_t{0});

    bool disque = false;
    bool alea   = false;
    for (std::size_t index = 0;; ++index) {
        const auto device = manager.DeviceAt(index);
        if (device.IsNone()) {
            break;
        }
        const Device& periph = *device.Value();
        if (periph.Bus() != BusKind::Virtio) {
            continue;
        }
        // Le transport s'est rangé dans le périphérique qu'il a déclaré, et
        // ce dernier descend bien de lui.
        KTEST_EXPECT_TRUE(aura::kernel::dev::virtio::TransportOf(periph) != nullptr);
        KTEST_EXPECT_TRUE(periph.Parent() != nullptr && periph.Parent()->IsBound());
        disque = disque || (periph.IsCompatible("virtio,device2") && periph.IsBound());
        alea   = alea || (periph.IsCompatible("virtio,device4") && periph.IsBound());
    }
    KTEST_EXPECT_TRUE(disque);
    KTEST_EXPECT_TRUE(alea);
}

REGISTER_TEST(virtio_blk, la_signature_se_lit, aura::kernel::test::Phase::Device, 61) {
    const auto attributs = Vfs().Stat("/dev/vda");
    KTEST_ASSERT_TRUE(attributs.IsOk());
    KTEST_EXPECT_EQ(attributs.Value().kind, NodeKind::Device);
    KTEST_EXPECT_EQ(attributs.Value().size, std::uint64_t{1024 * 1024});

    // Le premier disque virtio prend le premier nom convivial après ram0.
    KTEST_EXPECT_TRUE(Vfs().ReadSymlink("/dev/disk1").Value() == StringView{"vda"});

    std::uint8_t secteur[512];
    memset(secteur, 0, sizeof(secteur));
    KTEST_ASSERT_EQ(ReadFile("/dev/disk1", 0, secteur, sizeof(secteur)), std::uint64_t{512});

    const char signature[] = "AURAOS-DISK-v1";
    KTEST_EXPECT_TRUE((StringView{reinterpret_cast<const char*>(secteur), sizeof(signature) - 1} ==
                       StringView{signature}));
    // Le reste de l'image est vierge.
    KTEST_EXPECT_EQ(secteur[sizeof(signature)], std::uint8_t{0});
    KTEST_EXPECT_EQ(secteur[511], std::uint8_t{0});
}

REGISTER_TEST(virtio_blk, une_ecriture_se_relit, aura::kernel::test::Phase::Device, 62) {
    // 80 Kio : plus que le tampon de transfert, la requête est donc découpée.
    constexpr std::size_t TAILLE = 80 * 1024;
    constexpr std::uint64_t DEBUT = 256 * 512;

    auto* motif = static_cast<std::uint8_t*>(malloc(TAILLE));
    auto* relu  = static_cast<std::uint8_t*>(malloc(TAILLE));
    KTEST_ASSERT_TRUE(motif != nullptr && relu != nullptr);
    for (std::size_t index = 0; index < TAILLE; ++index) {
        motif[index] = static_cast<std::uint8_t>((index * 31) ^ (index >> 9));
    }

    {
        auto disque = Vfs().Open("/dev/vda", OpenMode::ReadWrite);
        KTEST_ASSERT_TRUE(disque.IsOk());
        disque.Value().Seek(DEBUT);
        KTEST_EXPECT_EQ(disque.Value().Write(motif, TAILLE).Value(), std::uint64_t{TAILLE});

        // Les règles du devfs valent pour un vrai disque comme pour ram0.
        KTEST_EXPECT_EQ(disque.Value().Write(motif, 100).Error(), FsError::InvalidArgument);
        disque.Value().Seek(1024 * 1024);
        KTEST_EXPECT_EQ(disque.Value().Read(relu, 512).Value(), std::uint64_t{0});
    }

    memset(relu, 0, TAILLE);
    KTEST_EXPECT_EQ(ReadFile("/dev/vda", DEBUT, relu, TAILLE), std::uint64_t{TAILLE});
    bool identique = true;
    for (std::size_t index = 0; index < TAILLE; ++index) {
        identique = identique && relu[index] == motif[index];
    }
    KTEST_EXPECT_TRUE(identique);

    // Ce qui n'a pas été écrit est resté intact : la signature, au secteur 0.
    // Un secteur entier — un disque ne se lit pas par seize octets.
    KTEST_EXPECT_EQ(ReadFile("/dev/vda", 0, relu, 512), std::uint64_t{512});
    KTEST_EXPECT_EQ(relu[0], std::uint8_t{'A'});

    free(motif);
    free(relu);
}

REGISTER_TEST(virtio_rng, l_entropie_ne_se_repete_pas, aura::kernel::test::Phase::Device, 63) {
    std::uint8_t premier[64];
    std::uint8_t second[64];
    memset(premier, 0, sizeof(premier));
    memset(second, 0, sizeof(second));

    KTEST_ASSERT_EQ(ReadFile("/dev/hwrng", 0, premier, sizeof(premier)), std::uint64_t{64});
    KTEST_ASSERT_EQ(ReadFile("/dev/hwrng", 0, second, sizeof(second)), std::uint64_t{64});

    // Deux tirages de 512 bits identiques, ou un tirage tout à zéro, ne se
    // produisent pas par hasard : ils diraient que rien n'a été lu.
    bool differents = false;
    bool non_nul    = false;
    for (std::size_t index = 0; index < sizeof(premier); ++index) {
        differents = differents || premier[index] != second[index];
        non_nul    = non_nul || premier[index] != 0;
    }
    KTEST_EXPECT_TRUE(differents);
    KTEST_EXPECT_TRUE(non_nul);

    // L'entropie ne s'écrit pas.
    auto fichier = Vfs().Open("/dev/hwrng", OpenMode::Write);
    KTEST_ASSERT_TRUE(fichier.IsOk());
    KTEST_EXPECT_EQ(fichier.Value().Write(premier, 1).Error(), FsError::NotSupported);
}

REGISTER_TEST(rtc, la_date_se_lit_en_texte, aura::kernel::test::Phase::Device, 64) {
    char texte[32];
    memset(texte, 0, sizeof(texte));
    KTEST_ASSERT_EQ(ReadFile("/dev/rtc", 0, texte, sizeof(texte)),
                    std::uint64_t{aura::kernel::dev::RTC_TEXT_LENGTH});

    // AAAA-MM-JJTHH:MM:SS\n : les séparateurs à leur place, des chiffres ailleurs.
    const char gabarit[] = "0000-00-00T00:00:00\n";
    bool conforme = true;
    for (std::size_t index = 0; index < aura::kernel::dev::RTC_TEXT_LENGTH; ++index) {
        if (gabarit[index] == '0') {
            conforme = conforme && texte[index] >= '0' && texte[index] <= '9';
        } else {
            conforme = conforme && texte[index] == gabarit[index];
        }
    }
    KTEST_EXPECT_TRUE(conforme);

    // Une horloge qui rendrait 1970 n'aurait pas été lue.
    const int annee = (texte[0] - '0') * 1000 + (texte[1] - '0') * 100 + (texte[2] - '0') * 10 +
                      (texte[3] - '0');
    KTEST_EXPECT_GE(annee, 2024);

    // Une vue plus courte reçoit le début, sans débordement.
    char court[4] = {'x', 'x', 'x', 'x'};
    KTEST_EXPECT_EQ(ReadFile("/dev/rtc", 0, court, 2), std::uint64_t{2});
    KTEST_EXPECT_EQ(court[2], 'x');
}
