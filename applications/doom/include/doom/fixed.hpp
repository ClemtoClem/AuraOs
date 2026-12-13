#pragma once

/**
 * @file fixed.hpp
 * @brief Arithmetique virgule fixe et angles du moteur Doom.
 *
 * Le jeu n'utilise aucun flottant : les coordonnees de carte sont en Q16.16,
 * les angles sont des BAM 16 bits (65536 = tour complet), exactement comme
 * le Doom d'origine. Cela rend le rendu deterministe sur les trois
 * architectures et evite toute dependance au contexte FPU du noyau.
 */

#include <cstdint>

#include "doom/trig_table.hpp"

namespace doom {

    using Fixed = std::int32_t;
    using Angle = std::uint16_t;

    inline constexpr std::uint32_t FRAC_BITS = 16;
    inline constexpr Fixed ONE = 1 << FRAC_BITS; // 65536
    inline constexpr Fixed HALF = ONE / 2;
    inline constexpr Angle ANGLE_MAX = 0xFFFFu;
    inline constexpr Angle ANGLE_90 = 0x4000u;
    inline constexpr Angle ANGLE_180 = 0x8000u;
    inline constexpr Angle ANGLE_270 = 0xC000u;

    /// Convertit un angle en degres (format THINGS du WAD) en BAM.
    [[nodiscard]] constexpr Angle AngleFromDegrees(std::int32_t degrees) {
        return static_cast<Angle>(
            (static_cast<std::uint32_t>(degrees) * 65536u) / 360u);
    }

    [[nodiscard]] constexpr Fixed FromInt(std::int32_t value) {
        return static_cast<Fixed>(value << FRAC_BITS);
    }

    [[nodiscard]] constexpr std::int32_t ToInt(Fixed value) {
        return static_cast<std::int32_t>(value >> FRAC_BITS);
    }

    [[nodiscard]] constexpr Fixed Mul(Fixed a, Fixed b) {
        return static_cast<Fixed>(
            (static_cast<std::int64_t>(a) * static_cast<std::int64_t>(b)) >>
            FRAC_BITS);
    }

    [[nodiscard]] constexpr Fixed Div(Fixed a, Fixed b) {
        if (b == 0) return 0;
        return static_cast<Fixed>(
            (static_cast<std::int64_t>(a) << FRAC_BITS) / b);
    }

    [[nodiscard]] constexpr Fixed Abs(Fixed value) {
        return value < 0 ? -value : value;
    }

    [[nodiscard]] constexpr Fixed Min(Fixed a, Fixed b) { return a < b ? a : b; }
    [[nodiscard]] constexpr Fixed Max(Fixed a, Fixed b) { return a > b ? a : b; }

    [[nodiscard]] inline std::int32_t Clamp(std::int32_t value,
                                             std::int32_t low,
                                             std::int32_t high) {
        return value < low ? low : (value > high ? high : value);
    }

    [[nodiscard]] inline Fixed SinQ16(Angle angle) {
        const std::uint32_t index = (static_cast<std::uint32_t>(angle) >> 6) & 1023u;
        const std::int32_t fraction = static_cast<std::int32_t>(angle & 63u);
        const std::int32_t a = SIN_Q16[index];
        const std::int32_t b = SIN_Q16[index + 1];
        return a + (((b - a) * fraction) >> 6);
    }

    [[nodiscard]] inline Fixed CosQ16(Angle angle) {
        return SinQ16(static_cast<Angle>(angle + ANGLE_90));
    }

    /// cos/sin normalises : composantes d'un vecteur unitaire Q16.16.
    [[nodiscard]] inline Fixed DirX(Angle angle) { return CosQ16(angle); }
    [[nodiscard]] inline Fixed DirY(Angle angle) { return SinQ16(angle); }

    struct Vec2 {
        Fixed x = 0;
        Fixed y = 0;
    };

    [[nodiscard]] constexpr Fixed Dot(Vec2 a, Vec2 b) {
        return Mul(a.x, b.x) + Mul(a.y, b.y);
    }

    /// Produit vectoriel 2D (z), utile pour les tests de cote et de rotation.
    [[nodiscard]] constexpr Fixed Cross(Vec2 a, Vec2 b) {
        return Mul(a.x, b.y) - Mul(a.y, b.x);
    }

    [[nodiscard]] constexpr std::uint64_t Sqrt64(std::uint64_t value) {
        std::uint64_t result = 0;
        std::uint64_t bit = 1ull << 62;
        while (bit > value) bit >>= 2;
        while (bit != 0) {
            if (value >= result + bit) {
                value -= result + bit;
                result = (result >> 1) + bit;
            } else {
                result >>= 1;
            }
            bit >>= 2;
        }
        return result;
    }

    /// Longueur d'un vecteur Q16.16, elle aussi en Q16.16.
    [[nodiscard]] inline Fixed Length2D(Vec2 v) {
        const std::uint64_t xx =
            static_cast<std::uint64_t>(static_cast<std::int64_t>(v.x) * v.x);
        const std::uint64_t yy =
            static_cast<std::uint64_t>(static_cast<std::int64_t>(v.y) * v.y);
        return static_cast<Fixed>(Sqrt64(xx + yy));
    }

    /**
     * @brief Angle global d'un deplacement, en BAM.
     *
     * Utilise la table atan indexee par la pente dans l'octant, comme le
     * `tantoangle[]` de Doom mais avec une table de 256 valeurs.
     */
    [[nodiscard]] inline Angle PointToAngle(Vec2 delta) {
        const Fixed ax = Abs(delta.x);
        const Fixed ay = Abs(delta.y);
        if (ax == 0 && ay == 0) return 0;

        const bool x_major = ax >= ay;
        const Fixed minor = x_major ? ay : ax;
        const Fixed major = x_major ? ax : ay;
        std::uint32_t index = major == 0
                                  ? 0
                                  : static_cast<std::uint32_t>(
                                        (static_cast<std::uint64_t>(minor) << 8) /
                                        static_cast<std::uint64_t>(major));
        if (index > 256) index = 256;
        Angle base = ATAN_BAM[index];
        if (!x_major) base = static_cast<Angle>(ANGLE_90 - base);

        if (delta.x >= 0) {
            return delta.y >= 0 ? base : static_cast<Angle>(0u - base);
        }
        return delta.y >= 0 ? static_cast<Angle>(ANGLE_180 - base)
                            : static_cast<Angle>(ANGLE_180 + base);
    }

    /// Difference signee la plus courte entre deux angles, en BAM.
    [[nodiscard]] inline std::int32_t AngleDelta(Angle a, Angle b) {
        return static_cast<std::int16_t>(static_cast<std::uint16_t>(a - b));
    }

    [[nodiscard]] inline bool AngleNear(Angle a, Angle b, Angle tolerance) {
        const std::int32_t delta = AngleDelta(a, b);
        const std::int32_t limit = static_cast<std::int32_t>(tolerance);
        return delta >= -limit && delta <= limit;
    }

} // namespace doom
