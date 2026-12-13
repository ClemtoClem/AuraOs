/**
 * @brief Tests de la topologie des processeurs.
 *
 * Ils portent sur la traduction des identifiants materiels du firmware en
 * identifiants logiques : c'est la seule chose que le noyau sache des autres
 * cœurs tant qu'aucun n'est démarre.
 */

#include "cpu/topology.hpp"
#include "hal/cpu.hpp"
#include "test/framework.hpp"

namespace {

using aura::kernel::CpuId;
using aura::kernel::CpuStatus;
using aura::kernel::HardwareCpuId;

} /* namespace */

REGISTER_TEST(topology, initialisee, aura::kernel::test::Phase::Smp, 10) {
    const aura::kernel::CpuTopology& topology = aura::kernel::Topology();

    KTEST_ASSERT(topology.IsInitialised());
    // Le cœur qui execute ce test existe : la table ne peut pas être vide.
    KTEST_EXPECT_GE(topology.Count(), std::size_t{1});
    KTEST_EXPECT_LE(topology.Count(), aura::kernel::MAX_CPUS);
    KTEST_EXPECT_LE(topology.OnlineCount(), topology.Count());
    KTEST_EXPECT_LE(topology.UsableCount(), topology.Count());
}

REGISTER_TEST(topology, coeur_amorcage_est_zero, aura::kernel::test::Phase::Smp, 20) {
    aura::kernel::CpuLocal& boot = aura::kernel::Topology().BootCpu();

    // L'invariant central : quel que soit le rang du cœur d'amorçage dans
    // l'enumeration du firmware, il porte l'identifiant logique zero.
    KTEST_EXPECT_EQ(boot.Id().Value(), CpuId::ValueType{0});
    KTEST_EXPECT_TRUE(boot.IsBootCpu());
    KTEST_EXPECT_TRUE(boot.IsUsable());
    KTEST_EXPECT_TRUE(boot.IsOnline());
    KTEST_EXPECT_EQ(boot.Status(), CpuStatus::Online);

    // Il porte bien l'identifiant materiel du cœur qui execute ce test.
    KTEST_EXPECT_EQ(boot.HardwareId().Value(), HAL::CPU::CoreId());
}

REGISTER_TEST(topology, identifiants_logiques_denses, aura::kernel::test::Phase::Smp, 30) {
    aura::kernel::CpuTopology& topology = aura::kernel::Topology();

    for (std::size_t index = 0; index < topology.Count(); ++index) {
        const CpuId id{static_cast<CpuId::ValueType>(index)};

        const auto found = topology.GetCpu(id);
        KTEST_ASSERT_TRUE(found.IsSome());

        const aura::kernel::CpuLocal* cpu = found.UnwrapOr(nullptr);
        KTEST_ASSERT_NE(cpu, nullptr);

        // Aucun trou : l'identifiant logique est exactement le rang dans la table.
        KTEST_EXPECT_EQ(cpu->Id().Value(), id.Value());
        KTEST_EXPECT_EQ(cpu->Id().Index(), index);
    }
}

REGISTER_TEST(topology, bornes_respectees, aura::kernel::test::Phase::Smp, 40) {
    aura::kernel::CpuTopology& topology = aura::kernel::Topology();

    // Un identifiant hors bornes ne doit pas rendre un CpuLocal : c'est la
    // lecture hors tableau que le typage fort cherche a rendre impossible.
    const CpuId beyond{static_cast<CpuId::ValueType>(topology.Count())};
    KTEST_EXPECT_TRUE(topology.GetCpu(beyond).IsNone());
    KTEST_EXPECT_TRUE(topology.GetCpu(CpuId{}).IsNone());
    KTEST_EXPECT_TRUE(topology.GetCpu(CpuId{CpuId::INVALID}).IsNone());
    KTEST_EXPECT_FALSE(CpuId{}.IsValid());
}

