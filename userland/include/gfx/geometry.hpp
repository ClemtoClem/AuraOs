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

    template <typename T=std::int32_t>
    struct Point {
        T x = 0;
        T y = 0;
    };

    template <typename T=std::int32_t>
    struct Size {
        T width = 0;
        T height = 0;
    };

    template <typename T=std::int32_t>
    struct Rect {
        T x = 0;
        T y = 0;
        T width = 0;
        T height = 0;

        [[nodiscard]] constexpr T Right() const { return x + width; }
        [[nodiscard]] constexpr T Bottom() const { return y + height; }
        [[nodiscard]] constexpr bool Empty() const { return width <= 0 || height <= 0; }

        [[nodiscard]] constexpr bool Contains(Point<T> point) const {
            return point.x >= x && point.x < Right() && point.y >= y && point.y < Bottom();
        }

        [[nodiscard]] constexpr Rect Inset(T amount) const {
            return Rect{x + amount, y + amount, width - 2 * amount, height - 2 * amount};
        }

        [[nodiscard]] constexpr bool Intersects(Rect<T> other) const {
            return x < other.Right() && Right() > other.x && y < other.Bottom() &&
                   Bottom() > other.y;
        }

        [[nodiscard]] static constexpr Rect Intersection(Rect a, Rect b) {
            const T left = a.x > b.x ? a.x : b.x;
            const T top = a.y > b.y ? a.y : b.y;
            const T right = a.Right() < b.Right() ? a.Right() : b.Right();
            const T bottom = a.Bottom() < b.Bottom() ? a.Bottom() : b.Bottom();
            if (right <= left || bottom <= top) {
                return Rect{};
            }
            return Rect{left, top, right - left, bottom - top};
        }
    };

} /* namespace aura::gfx */
