/**
 * @file test_sched.cpp
 * @brief Tests de l'ordonnanceur et des fils d'exécution.
 *
 * Ils ne se contentent pas de vérifier des états : ils **font tourner des fils**
 * et comptent ce que chacun a produit. Un compteur qui n'avance pas dénonce un
 * fil jamais élu ; une somme fausse dénonce une commutation qui perd du travail.
 */

#include "cpu/ipi.hpp"
#include "cpu/topology.hpp"
#include "hal/timer.hpp"
#include "memory/sync/atomic.hpp"
#include "sched/runtime.hpp"
#include "sched/worker.hpp"
#include "sched/work_queue.hpp"
#include "test/framework.hpp"

namespace {

using aura::kernel::memory::Atomic;
using aura::kernel::memory::MemoryOrder;
using aura::kernel::sched::Priority;
using aura::kernel::sched::PRIORITY_NORMAL;
using aura::kernel::sched::Task;
using aura::kernel::sched::TaskClass;
using aura::kernel::sched::Thread;
using aura::kernel::sched::ThreadState;

/// Compteurs alimentés par les fils de test.
Atomic<std::uint64_t> g_tours[4];
Atomic<std::uint64_t> g_ordre{0};

/// Ordre dans lequel les fils ont pris la main pour la première fois.
Atomic<std::uint64_t> g_premier[4];

/// Nombre de tours que chaque fil effectue avant de se terminer.
constexpr std::uint64_t TOURS = 50;

/**
 * @brief Corps d'un fil de test : il compte, rend la main, recommence.
 *
 * Le `Yield` explicite est ce qui prouve le tourniquet : sans lui, le premier
 * fil élu monopoliserait le cœur jusqu'à son terme, et l'alternance ne serait
 * jamais mise à l'épreuve.
 */
void Compteur(void* argument) {
    const auto index = reinterpret_cast<std::uint64_t>(argument);

    g_premier[index].Store(g_ordre.FetchAdd(1, MemoryOrder::Relaxed) + 1,
                           MemoryOrder::Release);

    for (std::uint64_t tour = 0; tour < TOURS; ++tour) {
        g_tours[index].FetchAdd(1, MemoryOrder::Relaxed);
        (void)aura::kernel::sched::Yield();
    }

    aura::kernel::sched::Exit();
}

void Remettre() {
    for (auto& compteur : g_tours) {
        compteur.Store(0);
    }
    for (auto& premier : g_premier) {
        premier.Store(0);
    }
    g_ordre.Store(0);
}

Atomic<std::uint64_t> g_task_runs{0};
Atomic<std::uint64_t> g_work_runs{0};
Atomic<std::uint64_t> g_work_last{0};

/// Travail de test : il s'exécute depuis une file, sans fil dédié.
class WorkItem final : public Task {
public:
    WorkItem() = default;
    explicit WorkItem(std::uint64_t id) : m_id(id) {}

    [[nodiscard]] const char* Name() const override { return "work-item"; }
    [[nodiscard]] TaskClass   Class() const override { return TaskClass::Worker; }

    void Run() override {
        g_work_runs.FetchAdd(1, MemoryOrder::Relaxed);
        g_work_last.Store(m_id, MemoryOrder::Release);
    }

private:
    std::uint64_t m_id = 0;
};

/// Tâche de test : elle prouve que le corps abstrait est bien appelé par un fil.
class CountingTask final : public Task {
public:
    explicit CountingTask(TaskClass task_class) : m_class(task_class) {}

    [[nodiscard]] const char* Name() const override { return "tache-test"; }
    [[nodiscard]] TaskClass   Class() const override { return m_class; }

    void Run() override {
        g_task_runs.FetchAdd(1, MemoryOrder::Release);
        m_finished.Store(true, MemoryOrder::Release);
    }

    [[nodiscard]] bool IsFinished() const override {
        return m_finished.Load(MemoryOrder::Acquire);
    }

private:
    TaskClass     m_class;
    Atomic<bool>  m_finished{false};
};

/**
 * @brief Suspend la préemption sur le cœur courant le temps d'une portée.
 *
 * Depuis que la minuterie par cœur préempte, un fil de test qui crée un lot de
 * fils puis inspecte la file peut être commuté entre les deux : la minuterie
 * élit alors l'un des nouveaux fils avant même que le test n'ait fini son
 * installation. Le garde rend cette section atomique vis-à-vis de
 * l'ordonnanceur — le tick lève toujours son drapeau, mais la bascule attend
 * la sortie de la portée.
 */
class GardeSansPreemption {
public:
    GardeSansPreemption() { aura::kernel::Topology().Current().DisablePreemption(); }
    ~GardeSansPreemption() { (void)aura::kernel::Topology().Current().EnablePreemption(); }

