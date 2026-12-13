/**
 * @file test_console.cpp
 * @brief Tests de la console indépendants de l'architecture.
 *
 * Ce que le rendu produit réellement se vérifie là où il y a quelque chose à
 * relire — l'écran texte du x86_64, dans `arch/x86_64/test_x86.cpp`. Ici on
 * éprouve ce qui vaut partout : la cohérence du contrat, la solidité de l'API
 * d'erreur, et le fait qu'aucune entrée ne fasse trébucher le moteur.
 */
#include "kernel/console.hpp"
#include "test/framework.hpp"

using aura::kernel::Console::ConsoleError;

REGISTER_TEST(console, chaque_erreur_se_decrit, aura::kernel::test::Phase::Core, 90) {
    // Une erreur sans message est une erreur qu'on ne diagnostique pas. La
    // table de description doit couvrir l'énumération entière — un `default:`
    // silencieux la laisserait diverger à la prochaine valeur ajoutée.
    static constexpr ConsoleError TOUTES[] = {
        ConsoleError::NoOutput,
        ConsoleError::NotInitialised,
        ConsoleError::NoTextMatrix,
        ConsoleError::OutOfBounds,
        ConsoleError::InvalidArgument,
        ConsoleError::InvalidUtf8,
        ConsoleError::MalformedSequence,
        ConsoleError::UnsupportedGlyph,
        ConsoleError::TransmitTimeout,
    };

    for (ConsoleError erreur : TOUTES) {
        const char* message = aura::kernel::Console::Describe(erreur);

        KTEST_ASSERT_NE(message, nullptr);
        KTEST_ASSERT_NE(message[0], '\0');

        // Et aucune ne doit retomber sur le message générique : ce serait le
        // signe d'une valeur oubliée dans la table.
        KTEST_EXPECT_FALSE(message[0] == 'e' && message[1] == 'r' &&
                           message[2] == 'r' && message[3] == 'e' &&
                           message[4] == 'u' && message[5] == 'r' &&
                           message[6] == ' ');
    }
}

REGISTER_TEST(console, les_deux_facons_de_savoir_s_accordent, aura::kernel::test::Phase::Core, 91) {
    // `Size` et `MoveTo` renseignent tous deux sur l'existence d'un écran
    // texte. Qu'ils se contredisent serait une incohérence de contrat : un
    // appelant qui interroge l'un et se fie à l'autre serait pris en défaut.
    const bool par_les_dimensions = aura::kernel::Console::Size().IsOk();
    const bool par_le_curseur     = aura::kernel::Console::MoveTo(0, 0).IsOk();

    KTEST_EXPECT_EQ(par_les_dimensions, par_le_curseur);
}

REGISTER_TEST(console, une_position_impossible_est_refusee, aura::kernel::test::Phase::Core, 92) {
    const auto ecran = aura::kernel::Console::Size();

    if (ecran.IsError()) {
        // Sans écran texte, toute position est refusée pour cette raison-là, et
        // c'est la bonne : le dire « hors bornes » laisserait croire qu'une
        // autre position aurait marché.
        KTEST_EXPECT_EQ(ecran.Error(), ConsoleError::NoTextMatrix);
        const auto refuse = aura::kernel::Console::MoveTo(0, 0);
        KTEST_ASSERT_TRUE(refuse.IsError());
        KTEST_EXPECT_EQ(refuse.Error(), ConsoleError::NoTextMatrix);
        return;
    }

    // Avec un écran, c'est le débordement qui est refusé — et une position
    // valide acceptée, sans quoi le test passerait aussi sur une console qui
    // refuserait tout.
    const auto dedans = aura::kernel::Console::MoveTo(0, 0);
    KTEST_EXPECT_TRUE(dedans.IsOk());

    const auto trop_bas = aura::kernel::Console::MoveTo(ecran.Value().rows, 0);
    KTEST_ASSERT_TRUE(trop_bas.IsError());
    KTEST_EXPECT_EQ(trop_bas.Error(), ConsoleError::OutOfBounds);

    const auto trop_loin = aura::kernel::Console::MoveTo(0, ecran.Value().columns);
    KTEST_ASSERT_TRUE(trop_loin.IsError());
    KTEST_EXPECT_EQ(trop_loin.Error(), ConsoleError::OutOfBounds);
}

