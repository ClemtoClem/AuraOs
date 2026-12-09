#pragma once

/**
 * @file math3d.hpp
 * @brief Vecteurs et matrices 3D en virgule fixe Q16.16.
 *
 * Aucun flottant : les architectures sans registres vectoriels compilent ce
 * module avec `-mgeneral-regs-only`. Les matrices sont en ligne majeure.
 */

#include <cstdint>

namespace aura::gfx {

    using Fixed = std::int32_t;
    inline constexpr Fixed FIXED_ONE = 65536;

    [[nodiscard]] constexpr Fixed FromInt(std::int32_t value) {
        return static_cast<Fixed>(value * FIXED_ONE);
    }

    [[nodiscard]] constexpr std::int32_t ToInt(Fixed value) {
        return value / FIXED_ONE;
    }

    [[nodiscard]] constexpr Fixed Mul(Fixed a, Fixed b) {
        return static_cast<Fixed>((static_cast<std::int64_t>(a) * b) / FIXED_ONE);
    }

    [[nodiscard]] constexpr Fixed Div(Fixed a, Fixed b) {
        return b == 0 ? 0 : static_cast<Fixed>((static_cast<std::int64_t>(a) * FIXED_ONE) / b);
    }

    struct Vec3 {
        Fixed x = 0;
        Fixed y = 0;
        Fixed z = 0;
    };

    struct Vec4 {
        Fixed x = 0;
        Fixed y = 0;
        Fixed z = 0;
        Fixed w = FIXED_ONE;
    };

    struct Mat4 {
        Fixed m[16]{};

        [[nodiscard]] static constexpr Mat4 Identity() {
            Mat4 result{};
            result.m[0] = FIXED_ONE;
            result.m[5] = FIXED_ONE;
            result.m[10] = FIXED_ONE;
            result.m[15] = FIXED_ONE;
            return result;
        }

        [[nodiscard]] static constexpr Mat4 Translation(Vec3 translation) {
            Mat4 result = Identity();
            result.m[3] = translation.x;
            result.m[7] = translation.y;
            result.m[11] = translation.z;
            return result;
        }

        [[nodiscard]] static constexpr Mat4 Scale(Vec3 scale) {
            Mat4 result{};
            result.m[0] = scale.x;
            result.m[5] = scale.y;
            result.m[10] = scale.z;
            result.m[15] = FIXED_ONE;
            return result;
        }

        /// Rotation autour de Y, en degres. Approximation polynomiale sans float.
        [[nodiscard]] static Mat4 RotationY(std::int32_t degrees);
        [[nodiscard]] static Mat4 RotationX(std::int32_t degrees);

        /// Projection perspective simple, champ de vision de 90 degres.
        [[nodiscard]] static Mat4 Perspective(Fixed aspect, Fixed near_plane,
                                               Fixed far_plane);
    };

    [[nodiscard]] Mat4 operator*(const Mat4& left, const Mat4& right);
    [[nodiscard]] Vec4 operator*(const Mat4& matrix, const Vec4& vector);

} /* namespace aura::gfx */
