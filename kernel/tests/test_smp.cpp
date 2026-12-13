/**
 * @brief Tests du demarrage multi-cœur.
 *
 * Ils vont au-dela de « les compteurs disent que quatre cœurs sont en ligne ».
 * Un etat n'est qu'une variable ; ces tests font **executer du code** aux cœurs
 * secondaires et verifient ce qu'ils ont produit. C'est la seule facon de
 * distinguer un cœur réellement demarre d'un drapeau mal positionne.
 */

#include "cpu/ipi.hpp"
#include "cpu/shootdown.hpp"
#include "cpu/smp.hpp"
#include "cpu/topology.hpp"
#include "hal/cpu.hpp"
#include "memory/sync/atomic.hpp"
#include "memory/sync/lock_guard.hpp"
#include "memory/sync/spinlock.hpp"
#include "test/framework.hpp"

namespace {

using aura::kernel::CpuId;
using aura::kernel::CpuStatus;
using aura::kernel::memory::Atomic;
using aura::kernel::memory::MemoryOrder;

namespace Page = aura::kernel::memory::Page;

/// Nombre de cœurs ayant participe au dernier travail collectif.
Atomic<std::uint64_t> g_participants{0};

/// Somme d'un increment atomique, pour eprouver l'exclusion entre cœurs.
Atomic<std::uint64_t> g_compteur{0};

/// Marqueur par cœur : prouve que chacun a bien execute le travail.
constexpr std::size_t MAX_MARQUEURS = aura::kernel::MAX_CPUS;
Atomic<std::uint64_t> g_marqueurs[MAX_MARQUEURS];

/// Verrou eprouve sous contention reelle.
aura::kernel::memory::Spinlock g_verrou;
std::uint64_t            g_protege = 0;

/// Nombre d'increments que chaque cœur effectue.
constexpr std::uint64_t TOURS = 20'000;

void MarquerSaPresence() {
    // Chaque cœur ecrit dans *sa* case : si deux cœurs partageaient le meme
    // CpuLocal, la case d'un autre resterait vide et le test le verrait.
    const auto& self = aura::kernel::Topology().Current();
    const std::size_t index = self.Id().Index();

    if (index < MAX_MARQUEURS) {
        g_marqueurs[index].Store(self.HardwareId().Value() + 1, MemoryOrder::Release);
    }
    g_participants.FetchAdd(1, MemoryOrder::Release);
}

void IncrementerAtomiquement() {
    for (std::uint64_t tour = 0; tour < TOURS; ++tour) {
        g_compteur.FetchAdd(1, MemoryOrder::Relaxed);
    }
}

void IncrementerSousVerrou() {
    for (std::uint64_t tour = 0; tour < TOURS; ++tour) {
        const aura::kernel::memory::LockGuard guard(g_verrou);
        ++g_protege;
    }
}

} /* namespace */

REGISTER_TEST(smp, tous_les_coeurs_repondent, aura::kernel::test::Phase::Smp, 100) {
    auto& topology = aura::kernel::Topology();
    const std::size_t attendus = topology.OnlineCount() - 1;

    for (auto& marqueur : g_marqueurs) {
        marqueur.Store(0);
    }
    g_participants.Store(0);

    const std::size_t repondus = aura::kernel::RunOnSecondaries(&MarquerSaPresence);

    if (attendus == 0) {
        // Machine mono-cœur : le test ne peut rien prouver, et il vaut mieux le
        // dire que de le faire passer sur un vide.
        KTEST_EXPECT_EQ(repondus, std::size_t{0});
        return;
    }

    KTEST_ASSERT_EQ(repondus, attendus);
    KTEST_EXPECT_EQ(g_participants.Load(), static_cast<std::uint64_t>(attendus));

    // Chaque cœur secondaire doit avoir marque *sa* case, avec *son*
    // identifiant materiel. Deux cœurs partageant un CpuLocal laisseraient un
    // trou, et un registre per-CPU mal arme donnerait le mauvais identifiant.
    for (std::size_t index = 1; index < topology.Count(); ++index) {
        const auto* cpu =
            topology.GetCpu(CpuId{static_cast<CpuId::ValueType>(index)}).UnwrapOr(nullptr);
        KTEST_ASSERT_NE(cpu, nullptr);

        if (cpu->Status() != CpuStatus::Online) {
            continue;
        }
        KTEST_EXPECT_EQ(g_marqueurs[index].Load(), cpu->HardwareId().Value() + 1);
    }

    // Le cœur d'amorçage, lui, n'a pas participe : il attendait.
    KTEST_EXPECT_EQ(g_marqueurs[0].Load(), std::uint64_t{0});
}

