/**
 * @file self_test.cpp
 * @brief Tests du framework de tests lui-meme.
 *
 * Ils ne vérifient pas un composant du noyau mais l'outil qui verifiera tous les
 * autres : enregistrement par section, ordre d'exécution, comptage des
 * vérifications. Sans eux, un framework silencieusement casse laisserait croire
 * que tout va bien.
 */
#include "test/framework.hpp"

namespace {

    /// Témoin partage, pour vérifier que l'ordre annoncé est bien respecté.
    int g_order_witness = 0;
} /* namespace */

REGISTER_TEST(framework, enregistrement, aura::kernel::test::Phase::Core, 0) {
    // Si la section `ktests` n'était pas correctement bornée par le script
    // d'édition de liens, le lanceur ne verrait aucun test — et celui-ci ne
    // s'exécuterait pas. Qu'il tourne prouve déjà l'essentiel ; on vérifie ici
    // que le compte est cohérent.
    KTEST_ASSERT_GE(aura::kernel::test::Runner::Registered(), 1u);
    // Et surtout : qu'aucun test ne soit silencieusement laisse de cote. Le
    // lanceur trie dans un tableau de taille fixe et se contente d'avertir
    // quand il déborde — un avertissement que personne ne lit, et douze tests
    // qui cessent de tourner sans que rien n'échoue. Le dire ici en fait une
    // panne franche.
    KTEST_EXPECT_LE(aura::kernel::test::Runner::Registered(),
                    aura::kernel::test::Runner::Capacity());
}

REGISTER_TEST(framework, comptage_verifications, aura::kernel::test::Phase::Core, 1) {
    KTEST_EXPECT_TRUE(true);
    KTEST_EXPECT_FALSE(false);
    KTEST_EXPECT_EQ(1 + 1, 2);

    // Le compteur est relevé *avant* la comparaison : chaque macro KTEST_*
    // comptabilise sa vérification avant d'evaluer ses operandes, si bien qu'un
    // ctx.Checks() écrit directement dans la comparaison se verrait déjà
    // incremente par elle.
    const auto verifications = ctx.Checks();
    KTEST_EXPECT_EQ(verifications, 3u);
}

REGISTER_TEST(framework, ordre_premier, aura::kernel::test::Phase::Core, 2) {
    // Ce test porte le rang 2, le suivant le rang 3 : ils doivent s'exécuter
    // dans cet ordre, quel que soit l'ordre d'édition de liens des objets.
    KTEST_EXPECT_EQ(g_order_witness, 0);
    g_order_witness = 1;
}

REGISTER_TEST(framework, ordre_second, aura::kernel::test::Phase::Core, 3) {
    KTEST_EXPECT_EQ(g_order_witness, 1);
    g_order_witness = 2;
}

REGISTER_TEST(framework, comparaisons, aura::kernel::test::Phase::Core, 4) {
    KTEST_EXPECT_NE(1, 2);
    KTEST_EXPECT_LT(1, 2);
    KTEST_EXPECT_LE(2, 2);
    KTEST_EXPECT_GT(3, 2);
    KTEST_EXPECT_GE(2, 2);

    // Les pointeurs et les enumerations doivent aussi être comparables et
    // affichables : c'est ce que le noyau manipulera le plus souvent.
    const int
    value   = 42;
    const int*   pointer = &value;
    KTEST_EXPECT_NE(pointer, static_cast<const int*>(nullptr));
    KTEST_EXPECT_EQ(*pointer, 42);
    KTEST_EXPECT_EQ(aura::kernel::test::Phase::Core, aura::kernel::test::Phase::Core);
}
