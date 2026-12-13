/**
 * @file test_option.cpp
 * @brief Tests d'Option<T>, Ref<T> et RefMut<T>.
 *
 * L'essentiel porte sur le cycle de vie : Option gère à la main la duree de vie
 * d'un membre d'union, et une erreur y provoquerait une double destruction ou
 * une fuite — deux fautes qu'aucune de nos assertions ne verrait sans un temoin
 * explicite.
 */

#include <utility>

#include "lib/option.hpp"
#include "lib/ref.hpp"
#include "test/framework.hpp"

namespace {

    /// Temoin de cycle de vie : compte constructions et destructions afin que
    /// les tests puissent verifier qu'elles s'equilibrent.
    struct Traced {
        static inline int constructions = 0;
        static inline int destructions  = 0;

        int value;

        explicit Traced(int initial) : value(initial) { ++constructions; }
        Traced(const Traced& other) : value(other.value) { ++constructions; }
        Traced(Traced&& other) noexcept : value(other.value) { ++constructions; }

        Traced& operator=(const Traced&) = default;
        Traced& operator=(Traced&&) noexcept = default;

        ~Traced() { ++destructions; }

        bool operator==(const Traced& other) const { return value == other.value; }

        static void Reset() {
            constructions = 0;
            destructions  = 0;
        }

        static int Alive() { return constructions - destructions; }
    };

} /* namespace */

REGISTER_TEST(option, etats, aura::kernel::test::Phase::Core, 20) {
    aura::kernel::lib::Option<int> vide;
    KTEST_EXPECT_TRUE(vide.IsNone());
    KTEST_EXPECT_FALSE(vide.IsSome());
    KTEST_EXPECT_FALSE(static_cast<bool>(vide));
    KTEST_EXPECT_TRUE(vide == aura::kernel::lib::NONE);

    aura::kernel::lib::Option<int> pleine{aura::kernel::lib::Some{42}};
    KTEST_EXPECT_TRUE(pleine.IsSome());
    KTEST_EXPECT_TRUE(static_cast<bool>(pleine));
    KTEST_EXPECT_EQ(*pleine, 42);
    KTEST_EXPECT_EQ(pleine.Value(), 42);

    // L'affectation depuis NONE doit vider l'Option.
    pleine = aura::kernel::lib::NONE;
    KTEST_EXPECT_TRUE(pleine.IsNone());
}

REGISTER_TEST(option, extraction, aura::kernel::test::Phase::Core, 21) {
    const aura::kernel::lib::Option<int> presente{aura::kernel::lib::Some{7}};
    const aura::kernel::lib::Option<int> absente;

    KTEST_EXPECT_EQ(presente.Unwrap(), 7);
    KTEST_EXPECT_EQ(presente.UnwrapOr(99), 7);
    KTEST_EXPECT_EQ(absente.UnwrapOr(99), 99);

    // UnwrapOrElse ne doit evaluer la solution de repli que si elle sert.
    int appels = 0;
    const auto repli = [&appels] { ++appels; return 5; };

    KTEST_EXPECT_EQ(presente.UnwrapOrElse(repli), 7);
    KTEST_EXPECT_EQ(appels, 0);

    KTEST_EXPECT_EQ(absente.UnwrapOrElse(repli), 5);
    KTEST_EXPECT_EQ(appels, 1);
}

REGISTER_TEST(option, transformations, aura::kernel::test::Phase::Core, 22) {
    const aura::kernel::lib::Option<int> valeur{aura::kernel::lib::Some{21}};
    const aura::kernel::lib::Option<int> vide;

    const auto doubler = [](int v) { return v * 2; };
    KTEST_EXPECT_EQ(valeur.Map(doubler).Unwrap(), 42);
    KTEST_EXPECT_TRUE(vide.Map(doubler).IsNone());

    // AndThen enchaine une fonction renvoyant deja un Option : le resultat ne
    // doit pas etre imbrique.
    const auto pair_seulement = [](int v) -> aura::kernel::lib::Option<int> {
        return (v % 2 == 0) ? aura::kernel::lib::Option<int>{aura::kernel::lib::Some{v}} : aura::kernel::lib::Option<int>{};
    };
    KTEST_EXPECT_EQ(valeur.Map(doubler).AndThen(pair_seulement).Unwrap(), 42);
    KTEST_EXPECT_TRUE(valeur.AndThen(pair_seulement).IsNone());

    KTEST_EXPECT_TRUE(valeur.Filter([](int v) { return v > 10; }).IsSome());
    KTEST_EXPECT_TRUE(valeur.Filter([](int v) { return v > 100; }).IsNone());

    KTEST_EXPECT_TRUE(valeur.IsSomeAnd([](int v) { return v == 21; }));
    KTEST_EXPECT_FALSE(vide.IsSomeAnd([](int v) { return v == 21; }));

    // Les deux branches de Match doivent renvoyer le meme type.
    KTEST_EXPECT_EQ(valeur.Match([](int v) { return v; }, [] { return -1; }), 21);
    KTEST_EXPECT_EQ(vide.Match([](int v) { return v; }, [] { return -1; }), -1);
}