REGISTER_TEST(smp, increment_atomique_concurrent, aura::kernel::test::Phase::Smp, 101) {
    const std::size_t secondaires = aura::kernel::Topology().OnlineCount() - 1;
    if (secondaires == 0) {
        return;
    }

    g_compteur.Store(0);

    // Les secondaires incrementent pendant que le cœur d'amorçage attend leur
    // l’achèvement : la somme finale ne peut etre juste que si chaque addition a
    // ete atomique. Un increment ordinaire perdrait des tours, et le test
    // echouerait de facon reproductible des que la contention est reelle.
    const std::size_t repondus = aura::kernel::RunOnSecondaries(&IncrementerAtomiquement);
    KTEST_ASSERT_EQ(repondus, secondaires);

    KTEST_EXPECT_EQ(g_compteur.Load(), TOURS * secondaires);
}

REGISTER_TEST(smp, spinlock_sous_contention, aura::kernel::test::Phase::Smp, 102) {
    const std::size_t secondaires = aura::kernel::Topology().OnlineCount() - 1;
    if (secondaires == 0) {
        return;
    }

    g_protege = 0;

    // Un compteur *non* atomique, protege par un verrou. C'est le verrou seul
    // qui rend le resultat juste : sans exclusion reelle entre cœurs, des
    // incrementations se perdraient. Le test eprouve donc le Spinlock la ou il
    // n'avait jamais servi — sous contention veritable, plusieurs cœurs à la
    // fois, et non simulee sur un seul.
    const std::size_t repondus = aura::kernel::RunOnSecondaries(&IncrementerSousVerrou);
    KTEST_ASSERT_EQ(repondus, secondaires);

    KTEST_EXPECT_EQ(g_protege, TOURS * secondaires);
}

REGISTER_TEST(smp, chaque_coeur_a_sa_pile, aura::kernel::test::Phase::Smp, 103) {
    auto& topology = aura::kernel::Topology();

    // Deux cœurs partageant une pile se corrompraient mutuellement au premier
    // appel de fonction. C'est le genre de defaut qui ne se voit qu'apres coup,
    // et jamais deux fois au meme endroit.
    for (std::size_t left = 1; left < topology.Count(); ++left) {
        const auto* premier =
            topology.GetCpu(CpuId{static_cast<CpuId::ValueType>(left)}).UnwrapOr(nullptr);
        KTEST_ASSERT_NE(premier, nullptr);

        if (premier->Status() != CpuStatus::Online) {
            continue;
        }
        KTEST_EXPECT_NE(premier->KernelStackTop().Value(), std::uint64_t{0});

        for (std::size_t right = left + 1; right < topology.Count(); ++right) {
            const auto* second =
                topology.GetCpu(CpuId{static_cast<CpuId::ValueType>(right)})
                    .UnwrapOr(nullptr);
            KTEST_ASSERT_NE(second, nullptr);

            if (second->Status() != CpuStatus::Online) {
                continue;
            }
            KTEST_EXPECT_NE(premier->KernelStackTop().Value(),
                            second->KernelStackTop().Value());
        }
    }
}

REGISTER_TEST(smp, le_registre_per_cpu_designe_le_bon_coeur, aura::kernel::test::Phase::Smp, 104) {
    // Sur le cœur d'amorçage, la reponse du registre doit coincider avec celle
    // de la table : c'est ce qui autorise a remplacer le parcours par une simple
    // lecture de registre.
    const auto* local = static_cast<const aura::kernel::CpuLocal*>(HAL::CPU::GetLocal());
    KTEST_ASSERT_NE(local, nullptr);

    KTEST_EXPECT_EQ(local, &aura::kernel::Topology().BootCpu());
    KTEST_EXPECT_EQ(local->Id().Value(), aura::kernel::BOOT_CPU.Value());
    KTEST_EXPECT_EQ(local->HardwareId().Value(), HAL::CPU::CoreId());
}

// ============================================================================
// INTERRUPTIONS INTER-PROCESSEURS ET INVALIDATION DE TLB
// ============================================================================

namespace {

Atomic<std::uint64_t> g_reveils{0};

void CompterUnReveil() {
    g_reveils.FetchAdd(1, MemoryOrder::Release);
}

} /* namespace */

REGISTER_TEST(ipi, atteint_les_autres_coeurs, aura::kernel::test::Phase::Smp, 110) {
    const std::size_t autres = aura::kernel::Topology().OnlineCount() - 1;
    if (autres == 0) {
        return;
    }

    // Une action de test remplace momentanement celle du reveil : c'est la
    // seule raison qui n'ait pas encore de traitement propre.
    aura::kernel::SetIpiAction(aura::kernel::IpiReason::Wakeup, &CompterUnReveil);
    g_reveils.Store(0);

    aura::kernel::SendIpiOthers(aura::kernel::IpiReason::Wakeup);

    // L'IPI est asynchrone : on laisse aux destinataires le temps d'arriver.
    for (std::uint64_t spins = 0;
         spins < 50'000'000 && g_reveils.Load() < autres; ++spins) {
        HAL::CPU::Relax();
    }

    KTEST_EXPECT_EQ(g_reveils.Load(), static_cast<std::uint64_t>(autres));

    aura::kernel::SetIpiAction(aura::kernel::IpiReason::Wakeup, nullptr);
}

