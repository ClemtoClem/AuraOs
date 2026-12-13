#pragma once

/**
 * @file geometry.hpp
 * @brief Rectangles entiers, sans flottants.
 *
 * Le compositeur ne calcule pas de sous-pixels : chaque widget occupe un
 * rectangle entier. C'est plus simple a tester, plus rapide sur un framebuffer
 * non acceleré, et cela rend les captures reproductibles au pixel près.
 */

#include <cstddef>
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

        [[nodiscard]] constexpr Rect Expand(T amount) const { return Inset(-amount); }

        [[nodiscard]] constexpr Rect Offset(T dx, T dy) const {
            return Rect{x + dx, y + dy, width, height};
        }

        [[nodiscard]] constexpr bool operator==(const Rect& other) const {
            return x == other.x && y == other.y && width == other.width &&
                   height == other.height;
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

        /// Plus petit rectangle couvrant les deux. Un rectangle vide est neutre.
        [[nodiscard]] static constexpr Rect Union(Rect a, Rect b) {
            if (a.Empty()) return b;
            if (b.Empty()) return a;
            const T left = a.x < b.x ? a.x : b.x;
            const T top = a.y < b.y ? a.y : b.y;
            const T right = a.Right() > b.Right() ? a.Right() : b.Right();
            const T bottom = a.Bottom() > b.Bottom() ? a.Bottom() : b.Bottom();
            return Rect{left, top, right - left, bottom - top};
        }

        [[nodiscard]] constexpr T Area() const { return Empty() ? T{} : width * height; }
    };

    /**
     * Zones a recomposer pendant une image.
     *
     * Le compositeur ne redessine et ne presente que ces rectangles : deplacer
     * la souris ne touche que l'ancien et le nouvel emplacement du curseur, au
     * lieu de recopier 1920x1080 pixels vers le framebuffer. La liste est
     * bornee ; au-dela, ou lorsque deux zones se recouvrent largement, elles
     * sont fusionnees. Le resultat reste toujours un sur-ensemble exact.
     */
    class Damage {
    public:
        static constexpr std::size_t MAX_RECTS = 8;

        constexpr void Add(Rect<std::int32_t> rect) {
            if (m_full || rect.Empty()) return;
            // Fusionner avec une zone voisine si l'union coute peu : moins de
            // rectangles, donc moins de passes de dessin et d'appels noyau.
            for (std::size_t index = 0; index < m_count; ++index) {
                const Rect<std::int32_t> merged = Rect<std::int32_t>::Union(m_rects[index], rect);
                if (merged.Area() <= m_rects[index].Area() + rect.Area() + 4096) {
                    m_rects[index] = merged;
                    return;
                }
            }
            if (m_count < MAX_RECTS) {
                m_rects[m_count++] = rect;
                return;
            }
            Rect<std::int32_t> bounds = rect;
            for (std::size_t index = 0; index < m_count; ++index) {
                bounds = Rect<std::int32_t>::Union(bounds, m_rects[index]);
            }
            m_rects[0] = bounds;
            m_count = 1;
        }

        constexpr void AddAll() { m_full = true; }
        constexpr void Clear() { m_full = false; m_count = 0; }

        [[nodiscard]] constexpr bool Full() const { return m_full; }
        [[nodiscard]] constexpr bool Pending() const { return m_full || m_count != 0; }
        [[nodiscard]] constexpr std::size_t Count() const { return m_count; }
        [[nodiscard]] constexpr Rect<std::int32_t> At(std::size_t index) const {
            return index < m_count ? m_rects[index] : Rect<std::int32_t>{};
        }

    private:
        Rect<std::int32_t> m_rects[MAX_RECTS]{};
        std::size_t m_count = 0;
        bool m_full = false;
    };

} /* namespace aura::gfx */
