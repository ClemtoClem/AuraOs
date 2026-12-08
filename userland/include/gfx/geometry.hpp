#pragma once

/**
 * @file geometry.hpp
 * @brief Rectangles entiers, sans flottants.
 *
 * Le compositeur ne calcule pas de sous-pixels : chaque widget occupe un
 * rectangle entier. C'est plus simple a tester, plus rapide sur un framebuffer
 * non acceleré, et cela rend les captures reproductibles au pixel près.
 */

#include <cstdint>

namespace aura::gfx {

    struct Point {
        std::int32_t x = 0;
        std::int32_t y = 0;
    };

    struct Size {
        std::int32_t width = 0;
        std::int32_t height = 0;
    };

    struct Rect {
        std::int32_t x = 0;
        std::int32_t y = 0;
        std::int32_t width = 0;
        std::int32_t height = 0;

        [[nodiscard]] constexpr std::int32_t Right() const { return x + width; }
        [[nodiscard]] constexpr std::int32_t Bottom() const { return y + height; }
        [[nodiscard]] constexpr bool Empty() const { return width <= 0 || height <= 0; }

        [[nodiscard]] constexpr bool Contains(Point point) const {
            return point.x >= x && point.x < Right() && point.y >= y && point.y < Bottom();
        }

        [[nodiscard]] constexpr Rect Inset(std::int32_t amount) const {
            return Rect{x + amount, y + amount, width - 2 * amount, height - 2 * amount};
        }

        [[nodiscard]] constexpr bool Intersects(Rect other) const {
            return x < other.Right() && Right() > other.x && y < other.Bottom() &&
                   Bottom() > other.y;
        }

        [[nodiscard]] static constexpr Rect Intersection(Rect a, Rect b) {
            const std::int32_t left = a.x > b.x ? a.x : b.x;
            const std::int32_t top = a.y > b.y ? a.y : b.y;
            const std::int32_t right = a.Right() < b.Right() ? a.Right() : b.Right();
            const std::int32_t bottom = a.Bottom() < b.Bottom() ? a.Bottom() : b.Bottom();
            if (right <= left || bottom <= top) {
                return Rect{};
            }
            return Rect{left, top, right - left, bottom - top};
        }
    };

} /* namespace aura::gfx */