    GardeSansPreemption(const GardeSansPreemption&)            = delete;
    GardeSansPreemption& operator=(const GardeSansPreemption&) = delete;
};

/// Compteur d'IPI reçus, alimenté par une action détournée le temps d'un test.
Atomic<std::uint64_t> g_ipi_recus{0};

/// Action d'IPI de test : compte les livraisons sur le cœur qui la traite.
void NoterUnIpi() {
    g_ipi_recus.FetchAdd(1, MemoryOrder::Release);
}

/// Fait tourner l'ordonnanceur jusqu'à ce que la file se vide.
void Drainer() {
    for (int garde = 0; garde < 100'000; ++garde) {
        if (aura::kernel::sched::CurrentScheduler().ReadyCount() == 0) {
            return;
        }
        (void)aura::kernel::sched::Yield();
    }
}

} /* namespace */

REGISTER_TEST(sched, ordonnanceur_en_service, aura::kernel::test::Phase::Smp, 120) {
    auto& scheduler = aura::kernel::sched::CurrentScheduler();

    KTEST_ASSERT_TRUE(scheduler.IsReady());

    // Le fil courant est le fil de repos tant qu'aucun autre n'a été créé : un
    // cœur n'est jamais sans fil, sans quoi il n'aurait aucune pile où revenir.
    Thread* courant = scheduler.Current();
    KTEST_ASSERT_NE(courant, nullptr);
    KTEST_EXPECT_EQ(courant, scheduler.Idle());
    KTEST_EXPECT_EQ(courant->State(), ThreadState::Running);
    KTEST_EXPECT_TRUE(courant->Name() == aura::kernel::lib::StringView{"repos"});
}

REGISTER_TEST(sched, transitions_d_etat, aura::kernel::test::Phase::Smp, 121) {
    using aura::kernel::sched::Thread;

    // Les transitions permises...
    KTEST_EXPECT_TRUE(Thread::IsTransitionAllowed(ThreadState::Created,
                                                  ThreadState::Ready));
    KTEST_EXPECT_TRUE(Thread::IsTransitionAllowed(ThreadState::Ready,
                                                  ThreadState::Running));
    KTEST_EXPECT_TRUE(Thread::IsTransitionAllowed(ThreadState::Running,
                                                  ThreadState::Blocked));
    KTEST_EXPECT_TRUE(Thread::IsTransitionAllowed(ThreadState::Blocked,
                                                  ThreadState::Ready));

    // ...et celles qui ne le sont pas. Un fil terminé a rendu sa pile : le
    // réélire ferait s'exécuter du code sur de la mémoire redistribuée.
    KTEST_EXPECT_FALSE(Thread::IsTransitionAllowed(ThreadState::Terminated,
                                                   ThreadState::Ready));
    KTEST_EXPECT_FALSE(Thread::IsTransitionAllowed(ThreadState::Terminated,
                                                   ThreadState::Running));
    KTEST_EXPECT_FALSE(Thread::IsTransitionAllowed(ThreadState::Created,
                                                   ThreadState::Running));
    KTEST_EXPECT_FALSE(Thread::IsTransitionAllowed(ThreadState::Blocked,
                                                   ThreadState::Running));
}

REGISTER_TEST(sched, un_fil_s_execute_reellement, aura::kernel::test::Phase::Smp, 122) {
    Remettre();

    const std::uint64_t commutations =
        aura::kernel::sched::CurrentScheduler().SwitchCount();

    {
        const GardeSansPreemption garde;

        auto fil = aura::kernel::sched::Spawn(&Compteur, reinterpret_cast<void*>(0ull),
                                        "compteur-0");
        KTEST_ASSERT_TRUE(fil.IsSome());
        KTEST_EXPECT_EQ(aura::kernel::sched::CurrentScheduler().ReadyCount(), std::size_t{1});
    }

    Drainer();

    // Le fil a bien tourné, jusqu'au bout, et sa terminaison l'a retiré de la file.
    KTEST_EXPECT_EQ(g_tours[0].Load(), TOURS);
    KTEST_EXPECT_EQ(aura::kernel::sched::CurrentScheduler().ReadyCount(), std::size_t{0});
    KTEST_EXPECT_GT(aura::kernel::sched::CurrentScheduler().SwitchCount(), commutations);

    KTEST_EXPECT_EQ(aura::kernel::sched::Reap(), std::size_t{1});
}

