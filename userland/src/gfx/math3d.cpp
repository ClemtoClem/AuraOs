#include "gfx/math3d.hpp"

namespace aura::gfx {

namespace {

    // sin/cos en Q16.16, valables pour |angle| <= 90 degres.
    [[nodiscard]] Fixed Sin90(std::int32_t degrees) {
        if (degrees < 0) degrees = -degrees;
        if (degrees > 90) degrees = 90;
        const Fixed radians =
            static_cast<Fixed>((static_cast<std::int64_t>(degrees) * 205887) / 180);
        const Fixed x2 = Mul(radians, radians);
        Fixed term = radians;
        Fixed result = radians;
        term = Mul(term, x2);
        result = result - term / 6;
        term = Mul(term, x2);
        result = result + term / 120;
        term = Mul(term, x2);
        result = result - term / 5040;
        return result;
    }

    [[nodiscard]] Fixed Cos90(std::int32_t degrees) {
        return Sin90(90 - degrees);
    }

} /* namespace */

Mat4 Mat4::RotationY(std::int32_t degrees) {
    Mat4 result = Identity();
    const Fixed sine = Sin90(degrees);
    const Fixed cosine = Cos90(degrees);
    result.m[0] = cosine;
    result.m[2] = sine;
    result.m[8] = -sine;
    result.m[10] = cosine;
    return result;
}

Mat4 Mat4::RotationX(std::int32_t degrees) {
    Mat4 result = Identity();
    const Fixed sine = Sin90(degrees);
    const Fixed cosine = Cos90(degrees);
    result.m[5] = cosine;
    result.m[6] = -sine;
    result.m[9] = sine;
    result.m[10] = cosine;
    return result;
}

Mat4 Mat4::Perspective(Fixed aspect, Fixed near_plane, Fixed far_plane) {
    Mat4 result{};
    if (aspect == 0) aspect = FIXED_ONE;
    result.m[0] = Div(FIXED_ONE, aspect);
    result.m[5] = FIXED_ONE;
    result.m[10] = Div(far_plane + near_plane, far_plane - near_plane);
    result.m[11] = Div(-2 * Mul(far_plane, near_plane),
                       far_plane - near_plane);
    result.m[14] = FIXED_ONE;
    return result;
}

Mat4 operator*(const Mat4& left, const Mat4& right) {
    Mat4 result{};
    for (std::size_t row = 0; row < 4; ++row) {
        for (std::size_t column = 0; column < 4; ++column) {
            std::int32_t value = 0;
            for (std::size_t index = 0; index < 4; ++index) {
                value += Mul(left.m[row * 4 + index],
                             right.m[index * 4 + column]);
            }
            result.m[row * 4 + column] = value;
        }
    }
    return result;
}

Vec4 operator*(const Mat4& matrix, const Vec4& vector) {
    Vec4 result{};
    result.x = Mul(matrix.m[0], vector.x) + Mul(matrix.m[1], vector.y) +
               Mul(matrix.m[2], vector.z) + Mul(matrix.m[3], vector.w);
    result.y = Mul(matrix.m[4], vector.x) + Mul(matrix.m[5], vector.y) +
               Mul(matrix.m[6], vector.z) + Mul(matrix.m[7], vector.w);
    result.z = Mul(matrix.m[8], vector.x) + Mul(matrix.m[9], vector.y) +
               Mul(matrix.m[10], vector.z) + Mul(matrix.m[11], vector.w);
    result.w = Mul(matrix.m[12], vector.x) + Mul(matrix.m[13], vector.y) +
               Mul(matrix.m[14], vector.z) + Mul(matrix.m[15], vector.w);
    return result;
}

} /* namespace aura::gfx */
