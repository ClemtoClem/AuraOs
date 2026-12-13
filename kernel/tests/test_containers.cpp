/**
 * @brief Tests de Vector et String.
 *
 * Ils s'attachent moins aux operations qu'aux **invariants de propriété** :
 * qui possède le bloc, qui le libère, et combien de fois. C'est la ou les deux
 * conteneurs se trompaient, et une erreur y est invisible jusqu'à la corruption.
 *
 * Le type `Compte` sert de témoin : il enregistre chaque construction et chaque
 * destruction. Une fuite ou une double destruction se voient alors directement,
 * ce qu'aucune verification de contenu ne révélerait.
 */

#include "lib/string.hpp"
#include "lib/vector.hpp"
#include "test/framework.hpp"

namespace {

using aura::kernel::lib::String;
using aura::kernel::lib::StringView;
using aura::kernel::lib::Vector;

/// Compteurs globaux du témoin, remis a zero avant chaque test.
int g_construits = 0;
int g_detruits   = 0;

/**
 * @brief Témoin de cycle de vie.
 *
 * Volontairement **non constructible par défaut** : la version précédente de
 * Vector allouait par `new T[n]`, ce qui l'exigeait. Ce seul fait suffit a
 * prouver que le stockage est désormais brut et les elements construits sur
 * place.
 */
struct Compte {
    int valeur;

    explicit Compte(int initial) : valeur(initial) { ++g_construits; }
    Compte(const Compte& other) : valeur(other.valeur) { ++g_construits; }
    Compte(Compte&& other) noexcept : valeur(other.valeur) { ++g_construits; }

    Compte& operator=(const Compte&) = default;
    Compte& operator=(Compte&&) noexcept = default;

    ~Compte() { ++g_detruits; }
};

void Remettre() {
    g_construits = 0;
    g_detruits   = 0;
}

} /* namespace */

// ============================================================================
// VECTOR
// ============================================================================

REGISTER_TEST(vector, ajout_et_acces, aura::kernel::test::Phase::Heap, 40) {
    Vector<int> nombres;

    KTEST_EXPECT_TRUE(nombres.IsEmpty());
    KTEST_EXPECT_EQ(nombres.GetSize(), std::size_t{0});
    KTEST_EXPECT_EQ(nombres.GetCapacity(), std::size_t{0});

    // Un vecteur vide ne doit rien allouer : il peut donc être declare partout,
    // y compris comme membre d'une structure bâtie avant le tas.
    KTEST_EXPECT_EQ(nombres.GetData(), nullptr);

    for (int index = 0; index < 100; ++index) {
        nombres.PushBack(index * 3);
    }

    KTEST_ASSERT_EQ(nombres.GetSize(), std::size_t{100});
    KTEST_EXPECT_GE(nombres.GetCapacity(), nombres.GetSize());

    // Le contenu doit avoir survécu aux reallocations successives.
    for (int index = 0; index < 100; ++index) {
        KTEST_ASSERT_EQ(nombres[static_cast<std::size_t>(index)], index * 3);
    }

    KTEST_EXPECT_EQ(nombres.front(), 0);
    KTEST_EXPECT_EQ(nombres.back(), 99 * 3);

    int somme = 0;
    for (int valeur : nombres) {
        somme += valeur;
    }
    KTEST_EXPECT_EQ(somme, 99 * 100 / 2 * 3);
}

REGISTER_TEST(vector, cycle_de_vie_des_elements, aura::kernel::test::Phase::Heap, 41) {
    Remettre();

    {
        Vector<Compte> temoins;
        for (int index = 0; index < 20; ++index) {
            temoins.EmplaceBack(index);
        }
        KTEST_EXPECT_EQ(temoins.GetSize(), std::size_t{20});

        temoins.PopBack();
        // pop_back doit détruire, et non se contenter de décrémenter la taille :
        // sinon un element garde ses ressources jusqu'à la mort du vecteur.
        KTEST_EXPECT_EQ(temoins.GetSize(), std::size_t{19});
    }

    // Autant de destructions que de constructions — reallocations comprises,
    // qui construisent puis détruisent a l'ancienne place.
    KTEST_EXPECT_EQ(g_detruits, g_construits);
    KTEST_EXPECT_GT(g_construits, 20);
}

REGISTER_TEST(vector, la_copie_est_profonde, aura::kernel::test::Phase::Heap, 42) {
    Vector<int> original;
    original.PushBack(1);
    original.PushBack(2);
    original.PushBack(3);

    Vector<int> copie(original);
    KTEST_ASSERT_EQ(copie.GetSize(), std::size_t{3});
    KTEST_EXPECT_NE(copie.GetData(), original.GetData());

    copie[0] = 42;
    KTEST_EXPECT_EQ(original[0], 1);
}