REGISTER_TEST(sched, une_tache_abstraite_s_execute, aura::kernel::test::Phase::Smp, 134) {
    g_task_runs.Store(0);

    CountingTask tache{TaskClass::Worker};
    const auto fil = aura::kernel::sched::Spawn(tache);
    KTEST_ASSERT_TRUE(fil.IsSome());
    KTEST_EXPECT_EQ(fil.Unwrap()->Class(), TaskClass::Worker);

    Drainer();

    KTEST_EXPECT_EQ(g_task_runs.Load(), std::uint64_t{1});
    KTEST_EXPECT_TRUE(tache.IsFinished());
    KTEST_EXPECT_EQ(aura::kernel::sched::Reap(), std::size_t{1});
}

REGISTER_TEST(sched, la_file_de_travail_est_bornee, aura::kernel::test::Phase::Smp, 135) {
    g_work_runs.Store(0);
    g_work_last.Store(0);

    aura::kernel::sched::WorkQueue queue;
    KTEST_EXPECT_TRUE(queue.IsEmpty());
    KTEST_EXPECT_FALSE(queue.RunOne());

    WorkItem premier{1};
    WorkItem second{2};
    KTEST_ASSERT_TRUE(queue.Submit(premier));
    KTEST_ASSERT_TRUE(queue.Submit(second));
    KTEST_EXPECT_EQ(queue.Count(), std::size_t{2});

    KTEST_EXPECT_EQ(queue.Drain(), std::size_t{2});
    KTEST_EXPECT_EQ(g_work_runs.Load(), std::uint64_t{2});
    KTEST_EXPECT_EQ(g_work_last.Load(), std::uint64_t{2});
    KTEST_EXPECT_TRUE(queue.IsEmpty());

    WorkItem items[aura::kernel::sched::WorkQueue::CAPACITY + 1];
    for (std::size_t index = 0; index < aura::kernel::sched::WorkQueue::CAPACITY; ++index) {
        KTEST_ASSERT_TRUE(queue.Submit(items[index]));
    }
    KTEST_EXPECT_TRUE(queue.IsFull());
    KTEST_EXPECT_FALSE(queue.Submit(items[aura::kernel::sched::WorkQueue::CAPACITY]));
    KTEST_EXPECT_EQ(queue.Drain(), aura::kernel::sched::WorkQueue::CAPACITY);
    KTEST_EXPECT_TRUE(queue.IsEmpty());
}

REGISTER_TEST(sched, un_travailleur_draine_la_file, aura::kernel::test::Phase::Smp, 136) {
    g_work_runs.Store(0);
    g_work_last.Store(0);

    aura::kernel::sched::WorkQueue queue;
    aura::kernel::sched::Worker    worker{queue};

    // Les travaux sont déposés avant le fil : le travailleur est un lot, pas
    // une boucle qui attend indéfiniment.
    WorkItem travaux[4];
    for (WorkItem& travail : travaux) {
        KTEST_ASSERT_TRUE(queue.Submit(travail));
    }

    const auto fil = aura::kernel::sched::Spawn(worker);
    KTEST_ASSERT_TRUE(fil.IsSome());
    KTEST_EXPECT_EQ(fil.Unwrap()->Class(), TaskClass::Worker);

    // Le travailleur et le test se partagent le cœur ; on rend la main jusqu'à
    // ce qu'il ait fini.
    for (int garde = 0;
         garde < 100'000 && fil.Unwrap()->State() != ThreadState::Terminated;
         ++garde) {
        (void)aura::kernel::sched::Yield();
    }

    KTEST_EXPECT_EQ(g_work_runs.Load(), std::uint64_t{4});
    KTEST_EXPECT_TRUE(worker.IsFinished());
    KTEST_EXPECT_EQ(fil.Unwrap()->State(), ThreadState::Terminated);
    KTEST_EXPECT_EQ(aura::kernel::sched::Reap(), std::size_t{1});
}

