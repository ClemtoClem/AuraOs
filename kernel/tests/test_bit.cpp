/**
 * @file test_bit.cpp
 * @brief Tests du remplacant freestanding de <bit>.
 *
 * Ces operations sont au cœur des allocateurs a venir : une recherche de trame
 * libre dans un bitmap et le calcul d'un ordre buddy en dependent entierement.
 * Une erreur de decalage y passerait inapercue tres longtemps.
 */

#include <bit>
#include <cstdint>

#include "test/framework.hpp"

REGISTER_TEST(bit, countr_zero, aura::kernel::test::Phase::Core, 10) {
    KTEST_EXPECT_EQ(std::countr_zero(std::uint64_t{1}), 0);
    KTEST_EXPECT_EQ(std::countr_zero(std::uint64_t{2}), 1);
    KTEST_EXPECT_EQ(std::countr_zero(std::uint64_t{8}), 3);
    KTEST_EXPECT_EQ(std::countr_zero(std::uint64_t{1} << 63), 63);

    // Une valeur nulle n'a aucun bit arme : la convention est de renvoyer la
    // largeur du type, ce dont depend le parcours d'un bitmap mot par mot.
    KTEST_EXPECT_EQ(std::countr_zero(std::uint64_t{0}), 64);
    KTEST_EXPECT_EQ(std::countr_zero(std::uint32_t{0}), 32);
    KTEST_EXPECT_EQ(std::countr_zero(std::uint8_t{0}), 8);
}

REGISTER_TEST(bit, countl_zero, aura::kernel::test::Phase::Core, 11) {
    KTEST_EXPECT_EQ(std::countl_zero(std::uint64_t{1}), 63);
    KTEST_EXPECT_EQ(std::countl_zero(std::uint64_t{1} << 63), 0);
    KTEST_EXPECT_EQ(std::countl_zero(std::uint64_t{0}), 64);

    // Les types plus etroits que `unsigned int` passent par __builtin_clz, dont
    // le resultat doit etre corrige de la difference de largeur.
    KTEST_EXPECT_EQ(std::countl_zero(std::uint32_t{1}), 31);
    KTEST_EXPECT_EQ(std::countl_zero(std::uint16_t{1}), 15);
    KTEST_EXPECT_EQ(std::countl_zero(std::uint8_t{1}), 7);
    KTEST_EXPECT_EQ(std::countl_zero(std::uint8_t{0x80}), 0);
}

REGISTER_TEST(bit, popcount, aura::kernel::test::Phase::Core, 12) {
    KTEST_EXPECT_EQ(std::popcount(std::uint64_t{0}), 0);
    KTEST_EXPECT_EQ(std::popcount(std::uint64_t{0xFF}), 8);
    KTEST_EXPECT_EQ(std::popcount(~std::uint64_t{0}), 64);
    KTEST_EXPECT_EQ(std::popcount(std::uint32_t{0xF0F0F0F0}), 16);
}

REGISTER_TEST(bit, puissances_de_deux, aura::kernel::test::Phase::Core, 13) {
    KTEST_EXPECT_TRUE(std::has_single_bit(std::uint64_t{4096}));
    KTEST_EXPECT_FALSE(std::has_single_bit(std::uint64_t{4095}));
    KTEST_EXPECT_FALSE(std::has_single_bit(std::uint64_t{0}));

    KTEST_EXPECT_EQ(std::bit_width(std::uint64_t{0}), 0);
    KTEST_EXPECT_EQ(std::bit_width(std::uint64_t{1}), 1);
    KTEST_EXPECT_EQ(std::bit_width(std::uint64_t{4095}), 12);
    KTEST_EXPECT_EQ(std::bit_width(std::uint64_t{4096}), 13);

    // bit_ceil sert a arrondir une taille d'allocation a l'ordre buddy superieur.
    KTEST_EXPECT_EQ(std::bit_ceil(std::uint64_t{0}), 1u);
    KTEST_EXPECT_EQ(std::bit_ceil(std::uint64_t{1}), 1u);
    KTEST_EXPECT_EQ(std::bit_ceil(std::uint64_t{5}), 8u);
    KTEST_EXPECT_EQ(std::bit_ceil(std::uint64_t{4096}), 4096u);
    KTEST_EXPECT_EQ(std::bit_ceil(std::uint64_t{4097}), 8192u);

    KTEST_EXPECT_EQ(std::bit_floor(std::uint64_t{0}), 0u);
    KTEST_EXPECT_EQ(std::bit_floor(std::uint64_t{5}), 4u);
    KTEST_EXPECT_EQ(std::bit_floor(std::uint64_t{4096}), 4096u);
}

REGISTER_TEST(bit, bit_cast, aura::kernel::test::Phase::Core, 14) {
    // bit_cast est le seul moyen conforme de reinterpreter une representation
    // sans violer les regles d'aliasing — indispensable pour lire une entree de
    // table de pages comme une structure.
    // Le type cible doit etre trivialement copiable et de meme taille : un
    // tableau nu ne convient pas, il ne peut pas etre renvoye par valeur.
    struct Octets {
        std::uint8_t byte[4];
    };

    constexpr std::uint32_t motif = 0xDEADBEEF;
    const auto octets = std::bit_cast<Octets>(motif);

    // Les trois architectures ciblees sont petit-boutistes.
    KTEST_EXPECT_EQ(octets.byte[0], std::uint8_t{0xEF});
    KTEST_EXPECT_EQ(octets.byte[3], std::uint8_t{0xDE});
}