REGISTER_TEST(vector, l_affectation_est_profonde, aura::kernel::test::Phase::Heap, 43) {
    Remettre();

    {
        Vector<Compte> source;
        source.EmplaceBack(7);
        source.EmplaceBack(8);

        Vector<Compte> cible;
        cible.EmplaceBack(99);

        // C'est le défaut qui motive ce test : la version précédente déclarait
        // un constructeur de copie sans opérateur d'affectation. Le compilateur
        // en fabriquait un qui recopiait le *pointeur*, et les deux vecteurs
        // libéraient ensuite le meme bloc.
        cible = source;

        KTEST_ASSERT_EQ(cible.GetSize(), std::size_t{2});
        KTEST_EXPECT_NE(cible.GetData(), source.GetData());
        KTEST_EXPECT_EQ(cible[0].valeur, 7);

        cible[0].valeur = 1000;
        KTEST_EXPECT_EQ(source[0].valeur, 7);
    }

    // Si les deux vecteurs avaient partage un bloc, ce compte serait faux — et
    // le tas aurait reçu deux fois la meme adresse.
    KTEST_EXPECT_EQ(g_detruits, g_construits);
}

REGISTER_TEST(vector, l_auto_affectation_ne_detruit_rien, aura::kernel::test::Phase::Heap, 44) {
    Vector<int> valeurs;
    valeurs.PushBack(11);
    valeurs.PushBack(22);

    // Sans le test d'identité, l'effacement préalable détruirait les elements
    // que l'on s’apprête a recopier.
    Vector<int>& alias = valeurs;
    valeurs = alias;

    KTEST_ASSERT_EQ(valeurs.GetSize(), std::size_t{2});
    KTEST_EXPECT_EQ(valeurs[0], 11);
    KTEST_EXPECT_EQ(valeurs[1], 22);
}

REGISTER_TEST(vector, le_deplacement_transfere_le_bloc, aura::kernel::test::Phase::Heap, 45) {
    Vector<int> source;
    source.PushBack(5);
    source.PushBack(6);
    const int* bloc = source.GetData();

    Vector<int> cible(std::move(source));

    // Le bloc doit avoir change de propriétaire, sans recopie.
    KTEST_EXPECT_EQ(cible.GetData(), bloc);
    KTEST_EXPECT_EQ(cible.GetSize(), std::size_t{2});

    // La source doit rester utilisable — vide, mais valide : son destructeur va
    // s'executer, et il ne doit pas libérer un bloc qui ne lui appartient plus.
    KTEST_EXPECT_TRUE(source.IsEmpty());
    KTEST_EXPECT_EQ(source.GetData(), nullptr);
    source.PushBack(1);
    KTEST_EXPECT_EQ(source.GetSize(), std::size_t{1});
}

REGISTER_TEST(vector, reserve_ne_reduit_jamais, aura::kernel::test::Phase::Heap, 46) {
    Vector<int> valeurs;
    valeurs.Reserve(50);
    const std::size_t reservee = valeurs.GetCapacity();
    KTEST_EXPECT_GE(reservee, std::size_t{50});

    valeurs.PushBack(1);
    const int* bloc = valeurs.GetData();

    // Une reduction invaliderait des elements sans que personne ne l'ait
    // demande : reserve n'est autorisée qu'a agrandir.
    valeurs.Reserve(2);
    KTEST_EXPECT_EQ(valeurs.GetCapacity(), reservee);
    KTEST_EXPECT_EQ(valeurs.GetData(), bloc);

    valeurs.Clear();
    KTEST_EXPECT_TRUE(valeurs.IsEmpty());
    // clear vide sans rendre le tampon : le prochain remplissage ne réalloue pas.
    KTEST_EXPECT_EQ(valeurs.GetCapacity(), reservee);
}

// ============================================================================
// STRING
// ============================================================================

REGISTER_TEST(string, vider_n_alloue_pas, aura::kernel::test::Phase::Heap, 50) {
    String vide;

    KTEST_EXPECT_TRUE(vide.IsEmpty());
    KTEST_EXPECT_EQ(vide.GetLength(), std::size_t{0});
    KTEST_EXPECT_EQ(vide.GetCapacity(), std::size_t{0});

    // c_str ne doit jamais rendre nullptr : l'appelant la passe telle quelle a
    // une fonction attendant une chaîne C, sans test préalable.
    KTEST_ASSERT_NE(vide.ToCStr(), nullptr);
    KTEST_EXPECT_EQ(vide.ToCStr()[0], '\0');

    // Une chaîne construite depuis un pointeur nul est vide, pas invalide.
    String depuis_nul(static_cast<const char*>(nullptr));
    KTEST_EXPECT_TRUE(depuis_nul.IsEmpty());
    KTEST_EXPECT_EQ(depuis_nul.ToCStr()[0], '\0');
}

