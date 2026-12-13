/**
 * @file test_crc32.cpp
 * @brief Tests du CRC-32C, matériel et logiciel.
 *
 * Deux questions, et elles ne se recouvrent pas :
 *
 * 1. **Le calcul est-il juste ?** Des vecteurs de référence y répondent — des
 *    valeurs publiées, dont `0xE3069283` pour `"123456789"`, la valeur de
 *    contrôle canonique du CRC-32C.
 * 2. **Les quatre chemins s'accordent-ils ?** Une accélération matérielle qui
 *    donnerait des sommes différentes de la table serait pire qu'absente : le
 *    résultat resterait parfaitement stable, donc indétectable, jusqu'au jour où
 *    deux machines devraient s'entendre.
 *
 * La seconde est la raison d'être de ce fichier. Elle importe d'autant plus sur
 * RISC-V, où le CRC n'est pas une instruction mais une réduction de Barrett dont
 * les constantes ne se relisent pas à l'œil.
 */

#include "arch/current_crc32.hpp"
#include "lib/crc32.hpp"
#include "kernel/string.hpp"
#include "test/framework.hpp"

namespace {

using aura::kernel::lib::Crc32;
using aura::kernel::lib::Crc32Software;

/// Longueur du tampon d'épreuve. Assez pour couvrir plusieurs tours de la
/// boucle large *et* tous les reliquats possibles.
constexpr std::size_t TAILLE = 1024;

std::uint8_t g_tampon[TAILLE];

/**
 * @brief Remplit le tampon d'une suite déterministe mais irrégulière.
 *
 * Un générateur congruentiel : sans dépendance, reproductible d'un démarrage à
 * l'autre, et surtout non trivial — une suite d'octets identiques laisserait
 * passer une erreur de décalage.
 */
void Remplir() {
    std::uint32_t etat = 0x1234'5678u;

    for (std::size_t index = 0; index < TAILLE; ++index) {
        etat = etat * 1'103'515'245u + 12'345u;
        g_tampon[index] = static_cast<std::uint8_t>(etat >> 16);
    }
}

} /* namespace */

