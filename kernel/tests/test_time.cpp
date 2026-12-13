/**
 * @file test_time.cpp
 * @brief Tests de l'horloge monotone et du routage des interruptions.
 *
 * Deux sources de temps indépendantes cohabitent : le compteur de battements,
 * alimenté par interruption, et le compteur libre du matériel, lu directement.
 * Les faire se confirmer l'une l'autre est le seul moyen de démontrer qu'aucune
 * des deux ne dérive — une horloge fausse ne se dénonce jamais toute seule.
 */

#include "hal/interrupt.hpp"
#include "hal/timer.hpp"
#include "test/framework.hpp"

REGISTER_TEST(horloge, le_compteur_libre_existe, aura::kernel::test::Phase::Smp, 140) {
    // Les trois architectures en ont un : HPET sur x86_64, `CNTVCT_EL0` sur
    // AArch64, le CSR `time` sur RISC-V. Une cadence nulle signifierait qu'aucun
    // n'a été reconnu, et l'horloge monotone rendrait alors toujours zéro.
    KTEST_ASSERT_GT(HAL::Timer::CounterFrequency(), std::uint64_t{0});

    // Elle ne peut pas être plus grossière que le tick : ce serait un compteur
    // moins précis que celui qu'il est censé raffiner.
    KTEST_EXPECT_GE(HAL::Timer::CounterFrequency(),
                    static_cast<std::uint64_t>(HAL::Timer::Frequency()));
}

REGISTER_TEST(horloge, elle_avance_et_ne_recule_jamais, aura::kernel::test::Phase::Smp, 141) {
    const std::uint64_t debut = HAL::Timer::Nanoseconds();
    KTEST_ASSERT_GT(debut, std::uint64_t{0});

    // Un peu de travail, puis relecture. Le compteur est libre : il avance sans
    // qu'aucune interruption n'ait à survenir.
    std::uint64_t apres = debut;
    for (int garde = 0; garde < 1'000'000 && apres == debut; ++garde) {
        apres = HAL::Timer::Nanoseconds();
    }

    KTEST_EXPECT_GT(apres, debut);

    // Monotonie stricte sur une rafale de lectures : un compteur qui reculerait,
    // ne serait-ce qu'une fois, rendrait toute mesure de durée absurde.
    std::uint64_t precedent = apres;
    for (int tour = 0; tour < 64; ++tour) {
        const std::uint64_t courant = HAL::Timer::Nanoseconds();
        KTEST_ASSERT_GE(courant, precedent);
        precedent = courant;
    }
}

REGISTER_TEST(horloge, elle_concorde_avec_le_tick, aura::kernel::test::Phase::Smp, 142) {
    constexpr std::uint64_t ATTENTE_MS = 50;

    const std::uint64_t avant = HAL::Timer::Nanoseconds();
    HAL::Timer::SleepMs(ATTENTE_MS);
    const std::uint64_t ecoule_ns = HAL::Timer::Nanoseconds() - avant;

    // Les deux sources sont indépendantes : l'une compte des interruptions,
    // l'autre lit un compteur matériel. C'est tout l'intérêt de les confronter —
    // une horloge qui dérive ne se dénonce jamais toute seule, et c'est
    // exactement ce test qui a révélé que le PIT, derrière l'IO-APIC, délivrait
    // deux interruptions par période : `SleepMs(50)` ne durait que 25 ms.
    //
    // La borne basse est donc serrée. La haute reste large : `SleepMs` arrondit
    // au tick supérieur, et l'émulation n'est pas temps réel.
    const std::uint64_t attendu_ns = ATTENTE_MS * 1'000'000ull;

    KTEST_EXPECT_GE(ecoule_ns, (attendu_ns * 8) / 10);
    KTEST_EXPECT_LE(ecoule_ns, attendu_ns * 2);
}

REGISTER_TEST(horloge, elle_est_plus_fine_que_le_tick, aura::kernel::test::Phase::Smp, 143) {
    if (HAL::Timer::CounterFrequency() <=
        static_cast<std::uint64_t>(HAL::Timer::Frequency())) {
        // Pas de compteur plus fin que le battement sur cette machine : il n'y a
        // rien à démontrer, et l'horloge monotone reste correcte pour autant.
        return;
    }

    // La preuve tient en une phrase : le compteur bouge **plusieurs fois entre
    // deux battements**. Une horloge bâtie sur le seul tick en serait incapable —
    // elle rendrait exactement la même valeur pendant toute la milliseconde.
    //
    // Encore faut-il se caler sur un front avant d'observer. Démarrer au hasard
    // dans une fenêtre de tick n'en laisse parfois qu'une poignée de
    // nanosecondes, et le test échouait alors une fois sur quatre — non parce que
    // le compteur ne bougeait pas, mais parce qu'on ne lui en laissait pas le
    // temps.
    constexpr int GARDE = 10'000'000;

    const std::uint64_t depart = HAL::Timer::Ticks();
    for (int garde = 0; garde < GARDE && HAL::Timer::Ticks() == depart; ++garde) {
    }

    const std::uint64_t fenetre = HAL::Timer::Ticks();

    std::uint64_t valeurs_distinctes = 1;
    std::uint64_t precedent          = HAL::Timer::Nanoseconds();

    for (int garde = 0; garde < GARDE && HAL::Timer::Ticks() == fenetre &&
                        valeurs_distinctes < 2;
         ++garde) {
        const std::uint64_t courant = HAL::Timer::Nanoseconds();
        if (courant != precedent) {
            ++valeurs_distinctes;
            precedent = courant;
        }
    }

    KTEST_EXPECT_GE(valeurs_distinctes, std::uint64_t{2});
}

REGISTER_TEST(interruptions, le_routage_definitif_est_idempotent,
              aura::kernel::test::Phase::Smp, 144) {
    // `InitRouting` a déjà eu lieu à l'amorçage. Le rappeler ne doit rien casser :
    // sur x86_64 il reprojette un Local APIC déjà projeté et retrouve un IO-APIC
    // déjà en service ; sur les deux autres architectures il n'a rien à faire.
    KTEST_EXPECT_TRUE(HAL::Interrupt::InitRouting());

    // Et le tick continue de tomber : c'est la seule preuve qui vaille que le
    // contrôleur n'a pas été laissé dans un état intermédiaire.
    const std::uint64_t avant = HAL::Timer::Ticks();
    HAL::Timer::SleepMs(20);
    KTEST_EXPECT_GT(HAL::Timer::Ticks(), avant);
}