REGISTER_TEST(sched, le_tourniquet_est_equitable, aura::kernel::test::Phase::Smp, 123) {
    Remettre();

    // Quatre fils de même priorité. Aucun ne doit être servi deux fois avant
    // qu'un autre ne l'ait été une : c'est la définition du tourniquet.
    {
        const GardeSansPreemption garde;

        for (std::uint64_t index = 0; index < 4; ++index) {
            const auto fil = aura::kernel::sched::Spawn(&Compteur,
                                                  reinterpret_cast<void*>(index),
                                                  "compteur", PRIORITY_NORMAL);
            KTEST_ASSERT_TRUE(fil.IsSome());
        }

        KTEST_EXPECT_EQ(aura::kernel::sched::CurrentScheduler().ReadyCount(), std::size_t{4});
    }

    Drainer();

    for (std::uint64_t index = 0; index < 4; ++index) {
        KTEST_EXPECT_EQ(g_tours[index].Load(), TOURS);
        // Chacun a pris la main, et dans l'ordre où il a été mis en file.
        KTEST_EXPECT_EQ(g_premier[index].Load(), index + 1);
    }

    KTEST_EXPECT_EQ(aura::kernel::sched::Reap(), std::size_t{4});
}

REGISTER_TEST(sched, la_priorite_est_respectee, aura::kernel::test::Phase::Smp, 124) {
    Remettre();

    // Créé en second, mais plus urgent : il doit prendre la main en premier.
    // Les deux créations sous garde : un tick glissé entre elles élirait
    // l'ordinaire, seul en file à cet instant, et fausserait l'ordre observé.
    {
        const GardeSansPreemption garde;

        const auto ordinaire = aura::kernel::sched::Spawn(
            &Compteur, reinterpret_cast<void*>(0ull), "ordinaire", Priority{2});
        KTEST_ASSERT_TRUE(ordinaire.IsSome());

        const auto urgent = aura::kernel::sched::Spawn(
            &Compteur, reinterpret_cast<void*>(1ull), "urgent", Priority{0});
        KTEST_ASSERT_TRUE(urgent.IsSome());
    }

    Drainer();

    KTEST_EXPECT_EQ(g_premier[1].Load(), std::uint64_t{1});
    KTEST_EXPECT_EQ(g_premier[0].Load(), std::uint64_t{2});

    KTEST_EXPECT_EQ(aura::kernel::sched::Reap(), std::size_t{2});
}

REGISTER_TEST(sched, le_repos_reprend_la_main, aura::kernel::test::Phase::Smp, 125) {
    Remettre();

    auto& scheduler = aura::kernel::sched::CurrentScheduler();

    const auto fil = aura::kernel::sched::Spawn(&Compteur, reinterpret_cast<void*>(0ull),
                                          "bref");
    KTEST_ASSERT_TRUE(fil.IsSome());

    Drainer();

    // La file vidée, c'est le fil de repos qui a la main. Sans lui, l'élection
    // ne rendrait rien et le cœur n'aurait plus de contexte valide.
    KTEST_EXPECT_EQ(scheduler.ReadyCount(), std::size_t{0});
    KTEST_EXPECT_EQ(scheduler.Current(), scheduler.Idle());
    KTEST_EXPECT_EQ(scheduler.Idle()->State(), ThreadState::Running);

    KTEST_EXPECT_EQ(aura::kernel::sched::Reap(), std::size_t{1});
}

REGISTER_TEST(sched, chaque_coeur_a_son_ordonnanceur, aura::kernel::test::Phase::Smp, 126) {
    auto& topology = aura::kernel::Topology();

    // Deux cœurs partageant un ordonnanceur se disputeraient une file unique, et
    // chaque commutation deviendrait un point de contention entre tous.
    for (std::size_t left = 0; left < topology.Count(); ++left) {
        const aura::kernel::CpuId premier{static_cast<aura::kernel::CpuId::ValueType>(left)};
        auto& un = aura::kernel::sched::SchedulerOf(premier);

        for (std::size_t right = left + 1; right < topology.Count(); ++right) {
            const aura::kernel::CpuId second{static_cast<aura::kernel::CpuId::ValueType>(right)};
            KTEST_EXPECT_NE(&un, &aura::kernel::sched::SchedulerOf(second));
        }
    }

    // Et chaque cœur en ligne a son propre fil de repos, avec sa propre pile.
    for (std::size_t index = 0; index < topology.Count(); ++index) {
        const aura::kernel::CpuId cpu{static_cast<aura::kernel::CpuId::ValueType>(index)};
        const auto* local = topology.GetCpu(cpu).UnwrapOr(nullptr);
        KTEST_ASSERT_NE(local, nullptr);

        if (local->Status() != aura::kernel::CpuStatus::Online) {
            continue;
        }
        KTEST_EXPECT_TRUE(aura::kernel::sched::SchedulerOf(cpu).IsReady());
        KTEST_EXPECT_NE(aura::kernel::sched::SchedulerOf(cpu).Idle(), nullptr);
    }
}

