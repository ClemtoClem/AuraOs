/**
 * @file test_result.cpp
 * @brief Tests de Result<T, E> et de sa specialisation Result<void, E>.
 *
 * Comme Option, Result gère à la main la duree de vie d'un membre d'union — mais
 * avec *deux* types possibles, ce qui double les occasions de detruire le
 * mauvais. Les tests de cycle de vie sont donc la partie la plus importante.
 */

#include <utility>

#include "lib/result.hpp"
#include "memory/core/memory_error.hpp"
#include "test/framework.hpp"

namespace {

    using aura::kernel::memory::MemoryError;

    /// Erreur porteuse d'un etat, pour verifier que la destruction a bien lieu
    /// du cote erreur comme du cote valeur.
    struct TracedError {
        static inline int vivants = 0;

        int code;

        explicit TracedError(int initial) : code(initial) { ++vivants; }
        TracedError(const TracedError& other) : code(other.code) { ++vivants; }
        TracedError(TracedError&& other) noexcept : code(other.code) { ++vivants; }
        TracedError& operator=(const TracedError&) = default;
        TracedError& operator=(TracedError&&) noexcept = default;
        ~TracedError() { --vivants; }

        bool operator==(const TracedError& other) const { return code == other.code; }
    };

    /// Divise, ou signale l'erreur plutot que de fauter.
    aura::kernel::lib::Result<int, MemoryError> Diviser(int numerateur, int denominateur) {
        if (denominateur == 0) {
            return aura::kernel::lib::Err(MemoryError::InvalidState);
        }
        return aura::kernel::lib::Ok(numerateur / denominateur);
    }

} /* namespace */

REGISTER_TEST(result, etats, aura::kernel::test::Phase::Core, 40) {
    const auto succes = Diviser(10, 2);
    KTEST_ASSERT_TRUE(succes.IsOk());
    KTEST_EXPECT_FALSE(succes.IsError());
    KTEST_EXPECT_TRUE(static_cast<bool>(succes));
    KTEST_EXPECT_EQ(succes.Value(), 5);
    KTEST_EXPECT_EQ(*succes, 5);

    const auto echec = Diviser(10, 0);
    KTEST_ASSERT_TRUE(echec.IsError());
    KTEST_EXPECT_FALSE(static_cast<bool>(echec));
    KTEST_EXPECT_EQ(echec.Error(), MemoryError::InvalidState);
}

REGISTER_TEST(result, extraction, aura::kernel::test::Phase::Core, 41) {
    const auto succes = Diviser(9, 3);
    const auto echec  = Diviser(9, 0);

    KTEST_EXPECT_EQ(succes.Unwrap(), 3);
    KTEST_EXPECT_EQ(succes.UnwrapOr(-1), 3);
    KTEST_EXPECT_EQ(echec.UnwrapOr(-1), -1);
    KTEST_EXPECT_EQ(echec.UnwrapError(), MemoryError::InvalidState);

    // La solution de repli recoit l'erreur, ce qui permet d'en tenir compte.
    KTEST_EXPECT_EQ(echec.UnwrapOrElse([](MemoryError e) {
        return (e == MemoryError::InvalidState) ? -2 : -3;
    }), -2);

    KTEST_EXPECT_TRUE(succes.IsOkAnd([](int v) { return v == 3; }));
    KTEST_EXPECT_FALSE(echec.IsOkAnd([](int v) { return v == 3; }));
    KTEST_EXPECT_TRUE(echec.IsErrorAnd(
        [](MemoryError e) { return e == MemoryError::InvalidState; }));
}

REGISTER_TEST(result, transformations, aura::kernel::test::Phase::Core, 42) {
    const auto succes = Diviser(10, 2);
    const auto echec  = Diviser(10, 0);

    // Map n'agit que sur le succes ; l'erreur traverse inchangee.
    KTEST_EXPECT_EQ(succes.Map([](int v) { return v * 3; }).Unwrap(), 15);
    KTEST_EXPECT_TRUE(echec.Map([](int v) { return v * 3; }).IsError());

    // MapError fait l'inverse, et peut changer le type de l'erreur.
    const auto reetiquete = echec.MapError([](MemoryError) { return 42; });
    KTEST_ASSERT_TRUE(reetiquete.IsError());
    KTEST_EXPECT_EQ(reetiquete.Error(), 42);
    KTEST_EXPECT_TRUE(succes.MapError([](MemoryError) { return 42; }).IsOk());

    // AndThen enchaine sans imbriquer les Result.
    const auto enchaine = succes.AndThen(
        [](int v) { return Diviser(v, 0); });
    KTEST_EXPECT_TRUE(enchaine.IsError());

    // OrElse rattrape l'erreur.
    const auto rattrape = echec.OrElse(
        [](MemoryError) { return Diviser(8, 4); });
    KTEST_ASSERT_TRUE(rattrape.IsOk());
    KTEST_EXPECT_EQ(rattrape.Unwrap(), 2);

    // Les deux branches de Match renvoient le meme type.
    KTEST_EXPECT_EQ(succes.Match([](int v) { return v; },
                                 [](MemoryError) { return -1; }), 5);
    KTEST_EXPECT_EQ(echec.Match([](int v) { return v; },
                                [](MemoryError) { return -1; }), -1);
}

