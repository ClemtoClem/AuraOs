#pragma once

/**
 * @file number.hpp
 * @brief Nombres types d'Aura Shell : promotion, conversions, operations.
 *
 * ## Types
 * Entiers `int8` a `int128`, `uint8` a `uint128` ; decimaux `float8` (FP8
 * E5M2), `float16`, `float32`, `float64`, `float128` (IEEE 754, en
 * logiciel : numeric.hpp). `int` est `int64`, le type d'un litteral entier ;
 * `float` est `float64`, celui d'un litteral decimal.
 *
 * ## Regles (inspirees de Zig)
 * - **Litteraux adaptables** : une valeur `int64` (le type d'un litteral)
 *   rejoint le type entier de l'autre operande si elle y tient, une valeur
 *   `float64` rejoint le type decimal de l'autre operande (arrondi) :
 *   `x + 1` reste un `uint8` si `x` en est un.
 * - **Elargissement sans perte** : `uint8 + int32` donne `int32`,
 *   `float16 * float32` donne `float32`, un entier et un decimal donnent le
 *   decimal. Deux types sans inclusion (`int32` et `uint32`) exigent une
 *   conversion explicite : `int64(x)`.
 * - **Surete** : tout depassement d'entier est une erreur (pas de
 *   debordement silencieux), comme une division par zero ou `MIN / -1`.
 *   Les decimaux suivent IEEE (infini, NaN) ; `1.0 / 0.0` vaut `inf`.
 * - **Conversions implicites** a l'affectation d'une variable typee : sans
 *   perte seulement (une valeur entiere qui tient dans le type, un decimal
 *   plus large, un entier exactement representable). Sinon : conversion
 *   explicite `int8(x)`, verifiee (hors bornes : erreur ; decimal vers
 *   entier : troncature vers zero).
 */

#include <cstddef>
#include <cstdint>

#include "lib/text.hpp"
#include "shell/lang/lexer.hpp"
#include "shell/lang/numeric.hpp"
#include "shell/lang/value.hpp"

namespace aura::shell::lang {

    /// Entier quelconque, en signe et magnitude (couvre int128 et uint128).
    struct WideInteger {
        bool negative = false;
        num::Uint128 magnitude = 0;
    };

    [[nodiscard]] num::Float FloatFormatOf(ValueKind kind);
    [[nodiscard]] num::Uint128 FloatBits(Value value);
    [[nodiscard]] Value MakeFloat(ValueKind kind, num::Uint128 bits);
    /// `value` doit tenir dans `kind` (voir `Fits`).
    [[nodiscard]] Value MakeInteger(ValueKind kind, WideInteger value);
    [[nodiscard]] WideInteger IntegerOf(Value value);
    [[nodiscard]] bool Fits(ValueKind kind, WideInteger value);

    /// Type commun de deux nombres (regles ci-dessus).
    [[nodiscard]] bool CommonKind(ValueKind left, ValueKind right, ValueKind& common);

    enum class Conversion : std::uint8_t { Implicit, Explicit };
    /// @param error Recoit un diagnostic en cas d'echec.
    [[nodiscard]] bool ConvertNumber(Value value, ValueKind target, Conversion mode, Value& result,
                                     aura::kernel::lib::BasicText<96>& error);

    /// + - * / % ^ (puissance) xor. `left` et `right` sont des nombres.
    [[nodiscard]] bool NumberArithmetic(TokenType op, Value left, Value right, Value& result,
                                        aura::kernel::lib::BasicText<96>& error);
    /// -1, 0, 1 ; 2 si non ordonne (NaN). `false` si les types sont incompatibles.
    [[nodiscard]] bool NumberCompare(Value left, Value right, int& order, aura::kernel::lib::BasicText<96>& error);
    [[nodiscard]] bool NumberNegate(Value value, Value& result, aura::kernel::lib::BasicText<96>& error);
    /// Egalite mathematique (`1 == 1.0`), sans echec.
    [[nodiscard]] bool NumbersEqual(Value left, Value right);
    [[nodiscard]] bool NumberTruthy(Value value);
    void FormatNumber(Value value, aura::kernel::lib::BasicText<256>& output);
    /// Texte vers nombre du type demande (conversion explicite).
    [[nodiscard]] bool ParseNumber(aura::kernel::lib::StringView text, ValueKind target, Value& result,
                                   aura::kernel::lib::BasicText<96>& error);

    /// Nom de type d'un nombre (int8, uint128, float32...).
    [[nodiscard]] const char* NumberKindName(ValueKind kind);
    /// Type designe par un nom (int8, i8, uint, float...). `false` sinon.
    [[nodiscard]] bool NumberKindFromName(aura::kernel::lib::StringView name, ValueKind& kind);

} /* namespace aura::shell::lang */
