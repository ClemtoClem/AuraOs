/**
 * @file test_dma.cpp
 * @brief Tests des tampons DMA, de la mémoire contigue et du MMIO.
 */
#include "arch/current_cache.hpp"
#include "memory/dma/dma_allocator.hpp"
#include "memory/mmio/mmio_mapping.hpp"
#include "test/framework.hpp"

using aura::kernel::memory::ContiguousAllocator;
using aura::kernel::memory::DeviceAddress;
using aura::kernel::memory::DmaConstraints;
using aura::kernel::memory::DmaDirection;
using aura::kernel::memory::MemoryError;
using aura::kernel::memory::MmioRegion;
using aura::kernel::memory::NoIommu;
using aura::kernel::memory::PhysicalAddress;
namespace Page = aura::kernel::memory::Page;

/// Tables intermédiaires qu'une traduction peut créer et ne rend pas.
inline constexpr std::uint64_t LEVELS_MAXIMUM = 4;
REGISTER_TEST(contiguous, allocation, aura::kernel::test::Phase::Dma, 0) {
    auto& frames = aura::kernel::memory::PhysicalMemory();
    const std::uint64_t avant = frames.FreePageCount();

    ContiguousAllocator allocator(frames);

    const auto region = allocator.Allocate(8);
    KTEST_ASSERT_TRUE(region.IsOk());
    KTEST_EXPECT_EQ(region.Value().pages, 8u);
    KTEST_EXPECT_EQ(region.Value().Bytes(), 8u * Page::SIZE);

    // Un bloc binaire est aligne sur sa propre taille : c'est ce qui garantit la
    // contiguïte physique réelle, et non seulement un compte de trames.
    KTEST_EXPECT_TRUE(region.Value().physical.IsAlignedTo(8 * Page::SIZE));
    // Chaque trame de la plage doit se suivre. Une plage « contigue » dont les
    // trames sont dispersées ferait écrire le contrôleur au-delà de la première.
    const auto range = region.Value().Range();
    KTEST_EXPECT_EQ(range.Length(), 8u * Page::SIZE);
    KTEST_EXPECT_EQ(range.End().Value() - range.Start().Value(), 8u * Page::SIZE);

    allocator.Free(region.Value());
    KTEST_EXPECT_EQ(frames.FreePageCount(), avant);

    // Au-delà de l'ordre maximal, l'échec doit être franc et non une recherche
    // interminable.
    const auto trop = allocator.Allocate(ContiguousAllocator::MAX_PAGES + 1);
    KTEST_ASSERT_TRUE(trop.IsError());
    KTEST_EXPECT_EQ(trop.Error(), MemoryError::UnsupportedPageSize);
    KTEST_EXPECT_TRUE(allocator.Allocate(0).IsError());
}