REGISTER_TEST(sched, la_preemption_s_imbrique, aura::kernel::test::Phase::Smp, 127) {
    auto& local = aura::kernel::Topology().Current();

    KTEST_ASSERT_TRUE(local.IsPreemptible());

    // Un compteur, et non un booléen : deux sections critiques imbriquées ne
    // doivent pas rendre la main à la première sortie.
    local.DisablePreemption();
    KTEST_EXPECT_FALSE(local.IsPreemptible());

    local.DisablePreemption();
    KTEST_EXPECT_EQ(local.PreemptionDepth(), std::uint32_t{2});

    KTEST_EXPECT_FALSE(local.EnablePreemption());
    KTEST_EXPECT_FALSE(local.IsPreemptible());

    KTEST_EXPECT_TRUE(local.EnablePreemption());
    KTEST_EXPECT_TRUE(local.IsPreemptible());
}

REGISTER_TEST(sched, le_tick_alimente_l_ordonnanceur, aura::kernel::test::Phase::Smp, 128) {
    auto& scheduler = aura::kernel::sched::CurrentScheduler();

    const std::uint64_t avant = scheduler.TickCount();

    // La minuterie tourne depuis l'étape 5 de kmain : quelques millisecondes
    // suffisent à le prouver. Sans cette liaison, aucun quantum ne s'épuiserait
    // et la préemption ne partirait jamais.
    HAL::Timer::SleepMs(20);

    KTEST_EXPECT_GT(scheduler.TickCount(), avant);
}

REGISTER_TEST(sched, l_ipi_de_reordonnancement_atteint_sa_cible, aura::kernel::test::Phase::Smp, 129) {
    auto& topology = aura::kernel::Topology();
    if (topology.OnlineCount() < 2) {
        return;
    }

    // Un cœur au repos ignore qu'on lui a confié du travail tant que rien ne
    // l'interrompt : c'est tout l'objet de cette raison d'IPI.
    const aura::kernel::CpuId cible{1};
    auto& distant = aura::kernel::sched::SchedulerOf(cible);

    KTEST_ASSERT_TRUE(distant.IsReady());

    // Le drapeau du destinataire, levé par l'émetteur avant l'envoi, ne peut
    // plus être observé directement : depuis que la minuterie par cœur préempte,
    // le cœur visé le consomme à sa première interruption en réélisant son fil
    // de repos. On prouve donc la livraison autrement — en détournant le temps
    // d'un test une raison d'IPI inutilisée vers un compteur, et en l'envoyant
    // au seul cœur visé.
    aura::kernel::SetIpiAction(aura::kernel::IpiReason::Stop, &NoterUnIpi);
    const std::uint64_t recus_avant = g_ipi_recus.Load(MemoryOrder::Acquire);

    aura::kernel::SendIpi(cible, aura::kernel::IpiReason::Stop);

    bool ipi_servi = false;
    for (std::uint64_t attente = 0; attente < 200'000'000 && !ipi_servi; ++attente) {
        if (g_ipi_recus.Load(MemoryOrder::Acquire) > recus_avant) {
            ipi_servi = true;
        }
        HAL::CPU::Relax();
    }
    aura::kernel::SetIpiAction(aura::kernel::IpiReason::Stop, nullptr);
    KTEST_EXPECT_TRUE(ipi_servi);

    // Sur soi-même, la demande se traite sans interruption et sans IPI. Sous
    // garde : sinon un tick, entre la pose du drapeau et sa lecture, le
    // consommerait par le même chemin de sortie d'interruption.
    {
        const GardeSansPreemption garde;

        auto& local = aura::kernel::sched::CurrentScheduler();
        aura::kernel::sched::RequestReschedule(topology.Current().Id());
        KTEST_EXPECT_TRUE(local.NeedsReschedule());

        // Le drapeau se consomme : sans file, Reschedule ne commute rien mais
        // reprend la main proprement.
        (void)local.Reschedule();
        KTEST_EXPECT_FALSE(local.NeedsReschedule());
    }
}