REGISTER_TEST(console, aucune_entree_ne_fait_trebucher_le_moteur,
              aura::kernel::test::Phase::Core, 93) {
    // Le moteur consomme des octets venus de n'importe où : une chaîne mal
    // formée ne doit ni le bloquer dans un état d'échappement, ni le faire
    // écrire hors de l'écran. On lui donne ce qu'il y a de pire, puis on
    // vérifie qu'il écrit encore.
    aura::kernel::Console::ClearLastError();
    // Séquence d'échappement tronquée, jamais terminée.
    aura::kernel::Console::Print("\x1b[");
    // Octet de continuation UTF-8 sans tête.
    aura::kernel::Console::Print("\x80\x80");
    // Séquence surlongue : « / » écrit sur deux octets, refusée par principe.
    aura::kernel::Console::Print("\xC0\xAF");
    // Tête de séquence puis fin de chaîne : le décodeur reste en suspens.
    aura::kernel::Console::Print("\xC3");
    // Paramètre absurde, et final inconnu.
    aura::kernel::Console::Print("\x1b[99999999999;42~");
    // Le moteur écrit encore, et écrit juste : c'est la seule preuve qui vaille.
    aura::kernel::Console::Print("\n");
    aura::kernel::Console::PrintLine("console : rétablie après entrée malformée");

    const auto ecran = aura::kernel::Console::Size();
    if (ecran.IsOk()) {
        KTEST_EXPECT_TRUE(aura::kernel::Console::MoveTo(0, 0).IsOk());
    }
}

REGISTER_TEST(console, le_texte_accentue_ne_signale_rien, aura::kernel::test::Phase::Core, 94) {
    // Le pendant du test précédent : une entrée **valide** ne doit produire
    // aucune erreur. Sans cette contrepartie, un moteur qui signalerait tout
    // passerait le test de robustesse sans qu'on s'en aperçoive.
    aura::kernel::Console::ClearLastError();
    aura::kernel::Console::PrintLine("Élève, cœur, açaï, où, être, hôte — 0123456789");

    const auto erreur = aura::kernel::Console::LastError();

    if (erreur.IsSome()) {
        // Une seule erreur est tolérable ici, et seulement sans écran texte
        // capable du glyphe : l'e dans l'o est absent de la page de code 437.
        KTEST_EXPECT_EQ(erreur.Unwrap(), ConsoleError::UnsupportedGlyph);
    }
}

REGISTER_TEST(console, les_traces_exigent_un_ecran, aura::kernel::test::Phase::Core, 95) {
    const auto ecran = aura::kernel::Console::Size();

    if (ecran.IsError()) {
        // Sur une machine sans écran texte, le tracé n'a pas de sens et le dit.
        // Il ne doit surtout pas « réussir » en n'écrivant rien : l'appelant
        // croirait avoir dessiné.
        const auto cadre = aura::kernel::Console::DrawBox(0, 0, 3, 10);
        KTEST_ASSERT_TRUE(cadre.IsError());
        KTEST_EXPECT_EQ(cadre.Error(), ConsoleError::NoTextMatrix);

        const auto trait = aura::kernel::Console::HorizontalLine(0, 0, 4);
        KTEST_ASSERT_TRUE(trait.IsError());
        KTEST_EXPECT_EQ(trait.Error(), ConsoleError::NoTextMatrix);
        return;
    }

    // Avec un écran, un tracé qui tient doit réussir.
    KTEST_EXPECT_TRUE(aura::kernel::Console::DrawBox(1, 1, 3, 10).IsOk());
    KTEST_EXPECT_TRUE(aura::kernel::Console::HorizontalLine(5, 1, 10).IsOk());
    KTEST_EXPECT_TRUE(aura::kernel::Console::VerticalLine(1, 20, 4).IsOk());

    // Et l'écran est rendu propre : ce test dessine au milieu du journal.
    (void)aura::kernel::Console::Fill(1, 1, 5, 22, U' ');}