REGISTER_TEST(option, cycle_de_vie, aura::kernel::test::Phase::Core, 23) {
    Traced::Reset();

    {
        aura::kernel::lib::Option<Traced> option{aura::kernel::lib::Some{Traced{1}}};
        KTEST_ASSERT_TRUE(option.IsSome());
        KTEST_EXPECT_EQ(option->value, 1);

        // Copie puis destruction de la copie : le compte doit revenir à un vivant.
        {
            aura::kernel::lib::Option<Traced> copie = option;
            KTEST_EXPECT_TRUE(copie.IsSome());
            KTEST_EXPECT_EQ(Traced::Alive(), 2);
        }
        KTEST_EXPECT_EQ(Traced::Alive(), 1);

        // Vider l'Option doit detruire la valeur, et une seule fois.
        option = aura::kernel::lib::NONE;
        KTEST_EXPECT_EQ(Traced::Alive(), 0);
    }

    // A la sortie de la portee, plus rien ne doit survivre.
    KTEST_EXPECT_EQ(Traced::Alive(), 0);

    // Un Option vide ne construit ni ne detruit quoi que ce soit.
    Traced::Reset();
    {
        const aura::kernel::lib::Option<Traced> vide;
        KTEST_EXPECT_TRUE(vide.IsNone());
    }
    KTEST_EXPECT_EQ(Traced::constructions, 0);
    KTEST_EXPECT_EQ(Traced::destructions, 0);
}

REGISTER_TEST(option, take_et_replace, aura::kernel::test::Phase::Core, 24) {
    aura::kernel::lib::Option<int> option{aura::kernel::lib::Some{10}};

    const aura::kernel::lib::Option<int> pris = option.Take();
    KTEST_EXPECT_TRUE(pris.IsSome());
    KTEST_EXPECT_EQ(pris.Unwrap(), 10);
    KTEST_EXPECT_TRUE(option.IsNone());

    const aura::kernel::lib::Option<int> ancien = option.Replace(20);
    KTEST_EXPECT_TRUE(ancien.IsNone());
    KTEST_EXPECT_EQ(option.Unwrap(), 20);

    const aura::kernel::lib::Option<int> precedent = option.Replace(30);
    KTEST_EXPECT_EQ(precedent.Unwrap(), 20);
    KTEST_EXPECT_EQ(option.Unwrap(), 30);
}

REGISTER_TEST(option, fabriques, aura::kernel::test::Phase::Core, 25) {
    const auto deduit = aura::kernel::lib::MakeSome(123);
    KTEST_EXPECT_TRUE(deduit.IsSome());
    KTEST_EXPECT_EQ(deduit.Unwrap(), 123);

    // Construction sur place : la valeur n'est jamais copiee depuis un temporaire.
    Traced::Reset();
    const auto sur_place = aura::kernel::lib::MakeSomeInPlace<Traced>(5);
    KTEST_EXPECT_TRUE(sur_place.IsSome());
    KTEST_EXPECT_EQ(sur_place->value, 5);
    KTEST_EXPECT_EQ(Traced::constructions, 1);
}

REGISTER_TEST(ref, lecture_seule, aura::kernel::test::Phase::Core, 30) {
    const int valeur = 42;
    const aura::kernel::lib::Ref<int> emprunt(valeur);

    KTEST_EXPECT_EQ(*emprunt, 42);
    KTEST_EXPECT_EQ(emprunt.Get(), &valeur);
    KTEST_EXPECT_TRUE(emprunt == 42);

    // La conversion implicite doit rester utilisable avec les API ordinaires.
    const auto lire = [](const int& v) { return v; };
    KTEST_EXPECT_EQ(lire(emprunt), 42);

    int autre = 42;
    const aura::kernel::lib::Ref<int> second(autre);
    // Meme valeur, objets distincts : les deux notions ne doivent pas se confondre.
    KTEST_EXPECT_TRUE(emprunt == second);
    KTEST_EXPECT_FALSE(emprunt.SameObject(second));
}

REGISTER_TEST(ref, mutable, aura::kernel::test::Phase::Core, 31) {
    int valeur = 10;
    const aura::kernel::lib::RefMut<int> emprunt(valeur);

    *emprunt = 20;
    KTEST_EXPECT_EQ(valeur, 20);

    const int ancien = emprunt.Replace(30);
    KTEST_EXPECT_EQ(ancien, 20);
    KTEST_EXPECT_EQ(valeur, 30);

    int autre = 99;
    emprunt.Swap(autre);
    KTEST_EXPECT_EQ(valeur, 99);
    KTEST_EXPECT_EQ(autre, 30);

    // Degradation vers un emprunt en lecture seule.
    const aura::kernel::lib::Ref<int> lecture = emprunt;
    KTEST_EXPECT_EQ(*lecture, 99);

    KTEST_EXPECT_EQ(aura::kernel::lib::MakeRefMut(valeur).Get(), &valeur);
}