// ============================================================================
// EXÉCUTION SUR LES CŒURS SECONDAIRES
// ============================================================================

namespace {

/// Cœur sur lequel chaque fil s'est réellement exécuté, plus un.
Atomic<std::uint64_t> g_execute_sur[8];

/// Corps d'un fil placé : il note son cœur, puis se termine.
void NoterSonCoeur(void* argument) {
    const auto index = reinterpret_cast<std::uint64_t>(argument);

    // La valeur est décalée de un pour distinguer « cœur 0 » de « jamais exécuté ».
    g_execute_sur[index].Store(aura::kernel::Topology().Current().Id().Value() + 1,
                               MemoryOrder::Release);

    aura::kernel::sched::Exit();
}

} /* namespace */

REGISTER_TEST(sched, un_fil_s_execute_sur_le_coeur_vise, aura::kernel::test::Phase::Smp, 130) {
    auto& topology = aura::kernel::Topology();
    const std::size_t coeurs = topology.OnlineCount();

    if (coeurs < 2) {
        return;
    }

    for (auto& marqueur : g_execute_sur) {
        marqueur.Store(0);
    }

    // Un fil par cœur secondaire, chacun visant explicitement le sien.
    std::size_t places = 0;
    for (std::size_t index = 1; index < coeurs && index < 8; ++index) {
        const aura::kernel::CpuId cible{static_cast<aura::kernel::CpuId::ValueType>(index)};

        const auto fil = aura::kernel::sched::SpawnOn(
            cible, &NoterSonCoeur, reinterpret_cast<void*>(index), "place");
        KTEST_ASSERT_TRUE(fil.IsSome());
        KTEST_EXPECT_EQ(fil.Unwrap()->Affinity().Value(), cible.Value());
        ++places;
    }

    // Les cœurs secondaires sont dans leur fil de repos : ils élisent le fil dès
    // que l'IPI de réordonnancement les réveille.
    //
    // L'attente porte sur les **terminaisons**, et non sur les marqueurs. Un fil
    // écrit son marqueur *avant* d'appeler `Exit`, et il lui reste alors à
    // basculer : attendre le marqueur reviendrait à reprendre la main pendant
    // que le fil s'exécute encore, et `Reap` ne trouverait rien à reprendre.
    std::size_t repris = 0;
    for (std::uint64_t attente = 0; attente < 200'000'000 && repris < places;
         ++attente) {
        repris += aura::kernel::sched::Reap();
        HAL::CPU::Relax();
    }

    KTEST_EXPECT_EQ(repris, places);

    // Chaque fil doit s'être exécuté, et **sur le cœur visé** : c'est ce que le
    // placement promet, et rien d'autre ne le démontre.
    for (std::size_t index = 1; index <= places; ++index) {
        KTEST_EXPECT_EQ(g_execute_sur[index].Load(), static_cast<std::uint64_t>(index + 1));
    }

    // Le cœur d'amorçage n'a exécuté aucun d'eux.
    KTEST_EXPECT_EQ(g_execute_sur[0].Load(), std::uint64_t{0});
}

namespace {

/// Compteurs du duel « fil vorace » / « victime » sur un cœur secondaire.
Atomic<std::uint64_t> g_vorace{0};
Atomic<std::uint64_t> g_victime{0};
Atomic<bool>          g_arret_vorace{false};

/// Nombre de tours que la victime doit accomplir pour prouver la préemption.
constexpr std::uint64_t TOURS_VICTIME = 5;

/**
 * @brief Fil qui ne rend **jamais** la main de lui-même.
 *
 * Il ne peut quitter le cœur que si la minuterie l'en chasse. Sans préemption,
 * il le monopoliserait jusqu'à l'arrêt du noyau.
 */
void FilVorace(void*) {
    while (!g_arret_vorace.Load(MemoryOrder::Acquire)) {
        g_vorace.FetchAdd(1, MemoryOrder::Relaxed);
    }
    aura::kernel::sched::Exit();
}

/**
 * @brief Fil placé sur le même cœur que le vorace, sans jamais appeler `Yield`.
 *
 * S'il progresse, c'est que la minuterie du cœur a préempté le vorace pour lui
 * rendre la main : c'est exactement ce que le test veut prouver.
 */
void FilVictime(void*) {
    for (std::uint64_t tour = 0; tour < TOURS_VICTIME; ++tour) {
        g_victime.FetchAdd(1, MemoryOrder::Relaxed);

        // Un peu de travail, pour que la progression demande plusieurs quanta et
        // ne tienne pas dans un seul passage.
        for (int spin = 0; spin < 100'000; ++spin) {
            HAL::CPU::Relax();
        }
    }
    aura::kernel::sched::Exit();
}

} /* namespace */

