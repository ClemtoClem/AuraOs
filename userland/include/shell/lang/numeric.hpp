#pragma once

/**
 * @file numeric.hpp
 * @brief Entiers 128 bits et flottants IEEE 754 logiciels d'Aura Shell.
 *
 * ## Pourquoi en logiciel
 * Le noyau est compile sans SSE (x86_64), sans registres flottants (aarch64
 * `-mgeneral-regs-only` pour le code noyau) et riscv64 cible RV64IMAC, sans
 * unite flottante. Les flottants du langage sont donc des motifs binaires
 * manipules par des entiers : resultat identique, au bit pres, sur les trois
 * architectures, ce qui rend les tests deterministes.
 *
 * ## Formats
 * | type      | format          | exposant | mantisse |
 * |-----------|-----------------|----------|----------|
 * | float8    | FP8 E5M2 (OCP)  | 5        | 2        |
 * | float16   | IEEE binary16   | 5        | 10       |
 * | float32   | IEEE binary32   | 8        | 23       |
 * | float64   | IEEE binary64   | 11       | 52       |
 * | float128  | IEEE binary128  | 15       | 112      |
 *
 * Arrondi au plus proche, egalite vers le pair, sous-normaux, infinis et NaN
 * comme la norme. La conversion decimale est exacte (grands entiers) : un
 * litteral est arrondi correctement, un nombre s'affiche avec le plus petit
 * nombre de chiffres qui le relit a l'identique.
 *
 * Aucune dependance au noyau : le module se teste aussi sur l'hote.
 */

#include <cstddef>
#include <cstdint>

namespace aura::shell::lang::num {

    __extension__ typedef __int128 Int128;
    __extension__ typedef unsigned __int128 Uint128;

    enum class Float : std::uint8_t { F8, F16, F32, F64, F128 };

    struct FloatFormat {
        std::uint8_t exponent_bits;
        std::uint8_t mantissa_bits;
        std::uint8_t digits;  ///< chiffres decimaux qui suffisent a relire la valeur
    };

    [[nodiscard]] FloatFormat FormatOf(Float format);

    // --- Entiers 128 bits (sans libgcc : pas de __udivti3) ---
    [[nodiscard]] std::uint32_t BitLength(Uint128 value);
    /// `divisor` non nul.
    [[nodiscard]] Uint128 DivideUnsigned(Uint128 dividend, Uint128 divisor, Uint128& remainder);
    /// @returns `false` si le quotient deborde (MIN / -1). `divisor` non nul.
    [[nodiscard]] bool DivideSigned(Int128 dividend, Int128 divisor, Int128& quotient, Int128& remainder);
    /// @returns `true` en cas de depassement.
    [[nodiscard]] bool MultiplyOverflowUnsigned(Uint128 left, Uint128 right, Uint128& result);
    [[nodiscard]] bool MultiplyOverflowSigned(Int128 left, Int128 right, Int128& result);
    /// Ecrit en decimal ; renvoie la longueur (sans zero final).
    std::size_t FormatUnsigned(Uint128 value, char* out, std::size_t capacity);
    std::size_t FormatSigned(Int128 value, char* out, std::size_t capacity);
    /// Decimal, `0x`, `0b`, separateurs `_`. @returns `false` si invalide ou > 128 bits.
    [[nodiscard]] bool ParseUnsigned(const char* text, std::size_t length, Uint128& value);

    // --- Flottants (motifs binaires, alignes sur les bits de poids faible) ---
    [[nodiscard]] Uint128 Add(Float format, Uint128 left, Uint128 right);
    [[nodiscard]] Uint128 Subtract(Float format, Uint128 left, Uint128 right);
    [[nodiscard]] Uint128 Multiply(Float format, Uint128 left, Uint128 right);
    [[nodiscard]] Uint128 Divide(Float format, Uint128 left, Uint128 right);
    [[nodiscard]] Uint128 Negate(Float format, Uint128 value);
    /// -1, 0, 1 ; 2 si l'un des deux est NaN (non ordonne).
    [[nodiscard]] int Compare(Float format, Uint128 left, Uint128 right);
    [[nodiscard]] bool IsNan(Float format, Uint128 value);
    [[nodiscard]] bool IsZero(Float format, Uint128 value);
    [[nodiscard]] Uint128 Convert(Float from, Float to, Uint128 value);
    [[nodiscard]] Uint128 FromInteger(Float format, Uint128 magnitude, bool negative);
    /// Troncature vers zero. @returns `false` pour NaN, infini ou |x| >= 2^128.
    [[nodiscard]] bool ToInteger(Float format, Uint128 value, bool& negative, Uint128& magnitude);
    /// `[+-]chiffres[.chiffres][e[+-]chiffres]`, `inf`, `nan`. Arrondi correct.
    [[nodiscard]] bool Parse(Float format, const char* text, std::size_t length, Uint128& value);
    /// Plus courte ecriture qui se relit a l'identique (`0.1`, `1.5e+30`).
    std::size_t Format(Float format, Uint128 value, char* out, std::size_t capacity);

} /* namespace aura::shell::lang::num */
