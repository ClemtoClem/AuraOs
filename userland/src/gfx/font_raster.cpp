/**
 * @file font_raster.cpp
 * @brief Remplissage anticrénelé des contours de glyphes, en virgule fixe.
 *
 * Les courbes sont aplaties en segments (erreur inférieure à 0,2 pixel), puis
 * chaque pixel est échantillonné sur 16 sous-lignes. Sur une sous-ligne, les
 * intersections avec les segments délimitent des intervalles « intérieurs »
 * (enroulement non nul) dont la couverture horizontale est exacte au 1/256 de
 * pixel. La somme des 16 sous-lignes donne une couverture sur 8 bits.
 */

#include "gfx/font_outline.hpp"

#include "kernel/memory.hpp"

namespace aura::gfx::detail {

namespace {

    constexpr std::int32_t ONE = 256;            // 1 pixel en 24.8
    constexpr std::int32_t SUBLINES = 16;        // échantillons verticaux par pixel
    constexpr std::uint32_t MAX_EDGES = 1u << 16;
    constexpr std::int32_t MAX_DIMENSION = 1024;
    constexpr std::int64_t TOLERANCE = 51;       // 0,2 pixel en 24.8
    constexpr std::int64_t MAX_STEPS = 64;

    [[nodiscard]] std::int64_t FloorDiv(std::int64_t value, std::int64_t divisor) {
        std::int64_t quotient = value / divisor;
        if ((value % divisor != 0) && ((value < 0) != (divisor < 0))) --quotient;
        return quotient;
    }

    [[nodiscard]] std::int64_t Abs(std::int64_t value) { return value < 0 ? -value : value; }

    [[nodiscard]] std::int64_t Sqrt(std::int64_t value) {
        if (value <= 0) return 0;
        std::int64_t root = 0;
        std::int64_t bit = std::int64_t{1} << 62;
        while (bit > value) bit >>= 2;
        while (bit != 0) {
            if (value >= root + bit) {
                value -= root + bit;
                root = (root >> 1) + bit;
            } else {
                root >>= 1;
            }
            bit >>= 2;
        }
        return root;
    }

    [[nodiscard]] std::int64_t Steps(std::int64_t deviation, std::int64_t divisor) {
        const std::int64_t steps = 1 + Sqrt(deviation / divisor);
        return steps > MAX_STEPS ? MAX_STEPS : steps;
    }