REGISTER_TEST(string, construction_et_comparaison, aura::kernel::test::Phase::Heap, 51) {
    String texte("AuraOS");

    KTEST_ASSERT_EQ(texte.GetLength(), std::size_t{6});
    KTEST_EXPECT_TRUE(texte == "AuraOS");
    KTEST_EXPECT_TRUE(texte != "AuraOs");
    KTEST_EXPECT_EQ(texte[0], 'A');
    KTEST_EXPECT_EQ(texte[5], 'S');

    // Le zero final est toujours present, et hors de la longueur.
    KTEST_EXPECT_EQ(texte.ToCStr()[texte.GetLength()], '\0');

    const String copie(texte);
    KTEST_EXPECT_TRUE(copie == texte);
    KTEST_EXPECT_NE(copie.ToCStr(), texte.ToCStr());
}

REGISTER_TEST(string, ajout_et_croissance, aura::kernel::test::Phase::Heap, 52) {
    String construite;

    for (int index = 0; index < 200; ++index) {
        construite.PushBack(static_cast<char>('a' + (index % 26)));
    }

    KTEST_ASSERT_EQ(construite.GetLength(), std::size_t{200});
    KTEST_EXPECT_GT(construite.GetCapacity(), construite.GetLength());
    KTEST_EXPECT_EQ(construite.ToCStr()[200], '\0');

    for (int index = 0; index < 200; ++index) {
        KTEST_ASSERT_EQ(construite[static_cast<std::size_t>(index)],
                        static_cast<char>('a' + (index % 26)));
    }

    String assemblee("cle");
    assemblee += '=';
    assemblee += "valeur";
    assemblee += StringView{"!"};
    KTEST_EXPECT_TRUE(assemblee == "cle=valeur!");
}

REGISTER_TEST(string, l_affectation_est_profonde, aura::kernel::test::Phase::Heap, 53) {
    String source("premiere");
    String cible("seconde");

    // Meme défaut que pour Vector : sans opérateur d'affectation, les deux
    // chaines auraient partage un bloc libère deux fois.
    cible = source;

    KTEST_ASSERT_TRUE(cible == "premiere");
    KTEST_EXPECT_NE(cible.ToCStr(), source.ToCStr());

    cible[0] = 'd';
    KTEST_EXPECT_TRUE(source == "premiere");
}

REGISTER_TEST(string, ajout_de_soi_meme, aura::kernel::test::Phase::Heap, 54) {
    String texte("abc");

    // La vue passee désigné le tampon que l'ajout va réallouer. Sans precaution,
    // la source disparaît au milieu de la copie.
    texte.Append(texte);
    KTEST_EXPECT_TRUE(texte == "abcabc");

    // Meme piège a l'affectation : le texte source est notre propre tampon.
    String autre("le noyau");
    autre = autre.ToCStr();
    KTEST_EXPECT_TRUE(autre == "le noyau");

    // Passer par une reference : écrite directement, l'auto-affectation est
    // signalée par le compilateur, alors que c'est précisément ce qu'on teste.
    String& alias = autre;
    autre = alias;
    KTEST_EXPECT_TRUE(autre == "le noyau");
}

REGISTER_TEST(string, le_deplacement_transfere_le_bloc, aura::kernel::test::Phase::Heap, 55) {
    String source("transferee");
    const char* bloc = source.ToCStr();

    String cible(std::move(source));
    KTEST_EXPECT_EQ(cible.ToCStr(), bloc);
    KTEST_EXPECT_TRUE(cible == "transferee");

    // La source reste valide et vide : son destructeur ne doit pas libérer un
    // bloc devenu celui de la cible.
    KTEST_EXPECT_TRUE(source.IsEmpty());
    KTEST_EXPECT_EQ(source.ToCStr()[0], '\0');
    source += "reutilisable";
    KTEST_EXPECT_TRUE(source == "reutilisable");
}

REGISTER_TEST(string, vue_sans_allocation, aura::kernel::test::Phase::Heap, 56) {
    constexpr StringView vue{"chemin/vers/fichier"};

    // Une vue est entièrement constexpr : elle ne coûte rien et ne touche pas
    // au tas, ce qui la rend utilisable avant meme que celui-ci n'existe.
    static_assert(vue.GetLength() == 19);
    static_assert(vue[0] == 'c');
    static_assert(StringView{"a"} != StringView{"b"});

    KTEST_EXPECT_TRUE(vue == StringView{"chemin/vers/fichier"});
    KTEST_EXPECT_FALSE(vue.IsEmpty());

    const String possedante(vue);
    KTEST_EXPECT_TRUE(possedante == "chemin/vers/fichier");
    KTEST_EXPECT_TRUE(possedante.View() == vue);
}