REGISTER_TEST(ipi, une_raison_se_fusionne, aura::kernel::test::Phase::Smp, 111) {
    const std::size_t autres = aura::kernel::Topology().OnlineCount() - 1;
    if (autres == 0) {
        return;
    }

    aura::kernel::SetIpiAction(aura::kernel::IpiReason::Wakeup, &CompterUnReveil);
    g_reveils.Store(0);

    // Trois envois coup sur coup. Le champ de bits fusionne les raisons : le
    // destinataire peut n'en traiter qu'une, et c'est correct — « reveille-toi »
    // trois fois ne veut rien dire de plus qu'une fois. Ce qu'on exige, c'est
    // qu'au moins une soit traitee, et qu'aucun envoi ne soit perdu au point
    // que le compteur reste a zero.
    for (int envoi = 0; envoi < 3; ++envoi) {
        aura::kernel::SendIpiOthers(aura::kernel::IpiReason::Wakeup);
    }

    for (std::uint64_t spins = 0;
         spins < 50'000'000 && g_reveils.Load() < autres; ++spins) {
        HAL::CPU::Relax();
    }

    KTEST_EXPECT_GE(g_reveils.Load(), static_cast<std::uint64_t>(autres));
    KTEST_EXPECT_LE(g_reveils.Load(), static_cast<std::uint64_t>(autres * 3));

    aura::kernel::SetIpiAction(aura::kernel::IpiReason::Wakeup, nullptr);
}

REGISTER_TEST(shootdown, les_autres_coeurs_invalident, aura::kernel::test::Phase::Smp, 112) {
    const std::size_t autres = aura::kernel::Topology().OnlineCount() - 1;

    const std::uint64_t avant = aura::kernel::ShootdownCount();

    // Une plage quelconque : ce qu'on mesure n'est pas l'effet de
    // l'invalidation — invisible par construction — mais le fait que chaque
    // coeur distant l'ait bel et bien executee et acquittee.
    aura::kernel::ShootdownRange(aura::kernel::memory::VirtualRange::FromLength(
        aura::kernel::memory::VirtualAddress{0x2000'0000}, 4 * Page::SIZE));

    const std::uint64_t apres = aura::kernel::ShootdownCount();

    // Un coeur distant par invalidation : ni moins — l'emetteur aurait alors
    // repris la main sans garantie — ni un compte qui n'avance pas du tout.
    KTEST_EXPECT_EQ(apres - avant, static_cast<std::uint64_t>(autres));
}

REGISTER_TEST(shootdown, l_emetteur_attend_reellement, aura::kernel::test::Phase::Smp, 113) {
    const std::size_t autres = aura::kernel::Topology().OnlineCount() - 1;
    if (autres == 0) {
        return;
    }

    // Dix invalidations de suite. Si l'emetteur ne faisait qu'envoyer sans
    // attendre, le compte des invalidations distantes serait inferieur au
    // nombre d'envois — les demandes se recouvriraient et seraient fusionnees.
    const std::uint64_t avant = aura::kernel::ShootdownCount();

    for (int tour = 0; tour < 10; ++tour) {
        aura::kernel::ShootdownAll();
    }

    KTEST_EXPECT_EQ(aura::kernel::ShootdownCount() - avant,
                    static_cast<std::uint64_t>(autres * 10));
}

REGISTER_TEST(shootdown, survit_a_la_contention_sur_verrou, aura::kernel::test::Phase::Smp, 114) {
    const std::size_t autres = aura::kernel::Topology().OnlineCount() - 1;
    if (autres == 0) {
        return;
    }

    // Le cas qui aurait bloque sans le crochet des boucles d'attente : une
    // invalidation demandee alors que les autres coeurs se disputent un verrou,
    // interruptions masquees. Sans SpinHook, aucun d'eux ne repondrait, et
    // l'emetteur tournerait jusqu'a expiration du delai.
    g_protege = 0;

    const std::uint64_t avant = aura::kernel::ShootdownCount();

    // Les secondaires martelent le verrou pendant que ce coeur invalide.
    aura::kernel::SetIpiAction(aura::kernel::IpiReason::Wakeup, &IncrementerSousVerrou);
    aura::kernel::SendIpiOthers(aura::kernel::IpiReason::Wakeup);

    for (int tour = 0; tour < 20; ++tour) {
        aura::kernel::ShootdownAll();
    }

    KTEST_EXPECT_EQ(aura::kernel::ShootdownCount() - avant,
                    static_cast<std::uint64_t>(autres * 20));

    aura::kernel::SetIpiAction(aura::kernel::IpiReason::Wakeup, nullptr);
}