    template <typename T>
    [[nodiscard]] bool Grow(T*& buffer, std::uint32_t& capacity, std::uint32_t needed) {
        if (needed <= capacity) return true;
        std::uint32_t next = capacity == 0 ? 256u : capacity;
        while (next < needed) next *= 2;
        auto* grown = static_cast<T*>(malloc(sizeof(T) * next));
        if (grown == nullptr) return false;
        if (buffer != nullptr) {
            memcpy(grown, buffer, sizeof(T) * capacity);
            free(buffer);
        }
        buffer = grown;
        capacity = next;
        return true;
    }

} /* namespace */

void Rasterizer::Begin(std::int64_t scale_num, std::int64_t scale_den, std::int32_t baseline) {
    m_num = scale_num;
    m_den = scale_den > 0 ? scale_den : 1;
    m_baseline = baseline;
    m_edge_count = 0;
    m_open = false;
    m_overflow = false;
    m_min_x = m_min_y = 0x7FFFFFFF;
    m_max_x = m_max_y = -0x7FFFFFFF;
}

void Rasterizer::MapPoint(std::int32_t x, std::int32_t y, std::int32_t& px, std::int32_t& py) const {
    px = static_cast<std::int32_t>(FloorDiv(static_cast<std::int64_t>(x) * m_num, m_den));
    py = m_baseline - static_cast<std::int32_t>(FloorDiv(static_cast<std::int64_t>(y) * m_num, m_den));
}

void Rasterizer::AddLine(std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1) {
    if (x0 < m_min_x) m_min_x = x0;
    if (x0 > m_max_x) m_max_x = x0;
    if (x1 < m_min_x) m_min_x = x1;
    if (x1 > m_max_x) m_max_x = x1;
    if (y0 < m_min_y) m_min_y = y0;
    if (y0 > m_max_y) m_max_y = y0;
    if (y1 < m_min_y) m_min_y = y1;
    if (y1 > m_max_y) m_max_y = y1;
    if (y0 == y1) return;  // horizontal : ne coupe aucune sous-ligne
    if (m_edge_count >= MAX_EDGES || !Grow(m_edges, m_edge_capacity, m_edge_count + 1)) {
        m_overflow = true;
        return;
    }
    m_edges[m_edge_count++] = Edge{x0, y0, x1, y1};
}

void Rasterizer::MoveTo(std::int32_t x, std::int32_t y) {
    if (m_open) Close();
    MapPoint(x, y, m_x, m_y);
    m_start_x = m_x;
    m_start_y = m_y;
    m_open = true;
}

void Rasterizer::LineTo(std::int32_t x, std::int32_t y) {
    std::int32_t px = 0;
    std::int32_t py = 0;
    MapPoint(x, y, px, py);
    AddLine(m_x, m_y, px, py);
    m_x = px;
    m_y = py;
}

void Rasterizer::QuadTo(std::int32_t cx, std::int32_t cy, std::int32_t x, std::int32_t y) {
    std::int32_t x1 = 0, y1 = 0, x2 = 0, y2 = 0;
    MapPoint(cx, cy, x1, y1);
    MapPoint(x, y, x2, y2);
    const std::int64_t x0 = m_x;
    const std::int64_t y0 = m_y;
    // Écart à la corde : |P0 - 2P1 + P2| / (4 n²) <= tolérance.
    const std::int64_t deviation = Abs(x0 - 2 * x1 + x2) + Abs(y0 - 2 * y1 + y2);
    const std::int64_t steps = Steps(deviation, 4 * TOLERANCE);
    const std::int64_t square = steps * steps;
    for (std::int64_t step = 1; step <= steps; ++step) {
        const std::int64_t rest = steps - step;
        const auto px = static_cast<std::int32_t>(
            FloorDiv(rest * rest * x0 + 2 * step * rest * x1 + step * step * x2, square));
        const auto py = static_cast<std::int32_t>(
            FloorDiv(rest * rest * y0 + 2 * step * rest * y1 + step * step * y2, square));
        AddLine(m_x, m_y, px, py);
        m_x = px;
        m_y = py;
    }
    m_x = x2;
    m_y = y2;
}

void Rasterizer::CubicTo(std::int32_t c1x, std::int32_t c1y, std::int32_t c2x, std::int32_t c2y,
                         std::int32_t x, std::int32_t y) {
    std::int32_t x1 = 0, y1 = 0, x2 = 0, y2 = 0, x3 = 0, y3 = 0;
    MapPoint(c1x, c1y, x1, y1);
    MapPoint(c2x, c2y, x2, y2);
    MapPoint(x, y, x3, y3);
    const std::int64_t x0 = m_x;
    const std::int64_t y0 = m_y;
    // Écart à la corde : 3 max|P(i) - 2P(i+1) + P(i+2)| / (4 n²) <= tolérance.
    const std::int64_t first = Abs(x0 - 2 * x1 + x2) + Abs(y0 - 2 * y1 + y2);
    const std::int64_t second = Abs(static_cast<std::int64_t>(x1) - 2 * x2 + x3) +
                                Abs(static_cast<std::int64_t>(y1) - 2 * y2 + y3);
    const std::int64_t deviation = 3 * (first > second ? first : second);
    const std::int64_t steps = Steps(deviation, 4 * TOLERANCE);
    const std::int64_t cube = steps * steps * steps;
    for (std::int64_t step = 1; step <= steps; ++step) {
        const std::int64_t rest = steps - step;
        const std::int64_t a = rest * rest * rest;
        const std::int64_t b = 3 * rest * rest * step;
        const std::int64_t c = 3 * rest * step * step;
        const std::int64_t d = step * step * step;
        const auto px = static_cast<std::int32_t>(FloorDiv(a * x0 + b * x1 + c * x2 + d * x3, cube));
        const auto py = static_cast<std::int32_t>(FloorDiv(a * y0 + b * y1 + c * y2 + d * y3, cube));
        AddLine(m_x, m_y, px, py);
        m_x = px;
        m_y = py;
    }
    m_x = x3;
    m_y = y3;
}

void Rasterizer::Close() {
    if (!m_open) return;
    if (m_x != m_start_x || m_y != m_start_y) {
        AddLine(m_x, m_y, m_start_x, m_start_y);
    }
    m_x = m_start_x;
    m_y = m_start_y;
    m_open = false;
}

bool Rasterizer::Finish(std::uint8_t*& coverage, std::int32_t& width, std::int32_t& height,
                        std::int32_t& left, std::int32_t& top) {
    Close();
    coverage = nullptr;
    width = height = left = top = 0;
    if (m_overflow) return false;
    if (m_edge_count == 0) return true;

    const auto x0 = static_cast<std::int32_t>(FloorDiv(m_min_x, ONE));
    const auto y0 = static_cast<std::int32_t>(FloorDiv(m_min_y, ONE));
    const auto x1 = static_cast<std::int32_t>(FloorDiv(m_max_x + ONE - 1, ONE));
    const auto y1 = static_cast<std::int32_t>(FloorDiv(m_max_y + ONE - 1, ONE));
    const std::int32_t w = x1 - x0;
    const std::int32_t h = y1 - y0;
    if (w <= 0 || h <= 0) return true;
    if (w > MAX_DIMENSION || h > MAX_DIMENSION) return false;

    if (!Grow(m_crossings, m_crossing_capacity, m_edge_count) ||
        !Grow(m_accumulator, m_accumulator_capacity, static_cast<std::uint32_t>(w) + 1u)) {
        return false;
    }
    auto* output = static_cast<std::uint8_t*>(malloc(static_cast<std::size_t>(w) * static_cast<std::size_t>(h)));
    if (output == nullptr) return false;

    const std::int32_t origin_x = x0 * ONE;
    const std::int32_t limit_x = w * ONE;
    for (std::int32_t row = 0; row < h; ++row) {
        for (std::int32_t column = 0; column <= w; ++column) m_accumulator[column] = 0;
        const std::int32_t row_top = (y0 + row) * ONE;

        for (std::int32_t sub = 0; sub < SUBLINES; ++sub) {
            const std::int32_t sample = row_top + sub * (ONE / SUBLINES) + ONE / SUBLINES / 2;
            std::uint32_t count = 0;
            for (std::uint32_t index = 0; index < m_edge_count; ++index) {
                const Edge& edge = m_edges[index];
                const bool down = edge.y1 > edge.y0;
                const std::int32_t low = down ? edge.y0 : edge.y1;
                const std::int32_t high = down ? edge.y1 : edge.y0;
                if (sample < low || sample >= high) continue;
                // Abscisse relative au bord gauche du bitmap, comme celles
                // déjà rangées : le tri compare des grandeurs homogènes.
                const auto x = static_cast<std::int32_t>(
                    edge.x0 - origin_x +
                    FloorDiv(static_cast<std::int64_t>(sample - edge.y0) * (edge.x1 - edge.x0),
                             edge.y1 - edge.y0));
                // Insertion triée : une sous-ligne coupe rarement plus d'une
                // dizaine de segments.
                std::uint32_t slot = count++;
                while (slot > 0 && m_crossings[slot - 1].x > x) {
                    m_crossings[slot] = m_crossings[slot - 1];
                    --slot;
                }
                m_crossings[slot] = Crossing{x, down ? 1 : -1};
            }

            std::int32_t winding = 0;
            std::int32_t start = 0;
            for (std::uint32_t index = 0; index < count; ++index) {
                const std::int32_t before = winding;
                winding += m_crossings[index].winding;
                if (before == 0 && winding != 0) {
                    start = m_crossings[index].x;
                } else if (before != 0 && winding == 0) {
                    std::int32_t a = start < 0 ? 0 : start;
                    std::int32_t b = m_crossings[index].x > limit_x ? limit_x : m_crossings[index].x;
                    if (b <= a) continue;
                    const std::int32_t first = a / ONE;
                    const std::int32_t last = b / ONE;
                    if (first == last) {
                        m_accumulator[first] += b - a;
                        continue;
                    }
                    m_accumulator[first] += ONE - (a % ONE);
                    for (std::int32_t column = first + 1; column < last; ++column) {
                        m_accumulator[column] += ONE;
                    }
                    m_accumulator[last] += b % ONE;
                }
            }
        }

        std::uint8_t* line = output + static_cast<std::size_t>(row) * static_cast<std::size_t>(w);
        for (std::int32_t column = 0; column < w; ++column) {
            // 16 sous-lignes x 256 = 4096 pour un pixel plein.
            std::int32_t value = (m_accumulator[column] * 255 + 2048) >> 12;
            if (value > 255) value = 255;
            line[column] = static_cast<std::uint8_t>(value);
        }
    }

    coverage = output;
    width = w;
    height = h;
    left = x0;
    top = y0;
    return true;
}

void Rasterizer::Release() {
    if (m_edges != nullptr) free(m_edges);
    if (m_crossings != nullptr) free(m_crossings);
    if (m_accumulator != nullptr) free(m_accumulator);
    m_edges = nullptr;
    m_crossings = nullptr;
    m_accumulator = nullptr;
    m_edge_capacity = m_crossing_capacity = m_accumulator_capacity = 0;
    m_edge_count = 0;
}

} /* namespace aura::gfx::detail */