REGISTER_TEST(sched, la_minuterie_des_secondaires_bat, aura::kernel::test::Phase::Smp, 132) {
    auto& topology = aura::kernel::Topology();
    if (topology.OnlineCount() < 2) {
        return;
    }

    const aura::kernel::CpuId cible{1};
    const std::uint64_t avant = aura::kernel::sched::SchedulerOf(cible).TickCount();

    HAL::Timer::SleepMs(50);

    // Le cœur secondaire est au repos, mais sa minuterie doit battre : c'est
    // elle qui alimentera son ordonnanceur quand un fil y tournera.
    KTEST_EXPECT_GT(aura::kernel::sched::SchedulerOf(cible).TickCount(), avant);
}

REGISTER_TEST(sched, un_fil_non_cooperatif_est_preempte, aura::kernel::test::Phase::Smp, 133) {
    auto& topology = aura::kernel::Topology();
    if (topology.OnlineCount() < 2) {
        return; // Sans cœur secondaire, rien à préempter ailleurs.
    }

    g_vorace.Store(0);
    g_victime.Store(0);
    g_arret_vorace.Store(false);

    const aura::kernel::CpuId cible{1};
    const std::uint64_t commut_avant =
        aura::kernel::sched::SchedulerOf(cible).SwitchCount();

    // Le vorace d'abord : le cœur secondaire l'élit et s'y enferme.
    const auto vorace = aura::kernel::sched::SpawnOn(cible, &FilVorace, nullptr, "vorace");
    KTEST_ASSERT_TRUE(vorace.IsSome());

    // Puis la victime, sur le même cœur. Elle ne tournera que si le vorace est
    // chassé par la minuterie.
    const auto victime = aura::kernel::sched::SpawnOn(cible, &FilVictime, nullptr, "victime");
    KTEST_ASSERT_TRUE(victime.IsSome());

    bool preemptee = false;
    bool vorace_a_tourne = false;
    for (std::uint64_t attente = 0;
         attente < 400'000'000 && !(preemptee && vorace_a_tourne); ++attente) {
        if (g_victime.Load(MemoryOrder::Relaxed) >= TOURS_VICTIME) {
            preemptee = true;
        }
        if (g_vorace.Load(MemoryOrder::Relaxed) != 0) {
            vorace_a_tourne = true;
        }
        HAL::CPU::Relax();
    }

    // La victime a progressé jusqu'au bout : le vorace a bien été chassé du cœur
    // par la minuterie, alors qu'il ne rendait jamais la main de lui-même.
    KTEST_EXPECT_TRUE(preemptee);

    // Le vorace a lui aussi tourné : le tourniquet lui rend la main entre deux
    // passages de la victime, donc la préemption partage réellement le cœur.
    KTEST_EXPECT_TRUE(vorace_a_tourne);

    // Et cela s'est traduit par de vraies commutations sur ce cœur.
    KTEST_EXPECT_GT(aura::kernel::sched::SchedulerOf(cible).SwitchCount(), commut_avant);

    // Arrêt du vorace, puis récupération des deux fils.
    g_arret_vorace.Store(true, MemoryOrder::Release);

    std::size_t repris = 0;
    for (std::uint64_t attente = 0; attente < 200'000'000 && repris < 2; ++attente) {
        repris += aura::kernel::sched::Reap();
        HAL::CPU::Relax();
    }
    KTEST_EXPECT_EQ(repris, std::size_t{2});
}

REGISTER_TEST(sched, un_coeur_eteint_refuse_le_fil, aura::kernel::test::Phase::Smp, 131) {
    // Confier un fil à un cœur qui n'est pas en ligne le laisserait en file sans
    // que personne ne l'élise : la mémoire serait perdue et le travail jamais
    // fait, sans le moindre message.
    const aura::kernel::CpuId inexistant{
        static_cast<aura::kernel::CpuId::ValueType>(aura::kernel::MAX_CPUS - 1)};

    const auto refuse = aura::kernel::sched::SpawnOn(inexistant, &NoterSonCoeur, nullptr,
                                               "perdu");
    KTEST_EXPECT_TRUE(refuse.IsNone());
}