REGISTER_TEST(iommu, absence, aura::kernel::test::Phase::Dma, 1) {
    // Sans IOMMU, la traduction est l'identite — mais les types restent
    // distincts, ce qui garde le code des pilotes correct le jour ou une vraie
    // unite s'interpose.
    KTEST_EXPECT_FALSE(NoIommu::IsPresent());
    const PhysicalAddress physical{0x1234'5000};
    KTEST_EXPECT_EQ(NoIommu::ToPhysical(DeviceAddress{physical.Value()}).Value(),
                    physical.Value());

    // Le repli n'accepte que l'identité. Lui demander autre chose doit échouer
    // plutôt que de rendre un succès sans effet : un pilote qui croirait avoir
    // obtenu une traduction ferait écrire son contrôleur ailleurs.
    aura::kernel::memory::IommuDomain domaine;
    KTEST_EXPECT_TRUE(NoIommu::Map(domaine, DeviceAddress{physical.Value()}, physical,
                                   4096, aura::kernel::memory::DmaPermissions::ReadWrite)
                          .IsOk());
    KTEST_EXPECT_TRUE(NoIommu::Map(domaine, DeviceAddress{0xDEAD'0000}, physical, 4096,
                                   aura::kernel::memory::DmaPermissions::ReadWrite)
                          .IsError());
    KTEST_EXPECT_TRUE(NoIommu::Unmap(domaine, DeviceAddress{physical.Value()}, 4096)
                          .IsOk());
}

REGISTER_TEST(dma, tampon, aura::kernel::test::Phase::Dma, 10) {
    auto& frames = aura::kernel::memory::PhysicalMemory();
    auto& dma    = aura::kernel::memory::Dma();

    KTEST_ASSERT_TRUE(dma.IsReady());
    const bool
          traduit = aura::kernel::memory::Iommu().IsPresent();
    const std::uint64_t avant   = frames.FreePageCount();

    {
        const auto buffer = dma.Allocate(8192);
        KTEST_ASSERT_TRUE(buffer.IsOk());

        const auto& tampon = buffer.Value();
        KTEST_EXPECT_TRUE(tampon.IsValid());
        KTEST_EXPECT_EQ(tampon.Bytes(), 8192u);
        KTEST_EXPECT_NE(tampon.Data(), static_cast<void*>(nullptr));

        KTEST_EXPECT_TRUE(tampon.Physical().IsAlignedTo(Page::SIZE));

        if (traduit) {
            // C'est ici que l'IOMMU se voit : l'adresse que le contrôleur doit
            // recevoir n'a plus aucun rapport avec celle du bus mémoire. Un
            // pilote qui aurait confondu les deux écrirait désormais ailleurs —
            // raison pour laquelle les deux types sont distincts depuis le
            // premier jour, bien avant qu'une unite ne s'interpose.
            KTEST_EXPECT_NE(tampon.Device().Value(), tampon.Physical().Value());
            KTEST_EXPECT_TRUE(tampon.Device().IsAlignedTo(Page::SIZE));

            // Et la traduction doit exister réellement : la relire dans les
            // tables doit ramener la trame allouée.
            auto* domaine = aura::kernel::memory::Dma().KernelDomain();
            KTEST_ASSERT_TRUE(domaine != nullptr);

            const auto retour = domaine->Translate(tampon.Device());
            KTEST_ASSERT_TRUE(retour.IsSome());
            KTEST_EXPECT_EQ(retour.Unwrap().Value(), tampon.Physical().Value());
        } else {
            // Sans unite, l'adresse périphérique vaut l'adresse physique — mais
            // elle transite par un type distinct.
            KTEST_EXPECT_EQ(tampon.Device().Value(), tampon.Physical().Value());
        }

        // Un tampon neuf doit être nul : sans cela, il exposerait au
        // périphérique ce que son précédent propriétaire y avait laisse.
        const auto* octets = static_cast<const std::uint8_t*>(tampon.Data());
        for (std::size_t index = 0; index < 256; ++index) {
            KTEST_ASSERT_EQ(octets[index], std::uint8_t{0});
        }

        // La discipline de cohérence doit s'exécuter sans faute, quelle que soit
        // l'architecture — barrières sur x86 et RISC-V, entretien réel sur ARM.
        auto* donnees = static_cast<std::uint8_t*>(tampon.Data());
        donnees[0] = 0xAB;
        tampon.PrepareForDevice();
        tampon.CompleteFromDevice();
        KTEST_EXPECT_EQ(donnees[0], std::uint8_t{0xAB});
    }

    // La destruction doit rendre les trames et retirer la traduction.
    //
    // Avec une IOMMU, le compte ne revient pas exactement : poser une traduction
    // cree des tables intermédiaires que le démappage ne récupère pas. C'est
    // delibere et documente — les libérer exigerait un compteur d'entrées par
    // table, et elles resserviront a la prochaine traduction du meme domaine.
    // Ce qui doit rester vrai, c'est qu'il n'y à pas de fuite *des trames du
    // tampon*, bien plus nombreuses.
    if (traduit) {
        KTEST_EXPECT_GE(frames.FreePageCount() + LEVELS_MAXIMUM, avant);
        KTEST_EXPECT_LE(frames.FreePageCount(), avant);
    } else {
        KTEST_EXPECT_EQ(frames.FreePageCount(), avant);
    }
}

REGISTER_TEST(dma, contraintes, aura::kernel::test::Phase::Dma, 11) {
    auto& frames = aura::kernel::memory::PhysicalMemory();
    auto& dma    = aura::kernel::memory::Dma();
    const bool traduit = aura::kernel::memory::Iommu().IsPresent();
    const std::uint64_t avant = frames.FreePageCount();

    {
        // Un contrôleur limite a 32 bits d'adresse : le servir au-delà ferait
        // écrire le transfert ailleurs, sans le moindre signal d'erreur.
        auto contraintes = DmaConstraints::Bits32();
        contraintes.direction = DmaDirection::ToDevice;

        const auto buffer = dma.Allocate(4096, contraintes);
        KTEST_ASSERT_TRUE(buffer.IsOk());
        KTEST_EXPECT_LE(buffer.Value().Physical(), contraintes.max_address);

        // Un sens unique doit rester correct : PrepareForDevice n'a rien à faire
        // pour un transfert entrant, CompleteFromDevice rien pour un sortant.
        buffer.Value().PrepareForDevice();
        buffer.Value().CompleteFromDevice();
    }
    if (!traduit) {
        KTEST_EXPECT_EQ(frames.FreePageCount(), avant);
    }

    {
        // Alignement sévère impose par un contrôleur.
        DmaConstraints contraintes{};
        contraintes.alignment = 64 * 1024;

        const auto buffer = dma.Allocate(4096, contraintes);
        KTEST_ASSERT_TRUE(buffer.IsOk());
        KTEST_EXPECT_TRUE(buffer.Value().Physical().IsAlignedTo(64 * 1024));
    }
    if (!traduit) {
        KTEST_EXPECT_EQ(frames.FreePageCount(), avant);
    }

    // Sans IOMMU, un tampon disperse est irrecevable : le contrôleur parcourt
    // la mémoire lineairement et écrirait au-delà de la première page. Avec une
    // IOMMU, la demande devient au contraire parfaitement legitime.
    DmaConstraints disperse{};
    disperse.contiguous = false;
    const auto reponse = dma.Allocate(4096, disperse);

    if (aura::kernel::memory::Iommu().IsPresent()) {
        KTEST_EXPECT_TRUE(reponse.IsOk());
    } else {
        KTEST_ASSERT_TRUE(reponse.IsError());
        KTEST_EXPECT_EQ(reponse.Error(), MemoryError::InvalidState);
    }

    KTEST_EXPECT_TRUE(dma.Allocate(0).IsError());
}

REGISTER_TEST(dma, transfert_de_propriete, aura::kernel::test::Phase::Dma, 12) {
    auto& frames = aura::kernel::memory::PhysicalMemory();
    const std::uint64_t avant = frames.FreePageCount();

    {
        auto premier = aura::kernel::memory::Dma().Allocate(4096);
        KTEST_ASSERT_TRUE(premier.IsOk());

        auto tampon = static_cast<aura::kernel::memory::DmaBuffer&&>(premier.Value());
        const auto physique = tampon.Physical();

        // Le déplacement doit transferer la propriéte, pas la dupliquer : sans
        // cela, les trames seraient rendues deux fois.
        auto second = static_cast<aura::kernel::memory::DmaBuffer&&>(tampon);
        KTEST_EXPECT_TRUE(second.IsValid());
        KTEST_EXPECT_FALSE(tampon.IsValid());
        KTEST_EXPECT_EQ(second.Physical().Value(), physique.Value());
    }

    KTEST_EXPECT_EQ(frames.FreePageCount(), avant);
}

REGISTER_TEST(mmio, projection, aura::kernel::test::Phase::Dma, 20) {
    // Une trame prise à la main joue le rôle d'un périphérique : elle ne doit
    // pas être libérée par le démappage.
    auto& frames = aura::kernel::memory::PhysicalMemory();
    const auto faux_peripherique = frames.AllocatePage();
    KTEST_ASSERT_TRUE(faux_peripherique.IsOk());

    // Un premier cycle sert de rodage : projeter dans une partie encore vierge
    // de l'espace d'adressage y fait naître des tables intermédiaires, que le
    // démappage ne récupère pas — elles resservent au mappage suivant. Relever
    // la référence apres ce cycle isole ce que le test veut réellement mesurer.
    {
        const auto rodage = aura::kernel::memory::MapDevice(
            faux_peripherique.Value().Address(), 256, "rodage");
        KTEST_ASSERT_TRUE(rodage.IsOk());
    }

    const std::uint64_t avant = frames.FreePageCount();

    {
        const auto region = aura::kernel::memory::MapDevice(
            faux_peripherique.Value().Address(), 256, "faux-périphérique");
        KTEST_ASSERT_TRUE(region.IsOk());

        const auto& mmio = region.Value();
        KTEST_EXPECT_TRUE(mmio.IsValid());
        KTEST_EXPECT_EQ(mmio.Bytes(), 256u);
        KTEST_EXPECT_EQ(mmio.Physical().Value(),
                        faux_peripherique.Value().Address().Value());

        // Les attributs doivent être ceux d'un périphérique : traiter un
        // registre comme de la RAM autoriserait le cache a retenir ses valeurs.
        const auto attributs =
            aura::kernel::memory::KernelSpace().FindArea(mmio.Base());
        KTEST_ASSERT_TRUE(attributs.IsSome());
        KTEST_EXPECT_EQ(attributs.Unwrap()->attributes.type,
                        aura::kernel::memory::MemoryType::Device);

        // Aller-retour a travers un accesseur : c'est de la RAM deguisee, donc
        // relire ce qu'on écrit est ici legitime.
        const auto registre = mmio.At<std::uint32_t>(0);
        registre = 0xDEAD'BEEF;
        mmio.Barrier();
        KTEST_EXPECT_EQ(registre.Read(), 0xDEAD'BEEFu);

        const auto lecture_seule = mmio.ReadOnlyAt<std::uint32_t>(0);
        KTEST_EXPECT_EQ(lecture_seule.Read(), 0xDEAD'BEEFu);

        // Écriture seule : la lecture ne compile pas, c'est tout le mécanisme.
        // Seul l'effet de l'écriture est observable, par un autre accesseur.
        const auto ecriture_seule = mmio.WriteOnlyAt<std::uint32_t>(4);
        ecriture_seule = 0x1234'5678;
        mmio.Barrier();
        KTEST_EXPECT_EQ(mmio.At<std::uint32_t>(4).Read(), 0x1234'5678u);
    }

    // La projection est retirée, la trame du périphérique intacte.
    KTEST_EXPECT_EQ(frames.FreePageCount(), avant);
    frames.FreePage(faux_peripherique.Value());
}

REGISTER_TEST(cache, coherence, aura::kernel::test::Phase::Dma, 30) {
    // Les opérations doivent s'exécuter sans faute sur les trois architectures.
    // Ce test ne peut pas prouver la cohérence — il faudrait un vrai
    // périphérique — mais il vérifie que les instructions employees sont
    // legales, ce qui n'a rien d'evident : `dc civac` sur ARM leve une exception
    // si la plage n'est pas mappée, et RISC-V n'a aucune instruction d'entretien
    // dans son jeu de base.
    alignas(256) static std::uint8_t tampon[512];
    for (std::size_t index = 0; index < sizeof(tampon); ++index) {
        tampon[index] = static_cast<std::uint8_t>(index);
    }

    const auto address =
        aura::kernel::memory::VirtualAddress{reinterpret_cast<std::uint64_t>(tampon)};

    arch::Cache::CleanRange(address, sizeof(tampon));
    arch::Cache::Barrier();

    // Une plage non alignée doit être traitée entièrement : la ligne qui
    // contient le premier octet doit l'être aussi, sans quoi le début du tampon
    // resterait dans le cache.
    arch::Cache::FlushRange(address + 1, sizeof(tampon) - 2);
    for (std::size_t index = 0; index < sizeof(tampon); ++index) {
        KTEST_ASSERT_EQ(tampon[index], static_cast<std::uint8_t>(index));
    }

    arch::Cache::SyncInstructions();
    KTEST_EXPECT_GE(arch::Cache::LINE_SIZE, 16u);
}