REGISTER_TEST(crc32, vecteurs_de_reference, aura::kernel::test::Phase::Core, 60) {
    // Valeurs publiées du CRC-32C. Elles valident le polynôme, l'ensemencement
    // et l'inversion finale d'un seul coup : se tromper sur l'un des trois
    // donnerait un résultat différent.
    KTEST_EXPECT_EQ(Crc32(nullptr, 0), std::uint32_t{0x0000'0000});

    const char un[] = "a";
    KTEST_EXPECT_EQ(Crc32(un, 1), std::uint32_t{0xC1D0'4330});

    const char controle[] = "123456789";
    KTEST_EXPECT_EQ(Crc32(controle, 9), std::uint32_t{0xE306'9283});

    const char phrase[] = "The quick brown fox jumps over the lazy dog";
    KTEST_EXPECT_EQ(Crc32(phrase, sizeof(phrase) - 1), std::uint32_t{0x2262'0404});
}

REGISTER_TEST(crc32, la_table_seule_donne_les_memes_valeurs, aura::kernel::test::Phase::Core, 61) {
    // Le chemin logiciel doit satisfaire les mêmes vecteurs, qu'une accélération
    // existe ou non : c'est lui l'étalon de tous les autres.
    const char controle[] = "123456789";
    KTEST_EXPECT_EQ(Crc32Software(controle, 9), std::uint32_t{0xE306'9283});

    const char phrase[] = "The quick brown fox jumps over the lazy dog";
    KTEST_EXPECT_EQ(Crc32Software(phrase, sizeof(phrase) - 1),
                    std::uint32_t{0x2262'0404});
}

REGISTER_TEST(crc32, la_detection_est_suivie_d_effet, aura::kernel::test::Phase::Core, 62) {
    // Sans ce test, `somme_materielle_egale_la_table` serait creux le jour où le
    // module retomberait en silence sur sa table : il comparerait le chemin
    // logiciel à lui-même et passerait avec éclat.
    //
    // Ce que l'on vérifie ici est donc l'articulation, et non le calcul : si le
    // backend dit savoir faire, le module doit l'employer.
    KTEST_EXPECT_EQ(aura::kernel::lib::Crc32IsAccelerated(), arch::Crc32::IsAvailable());

    // Et le nom rapporté doit suivre la même décision.
    // Comparaison de contenu, pas de pointeurs : deux litteraux identiques ne
    // sont pas garantis partages par l'editeur de liens.
    const bool nomme_le_materiel =
        strcmp(aura::kernel::lib::Crc32Backend(), arch::Crc32::Name()) == 0;
    KTEST_EXPECT_EQ(nomme_le_materiel, aura::kernel::lib::Crc32IsAccelerated());
}

REGISTER_TEST(crc32, somme_materielle_egale_la_table, aura::kernel::test::Phase::Core, 63) {
    Remplir();

    // **Le test qui compte.** Toutes les longueurs de 0 à 1024 : la boucle large
    // du backend traite huit octets à la fois sur x86_64 et AArch64, quatre sur
    // RISC-V, et chaque reliquat possible doit tomber juste. Une erreur d'un seul
    // octet dans la queue ne se verrait sur aucune autre épreuve.
    for (std::size_t longueur = 0; longueur <= TAILLE; ++longueur) {
        const std::uint32_t materiel = Crc32(g_tampon, longueur);
        const std::uint32_t logiciel = Crc32Software(g_tampon, longueur);

        KTEST_ASSERT_EQ(materiel, logiciel);
    }
}

REGISTER_TEST(crc32, le_desalignement_ne_change_rien, aura::kernel::test::Phase::Core, 64) {
    Remplir();

    // Les backends lisent par mots de quatre ou huit octets. Un tampon dont le
    // début n'est pas aligné doit donner exactement le même résultat — c'est ce
    // que garantit le `memcpy` de chaque backend, et rien ne le prouve sinon.
    for (std::size_t decalage = 1; decalage < 8; ++decalage) {
        const std::size_t longueur = TAILLE - decalage;

        KTEST_ASSERT_EQ(Crc32(g_tampon + decalage, longueur),
                        Crc32Software(g_tampon + decalage, longueur));
    }
}

REGISTER_TEST(crc32, le_calcul_se_decoupe, aura::kernel::test::Phase::Core, 65) {
    Remplir();

    // Une somme calculée en plusieurs fois doit égaler celle d'un bloc : c'est
    // ce qui permettra de sommer un fichier lu par morceaux sans le garder
    // entier en mémoire. L'ensemencement et l'inversion n'interviennent qu'une
    // fois, aux deux extrémités de la chaîne.
    const std::uint32_t entier = Crc32(g_tampon, TAILLE);

    // Un tableau et non une liste d'initialisation : `<initializer_list>` ne
    // fait pas partie des en-têtes freestanding que le noyau fournit.
    static constexpr std::size_t COUPURES[] = {1, 7, 8, 64, 511};

    for (std::size_t coupure : COUPURES) {
        std::uint32_t etat = aura::kernel::lib::CRC32_SEED;
        etat = aura::kernel::lib::Crc32Update(etat, g_tampon, coupure);
        etat = aura::kernel::lib::Crc32Update(etat, g_tampon + coupure, TAILLE - coupure);

        KTEST_ASSERT_EQ(aura::kernel::lib::Crc32Finish(etat), entier);
    }
}

REGISTER_TEST(crc32, une_difference_d_un_bit_se_voit, aura::kernel::test::Phase::Core, 66) {
    Remplir();

    const std::uint32_t reference = Crc32(g_tampon, TAILLE);

    // Un CRC ne sert qu'à cela : dénoncer une altération. On en fabrique une, la
    // plus discrète possible, et on vérifie qu'elle ne passe pas.
    static constexpr std::size_t POSITIONS[] = {0, 3, 512, TAILLE - 1};

    for (std::size_t position : POSITIONS) {
        g_tampon[position] ^= 0x01u;
        const std::uint32_t altere = Crc32(g_tampon, TAILLE);
        g_tampon[position] ^= 0x01u;

        KTEST_ASSERT_NE(altere, reference);
    }

    // Et le tampon est bien revenu à son état initial.
    KTEST_EXPECT_EQ(Crc32(g_tampon, TAILLE), reference);
}
