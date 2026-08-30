/**
 * @file self_test.cpp
 * @brief Tests du framework de tests lui-meme.
 *
 * Ils ne verifient pas un composant du noyau mais l'outil qui verifiera tous les
 * autres : enregistrement par section, ordre d'execution, comptage des
 * verifications. Sans eux, un framework silencieusement casse laisserait croire
 * que tout va bien.
 */

#include "test/framework.hpp"

namespace {

    /// Temoin partage, pour verifier que l'ordre annonce est bien respecte.
    int g_order_witness = 0;

} /* namespace */

REGISTER_TEST(framework, enregistrement, kernel::test::Phase::Core, 0) {
    // Si la section `ktests` n'etait pas correctement bornee par le script
    // d'edition de liens, le lanceur ne verrait aucun test — et celui-ci ne
    // s'executerait pas. Qu'il tourne prouve deja l'essentiel ; on verifie ici
    // que le compte est coherent.
    KTEST_ASSERT_GE(kernel::test::Runner::Registered(), 1u);
    KTEST_EXPECT_LT(kernel::test::Runner::Registered(), 256u);
}

REGISTER_TEST(framework, comptage_verifications, kernel::test::Phase::Core, 1) {
    KTEST_EXPECT_TRUE(true);
    KTEST_EXPECT_FALSE(false);
    KTEST_EXPECT_EQ(1 + 1, 2);

    // Le compteur est releve *avant* la comparaison : chaque macro KTEST_*
    // comptabilise sa verification avant d'evaluer ses operandes, si bien qu'un
    // ctx.Checks() ecrit directement dans la comparaison se verrait deja
    // incremente par elle.
    const auto verifications = ctx.Checks();
    KTEST_EXPECT_EQ(verifications, 3u);
}

REGISTER_TEST(framework, ordre_premier, kernel::test::Phase::Core, 2) {
    // Ce test porte le rang 2, le suivant le rang 3 : ils doivent s'executer
    // dans cet ordre, quel que soit l'ordre d'edition de liens des objets.
    KTEST_EXPECT_EQ(g_order_witness, 0);
    g_order_witness = 1;
}

REGISTER_TEST(framework, ordre_second, kernel::test::Phase::Core, 3) {
    KTEST_EXPECT_EQ(g_order_witness, 1);
    g_order_witness = 2;
}

REGISTER_TEST(framework, comparaisons, kernel::test::Phase::Core, 4) {
    KTEST_EXPECT_NE(1, 2);
    KTEST_EXPECT_LT(1, 2);
    KTEST_EXPECT_LE(2, 2);
    KTEST_EXPECT_GT(3, 2);
    KTEST_EXPECT_GE(2, 2);

    // Les pointeurs et les enumerations doivent aussi etre comparables et
    // affichables : c'est ce que le noyau manipulera le plus souvent.
    const int    value   = 42;
    const int*   pointer = &value;
    KTEST_EXPECT_NE(pointer, static_cast<const int*>(nullptr));
    KTEST_EXPECT_EQ(*pointer, 42);
    KTEST_EXPECT_EQ(kernel::test::Phase::Core, kernel::test::Phase::Core);
}
