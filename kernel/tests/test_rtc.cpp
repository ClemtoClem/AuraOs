/**
 * @file test_rtc.cpp
 * @brief Tests de l'horloge temps réel et de son arithmétique de calendrier.
 *
 * L'arithmétique se teste sur des dates connues, sans matériel : c'est
 * précisément pour cela qu'elle est exposée séparément. Le circuit, lui, ne peut
 * être vérifié que par vraisemblance — personne ne sait quelle heure il est
 * censé être — mais une horloge fausse se trahit vite dès qu'on lui demande
 * d'être monotone et cohérente avec elle-même.
 */

#include "hal/cpu.hpp"
#include "hal/rtc.hpp"
#include "hal/timer.hpp"
#include "test/framework.hpp"

namespace {

#undef unix

using HAL::Rtc::DateTime;

/// Une date, et les secondes qu'elle vaut depuis l'époque.
struct Repere {
    DateTime      date;
    std::uint64_t unix;
};

/**
 * @brief Dates de référence, vérifiées indépendamment.
 *
 * Elles couvrent ce qui casse : l'époque elle-même, une année bissextile
 * ordinaire, un 29 février, une année séculaire **non** bissextile (1900 n'en
 * est pas une, 2000 en est une — c'est la règle des quatre cents ans), et une
 * date postérieure au débordement des compteurs de 32 bits.
 */
constexpr Repere REPERES[] = {
    {{1970, 1, 1, 0, 0, 0}, 0},
    {{1970, 1, 1, 0, 0, 1}, 1},
    {{1970, 1, 2, 0, 0, 0}, 86'400},
    {{1972, 2, 29, 12, 0, 0}, 68'212'800},          // 1972 est bissextile
    {{2000, 2, 29, 0, 0, 0}, 951'782'400},          // 2000 aussi : multiple de 400
    {{2001, 1, 1, 0, 0, 0}, 978'307'200},
    {{2024, 2, 29, 23, 59, 59}, 1'709'251'199},
    {{2038, 1, 19, 3, 14, 8}, 2'147'483'648},       // au-delà des 32 bits signés
    {{2100, 3, 1, 0, 0, 0}, 4'107'542'400},         // 2100 n'est PAS bissextile
};

} /* namespace */

REGISTER_TEST(rtc, la_conversion_vers_l_epoque, aura::kernel::test::Phase::Core, 70) {
    for (const Repere& repere : REPERES) {
        KTEST_ASSERT_EQ(HAL::Rtc::ToUnixTime(repere.date), repere.unix);
    }
}

REGISTER_TEST(rtc, la_conversion_depuis_l_epoque, aura::kernel::test::Phase::Core, 71) {
    for (const Repere& repere : REPERES) {
        const DateTime obtenu = HAL::Rtc::FromUnixTime(repere.unix);

        KTEST_ASSERT_EQ(obtenu.year, repere.date.year);
        KTEST_ASSERT_EQ(obtenu.month, repere.date.month);
        KTEST_ASSERT_EQ(obtenu.day, repere.date.day);
        KTEST_ASSERT_EQ(obtenu.hour, repere.date.hour);
        KTEST_ASSERT_EQ(obtenu.minute, repere.date.minute);
        KTEST_ASSERT_EQ(obtenu.second, repere.date.second);
    }
}

REGISTER_TEST(rtc, les_deux_conversions_sont_reciproques, aura::kernel::test::Phase::Core, 72) {
    // Un aller-retour sur un demi-siècle, par pas irrégulier pour ne pas tomber
    // toujours au même endroit du mois. Chaque écart entre les deux fonctions —
    // un jour bissextile compté d'un côté et pas de l'autre, par exemple — se
    // manifeste ici et nulle part ailleurs.
    constexpr std::uint64_t PAS = 1'000'003;   // premier, donc mal aligné exprès

    for (std::uint64_t instant = 0; instant < 1'800'000'000ull; instant += PAS) {
        const DateTime      date  = HAL::Rtc::FromUnixTime(instant);
        const std::uint64_t retour = HAL::Rtc::ToUnixTime(date);

        KTEST_ASSERT_EQ(retour, instant);
    }
}

REGISTER_TEST(rtc, une_date_invalide_est_refusee, aura::kernel::test::Phase::Core, 73) {
    // `ToUnixTime` ne devine pas : une date impossible rend zéro plutôt qu'un
    // nombre plausible. Rendre un résultat pour un mois 13 reviendrait à
    // masquer le bogue qui l'a produit.
    KTEST_EXPECT_EQ(HAL::Rtc::ToUnixTime(DateTime{2026, 13, 1, 0, 0, 0}),
                    std::uint64_t{0});
    KTEST_EXPECT_EQ(HAL::Rtc::ToUnixTime(DateTime{2026, 1, 0, 0, 0, 0}),
                    std::uint64_t{0});
    KTEST_EXPECT_EQ(HAL::Rtc::ToUnixTime(DateTime{2026, 1, 1, 24, 0, 0}),
                    std::uint64_t{0});
    KTEST_EXPECT_EQ(HAL::Rtc::ToUnixTime(DateTime{1969, 1, 1, 0, 0, 0}),
                    std::uint64_t{0});
}

REGISTER_TEST(rtc, le_circuit_donne_une_date_vraisemblable, aura::kernel::test::Phase::Core, 74) {
    if (!HAL::Rtc::IsAvailable()) {
        // Une machine sans circuit reste une machine valide : elle ne sait
        // simplement pas horodater.
        return;
    }

    HAL::Rtc::DateTime maintenant{};
    KTEST_ASSERT_TRUE(HAL::Rtc::Read(maintenant));

    // Aucun test ne peut savoir l'heure qu'il est. Il peut en revanche exiger
    // que ce soit une date : ce noyau a été écrit après 2020, et une horloge
    // qui annoncerait 1970 ou 2200 serait mal lue plutôt que mal réglée.
    KTEST_EXPECT_TRUE(maintenant.IsValid());
    KTEST_EXPECT_GE(maintenant.year, std::uint16_t{2020});
    KTEST_EXPECT_LE(maintenant.year, std::uint16_t{2100});

    // Et la lecture doit traverser l'arithmétique sans se déformer.
    KTEST_EXPECT_GT(HAL::Rtc::UnixTime(), std::uint64_t{1'577'836'800});  // 2020
}

REGISTER_TEST(rtc, le_circuit_avance, aura::kernel::test::Phase::Smp, 145) {
    if (!HAL::Rtc::IsAvailable()) {
        return;
    }

    // Le vrai piège d'une horloge n'est pas d'être fausse, c'est d'être figée :
    // une lecture qui échoue à mi-chemin et rend toujours le même instant a
    // toutes les apparences du bon fonctionnement.
    //
    // On guette le changement plutôt que de dormir une durée fixe. Le circuit ne
    // compte qu'en secondes entières, et l'on peut arriver juste après un
    // battement : dormir assez pour être sûr coûterait plus d'une seconde à
    // *chaque* démarrage, pour une attente réelle deux fois moindre en moyenne.
    const std::uint64_t debut = HAL::Rtc::UnixTime();

    const std::uint64_t depart_ticks = HAL::Timer::Ticks();
    std::uint64_t       fin          = debut;

    // Deux secondes de battements au plus : au-delà, c'est que le circuit ne
    // bouge pas, et c'est précisément ce qu'on cherche à dénoncer.
    while (fin == debut && HAL::Timer::Ticks() - depart_ticks < 2000) {
        HAL::CPU::Halt();
        fin = HAL::Rtc::UnixTime();
    }

    KTEST_EXPECT_GT(fin, debut);

    // Et il ne doit pas s'emballer : l'écart mesuré par deux sources
    // indépendantes — le circuit et le compteur de battements — doit concorder.
    KTEST_EXPECT_LE(fin - debut, std::uint64_t{3});
}