REGISTER_TEST(result, conversion_option, aura::kernel::test::Phase::Core, 43) {
    const auto succes = Diviser(10, 5);
    const auto echec  = Diviser(10, 0);

    KTEST_EXPECT_TRUE(succes.Ok().IsSome());
    KTEST_EXPECT_EQ(succes.Ok().Unwrap(), 2);
    KTEST_EXPECT_TRUE(echec.Ok().IsNone());

    KTEST_EXPECT_TRUE(succes.ErrorOption().IsNone());
    KTEST_EXPECT_TRUE(echec.ErrorOption().IsSome());

    // Et dans l'autre sens : Option devient Result.
    const aura::kernel::lib::Option<int> presente{aura::kernel::lib::Some{7}};
    const aura::kernel::lib::Option<int> absente;

    const auto depuis_presente = presente.OkOr(MemoryError::OutOfMemory);
    KTEST_ASSERT_TRUE(depuis_presente.IsOk());
    KTEST_EXPECT_EQ(depuis_presente.Unwrap(), 7);

    const auto depuis_absente = absente.OkOr(MemoryError::OutOfMemory);
    KTEST_ASSERT_TRUE(depuis_absente.IsError());
    KTEST_EXPECT_EQ(depuis_absente.Error(), MemoryError::OutOfMemory);

    // OkOrElse ne doit construire l'erreur que si elle sert.
    int appels = 0;
    const auto fabrique = [&appels] { ++appels; return MemoryError::NoSpace; };

    KTEST_EXPECT_TRUE(presente.OkOrElse<MemoryError>(fabrique).IsOk());
    KTEST_EXPECT_EQ(appels, 0);
    KTEST_EXPECT_TRUE(absente.OkOrElse<MemoryError>(fabrique).IsError());
    KTEST_EXPECT_EQ(appels, 1);
}

REGISTER_TEST(result, cycle_de_vie, aura::kernel::test::Phase::Core, 44) {
    TracedError::vivants = 0;

    {
        // Une erreur porteuse d'état doit etre detruite exactement une fois,
        // que le Result soit copie, deplace ou reaffecte.
        aura::kernel::lib::Result<int, TracedError> echec{aura::kernel::lib::Err(TracedError{1})};
        KTEST_ASSERT_TRUE(echec.IsError());
        KTEST_EXPECT_EQ(TracedError::vivants, 1);

        {
            const aura::kernel::lib::Result<int, TracedError> copie = echec;
            KTEST_EXPECT_EQ(TracedError::vivants, 2);
        }
        KTEST_EXPECT_EQ(TracedError::vivants, 1);

        // Passer de l'etat erreur a l'etat succes doit detruire l'erreur.
        echec = aura::kernel::lib::Result<int, TracedError>{aura::kernel::lib::Ok(5)};
        KTEST_EXPECT_TRUE(echec.IsOk());
        KTEST_EXPECT_EQ(TracedError::vivants, 0);
    }

    KTEST_EXPECT_EQ(TracedError::vivants, 0);
}

REGISTER_TEST(result, sans_valeur, aura::kernel::test::Phase::Core, 45) {
    using Status = aura::kernel::memory::MemoryStatus;

    // Result<void, E> permet d'ecrire simplement `return {};` en cas de succes.
    const auto reussi = [] () -> Status { return {}; };
    const auto rate   = [] () -> Status {
        return aura::kernel::lib::Err(MemoryError::OutOfMemory);
    };

    const auto succes = reussi();
    KTEST_EXPECT_TRUE(succes.IsOk());
    KTEST_EXPECT_FALSE(succes.IsError());

    const auto echec = rate();
    KTEST_ASSERT_TRUE(echec.IsError());
    KTEST_EXPECT_EQ(echec.Error(), MemoryError::OutOfMemory);

    KTEST_EXPECT_EQ(succes.Match([] { return 1; }, [](MemoryError) { return 0; }), 1);
    KTEST_EXPECT_EQ(echec.Match([] { return 1; }, [](MemoryError) { return 0; }), 0);

    // AndThen n'execute la suite qu'en cas de succes.
    int appels = 0;
    const auto suite = [&appels] () -> Status { ++appels; return {}; };

    KTEST_EXPECT_TRUE(succes.AndThen(suite).IsOk());
    KTEST_EXPECT_EQ(appels, 1);
    KTEST_EXPECT_TRUE(echec.AndThen(suite).IsError());
    KTEST_EXPECT_EQ(appels, 1);
}

REGISTER_TEST(result, libelles_erreurs, aura::kernel::test::Phase::Core, 46) {
    // Toute valeur de l'enumeration doit avoir un libelle : un « erreur
    // inconnue » dans un message de panique n'aide personne.
    const MemoryError toutes[] = {
        MemoryError::OutOfMemory,      MemoryError::InvalidAddress,
        MemoryError::AlreadyMapped,    MemoryError::NotMapped,
        MemoryError::InvalidAlignment, MemoryError::PermissionDenied,
        MemoryError::UnsupportedPageSize, MemoryError::InvalidRange,
        MemoryError::ReservedMemory,   MemoryError::InvalidState,
        MemoryError::NoSpace,
    };

    for (const MemoryError error : toutes) {
        const char* libelle = aura::kernel::memory::Describe(error);
        KTEST_EXPECT_NE(libelle, static_cast<const char*>(nullptr));
        KTEST_EXPECT_NE(libelle[0], '\0');
    }
}