REGISTER_TEST(topology, identifiants_materiels_uniques, aura::kernel::test::Phase::Smp, 50) {
    aura::kernel::CpuTopology& topology = aura::kernel::Topology();

    for (std::size_t left = 0; left < topology.Count(); ++left) {
        const auto* first =
            topology.GetCpu(CpuId{static_cast<CpuId::ValueType>(left)}).UnwrapOr(nullptr);
        KTEST_ASSERT_NE(first, nullptr);

        for (std::size_t right = left + 1; right < topology.Count(); ++right) {
            const auto* second =
                topology.GetCpu(CpuId{static_cast<CpuId::ValueType>(right)})
                    .UnwrapOr(nullptr);
            KTEST_ASSERT_NE(second, nullptr);

            // Deux cœurs partageant un identifiant materiel recevraient les
            // memes IPI : la table serait inexploitable.
            KTEST_EXPECT_NE(first->HardwareId().Value(), second->HardwareId().Value());
        }
    }
}

REGISTER_TEST(topology, traduction_reversible, aura::kernel::test::Phase::Smp, 60) {
    aura::kernel::CpuTopology& topology = aura::kernel::Topology();

    for (std::size_t index = 0; index < topology.Count(); ++index) {
        const CpuId id{static_cast<CpuId::ValueType>(index)};

        const auto* cpu = topology.GetCpu(id).UnwrapOr(nullptr);
        KTEST_ASSERT_NE(cpu, nullptr);

        // materiel -> logique -> materiel doit revenir au point de depart.
        const auto translated = topology.Lookup(cpu->HardwareId());
        KTEST_ASSERT_TRUE(translated.IsSome());
        KTEST_EXPECT_EQ(translated.UnwrapOr(CpuId{}).Value(), id.Value());
    }

    // Un identifiant materiel inconnu ne doit designer personne. La valeur est
    // choisie hors de portée de tout APIC ID, MPIDR ou hart ID reel.
    KTEST_EXPECT_TRUE(
        topology.Lookup(HardwareCpuId{0xDEAD'BEEF'0000'0001ull}).IsNone());
}

REGISTER_TEST(topology, coeur_courant, aura::kernel::test::Phase::Smp, 70) {
    aura::kernel::CpuLocal& current = aura::kernel::Topology().Current();

    // Tant qu'aucun cœur secondaire n'est démarre, le cœur courant est
    // nécessairement le cœur d'amorçage.
    KTEST_EXPECT_EQ(current.Id().Value(), aura::kernel::BOOT_CPU.Value());
    KTEST_EXPECT_EQ(current.HardwareId().Value(), HAL::CPU::CoreId());
    KTEST_EXPECT_EQ(&current, &aura::kernel::Topology().BootCpu());
}

REGISTER_TEST(topology, les_coeurs_utilisables_sont_en_ligne, aura::kernel::test::Phase::Smp, 80) {
    aura::kernel::CpuTopology& topology = aura::kernel::Topology();

    // Cette phase s'execute apres le réveil des cœurs secondaires : tout cœur
    // que le firmware declare démarrable doit avoir répondu.
    for (std::size_t index = 0; index < topology.Count(); ++index) {
        const auto* cpu =
            topology.GetCpu(CpuId{static_cast<CpuId::ValueType>(index)}).UnwrapOr(nullptr);
        KTEST_ASSERT_NE(cpu, nullptr);

        if (cpu->IsUsable()) {
            KTEST_EXPECT_EQ(cpu->Status(), CpuStatus::Online);
        }
        KTEST_EXPECT_EQ(cpu->IsBootCpu(), index == 0);
    }

    KTEST_EXPECT_EQ(topology.OnlineCount(), topology.UsableCount());
}

REGISTER_TEST(topology, etat_ecrit_puis_relu, aura::kernel::test::Phase::Smp, 90) {
    aura::kernel::CpuLocal& boot = aura::kernel::Topology().BootCpu();
    const std::size_t online = aura::kernel::Topology().OnlineCount();

    // L’état est le seul champ qu'un autre cœur observera : il doit se relire
    // exactement tel qu'il a ete écrit. On restitue Online pour ne pas fausser
    // les tests suivants.
    boot.SetStatus(CpuStatus::Stopping);
    KTEST_EXPECT_EQ(boot.Status(), CpuStatus::Stopping);
    KTEST_EXPECT_FALSE(boot.IsOnline());
    KTEST_EXPECT_EQ(aura::kernel::Topology().OnlineCount(), online - 1);

    boot.SetStatus(CpuStatus::Online);
    KTEST_EXPECT_TRUE(boot.IsOnline());
    KTEST_EXPECT_EQ(aura::kernel::Topology().OnlineCount(), online);
}
