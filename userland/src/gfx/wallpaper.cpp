#include "gfx/wallpaper.hpp"

#include "memory/sync/lock_guard.hpp"
#include "memory/sync/spinlock.hpp"
#include "sys/abi.hpp"

namespace aura::gfx::wallpaper {

namespace {

    constexpr Style STYLES[] = {
        {"aurora", "Aurore", Color::Rgb(0x0B1026), Color::Rgb(0x19C3A6)},
        {"bloom", "Eclosion", Color::Rgb(0x081226), Color::Rgb(0x3A7BFF)},
        {"sunset", "Crepuscule", Color::Rgb(0x2B1055), Color::Rgb(0xFF9966)},
        {"ocean", "Ocean", Color::Rgb(0x03142B), Color::Rgb(0x0E6E8C)},
        {"forest", "Foret", Color::Rgb(0x0F2027), Color::Rgb(0x17332A)},
        {"graphite", "Graphite", Color::Rgb(0x1B1E24), Color::Rgb(0x121418)},
        {"dawn", "Aube", Color::Rgb(0xE8F0FF), Color::Rgb(0xF9E3EA)},
    };
    constexpr std::size_t STYLE_COUNT = sizeof(STYLES) / sizeof(STYLES[0]);

    /// Couleur en 8.8 fixe par canal : les halos s'additionnent sans perte.
    struct Accum {
        std::int32_t r = 0;
        std::int32_t g = 0;
        std::int32_t b = 0;
    };

    constexpr std::uint8_t BAYER[4][4] = {
        {0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};

    [[nodiscard]] std::int32_t Clamp(std::int32_t value, std::int32_t low, std::int32_t high) {
        return value < low ? low : (value > high ? high : value);
    }

    /// Sinus approche par paraboles : periode 1024, amplitude 256.
    [[nodiscard]] std::int32_t Sine(std::int32_t phase) {
        const std::int32_t t = phase & 1023;
        const std::int32_t u = t & 511;
        const std::int32_t value = (u * (512 - u)) >> 8;
        return t < 512 ? value : -value;
    }

    /// Degrade vertical a quatre arrets regulierement espaces.
    [[nodiscard]] Accum Vertical(const Color (&stops)[4], std::int32_t y, std::int32_t height) {
        const std::int32_t position = height > 1 ? (y * 3 * 256) / (height - 1) : 0;
        const std::int32_t segment = Clamp(position >> 8, 0, 2);
        const std::int32_t t = position - segment * 256;
        const Color a = stops[segment];
        const Color b = stops[segment + 1];
        return Accum{a.red * (256 - t) + b.red * t, a.green * (256 - t) + b.green * t,
                     a.blue * (256 - t) + b.blue * t};
    }

    /// Halo elliptique : contribution 0..256 decroissant en carre.
    [[nodiscard]] std::int32_t Glow(std::int32_t x, std::int32_t y, std::int32_t cx,
                                    std::int32_t cy, std::int32_t rx, std::int32_t ry) {
        if (rx <= 0 || ry <= 0) return 0;
        const std::int64_t dx = static_cast<std::int64_t>(x - cx) * 256 / rx;
        const std::int64_t dy = static_cast<std::int64_t>(y - cy) * 256 / ry;
        const std::int64_t distance = (dx * dx + dy * dy) >> 8;
        if (distance >= 256) return 0;
        const std::int32_t t = 256 - static_cast<std::int32_t>(distance);
        return (t * t) >> 8;
    }

    void AddLight(Accum& accum, Color color, std::int32_t weight, std::int32_t strength) {
        const std::int32_t amount = (weight * strength) >> 8;
        accum.r += color.red * amount;
        accum.g += color.green * amount;
        accum.b += color.blue * amount;
    }

    void MixTo(Accum& accum, Color color, std::int32_t amount) {
        amount = Clamp(amount, 0, 256);
        accum.r = (accum.r * (256 - amount) + color.red * 256 * amount) >> 8;
        accum.g = (accum.g * (256 - amount) + color.green * 256 * amount) >> 8;
        accum.b = (accum.b * (256 - amount) + color.blue * 256 * amount) >> 8;
    }

    /// Assombrit les bords : le regard revient au centre de l'ecran.
    void Vignette(Accum& accum, std::int32_t x, std::int32_t y, std::int32_t width,
                  std::int32_t height, std::int32_t strength) {
        const std::int32_t edge = 256 - Glow(x, y, width / 2, height / 2, width, (height * 3) / 2);
        const std::int32_t factor = 256 - ((edge * strength) >> 8);
        accum.r = (accum.r * factor) >> 8;
        accum.g = (accum.g * factor) >> 8;
        accum.b = (accum.b * factor) >> 8;
    }

    [[nodiscard]] std::uint32_t Pack(const Accum& accum, std::int32_t x, std::int32_t y) {
        const std::int32_t dither = BAYER[y & 3][x & 3];
        const std::int32_t r = Clamp((accum.r >> 8) + (dither >> 1) - 4, 0, 255);
        const std::int32_t g = Clamp((accum.g >> 8) + (dither >> 2) - 2, 0, 255);
        const std::int32_t b = Clamp((accum.b >> 8) + (dither >> 1) - 4, 0, 255);
        return (static_cast<std::uint32_t>(r) << 16) | (static_cast<std::uint32_t>(g) << 8) |
               static_cast<std::uint32_t>(b);
    }

    // ------------------------------------------------------------------
    // Styles proceduraux
    // ------------------------------------------------------------------

    Accum Aurora(std::int32_t x, std::int32_t y, std::int32_t w, std::int32_t h) {
        static constexpr Color stops[4] = {Color::Rgb(0x070B1C), Color::Rgb(0x0E1838),
                                           Color::Rgb(0x0B1430), Color::Rgb(0x060912)};
        Accum accum = Vertical(stops, y, h);
        // Rubans : une onde horizontale dont la bande lumineuse ondule.
        for (std::int32_t ribbon = 0; ribbon < 2; ++ribbon) {
            const std::int32_t phase = (x * (ribbon == 0 ? 1536 : 1024)) / (w > 0 ? w : 1);
            const std::int32_t center = (h * (ribbon == 0 ? 36 : 46)) / 100 +
                                        (Sine(phase + ribbon * 300) * h) / (ribbon == 0 ? 2600 : 3600);
            const std::int32_t thickness = (h * (ribbon == 0 ? 13 : 9)) / 100 +
                                           (Sine(phase * 2 + 140) * h) / 6000;
            const std::int32_t distance = y > center ? y - center : (center - y) * 2;
            if (distance < thickness) {
                const std::int32_t t = ((thickness - distance) * 256) / (thickness > 0 ? thickness : 1);
                AddLight(accum, ribbon == 0 ? Color::Rgb(0x1DE9B6) : Color::Rgb(0x7C4DFF),
                         (t * t) >> 8, ribbon == 0 ? 120 : 90);
            }
        }
        AddLight(accum, Color::Rgb(0x2F7BFF), Glow(x, y, w / 2, h + h / 8, w * 3 / 4, h / 2), 70);
        AddLight(accum, Color::Rgb(0x9C27B0), Glow(x, y, (w * 4) / 5, h / 6, w / 3, h / 3), 50);
        Vignette(accum, x, y, w, h, 110);
        return accum;
    }

    Accum Bloom(std::int32_t x, std::int32_t y, std::int32_t w, std::int32_t h) {
        static constexpr Color stops[4] = {Color::Rgb(0x0A1A3A), Color::Rgb(0x0B2150),
                                           Color::Rgb(0x0A1C46), Color::Rgb(0x071230)};
        Accum accum = Vertical(stops, y, h);
        const std::int32_t cx = w / 2;
        const std::int32_t cy = (h * 58) / 100;
        // Petales : des halos decales autour du centre, comme une fleur ouverte.
        for (std::int32_t petal = 0; petal < 5; ++petal) {
            const std::int32_t angle = petal * 205;
            const std::int32_t px = cx + (Sine(angle + 256) * w) / 2200;
            const std::int32_t py = cy + (Sine(angle) * h) / 1500;
            AddLight(accum, Color::Rgb(0x2E6BFF), Glow(x, y, px, py, w / 5, h / 4), 95);
        }
        AddLight(accum, Color::Rgb(0x6FD3FF), Glow(x, y, cx, cy, w / 9, h / 7), 140);
        AddLight(accum, Color::Rgb(0x1E40AF), Glow(x, y, cx, cy, w / 2, (h * 2) / 3), 80);
        Vignette(accum, x, y, w, h, 120);
        return accum;
    }

    Accum Sunset(std::int32_t x, std::int32_t y, std::int32_t w, std::int32_t h) {
        static constexpr Color stops[4] = {Color::Rgb(0x1E0B45), Color::Rgb(0x6A1B7A),
                                           Color::Rgb(0xD5487F), Color::Rgb(0xFF9E6B)};
        const std::int32_t horizon = (h * 64) / 100;
        Accum accum = Vertical(stops, y < horizon ? y : horizon, horizon);
        AddLight(accum, Color::Rgb(0xFFD27A), Glow(x, y, w / 2, (h * 60) / 100, w / 4, h / 5), 150);
        // Disque solaire net, legerement adouci au bord.
        const std::int32_t sun = Glow(x, y, w / 2, (h * 60) / 100, h / 9, h / 9);
        if (sun > 0) MixTo(accum, Color::Rgb(0xFFE6A8), sun > 90 ? 256 : sun * 256 / 90);
        // Collines en couches : chaque crete est une somme de deux ondes.
        static constexpr Color hills[3] = {Color::Rgb(0x4A1D5C), Color::Rgb(0x2D1240),
                                           Color::Rgb(0x170926)};
        for (std::int32_t layer = 0; layer < 3; ++layer) {
            const std::int32_t phase = (x * (700 + layer * 380)) / (w > 0 ? w : 1);
            const std::int32_t crest = (h * (66 + layer * 9)) / 100 +
                                       (Sine(phase + layer * 170) * h) / (1400 + layer * 300) +
                                       (Sine(phase * 3 + 90) * h) / 7000;
            if (y >= crest) {
                MixTo(accum, hills[layer], 256);
                const std::int32_t depth = y - crest;
                if (depth < 3) AddLight(accum, Color::Rgb(0xFF8A65), (3 - depth) * 60, 120);
            }
        }
        return accum;
    }

    Accum Ocean(std::int32_t x, std::int32_t y, std::int32_t w, std::int32_t h) {
        static constexpr Color stops[4] = {Color::Rgb(0x021024), Color::Rgb(0x052F5F),
                                           Color::Rgb(0x0A4D7A), Color::Rgb(0x0C6E8F)};
        Accum accum = Vertical(stops, y, h);
        for (std::int32_t band = 0; band < 6; ++band) {
            const std::int32_t phase = (x * (512 + band * 160)) / (w > 0 ? w : 1);
            const std::int32_t center = (h * (40 + band * 10)) / 100 +
                                        (Sine(phase + band * 211) * h) / (1800 + band * 200);
            const std::int32_t distance = y > center ? y - center : center - y;
            const std::int32_t width = 2 + band;
            if (distance < width * 8) {
                const std::int32_t t = 256 - (distance * 256) / (width * 8);
                AddLight(accum, Color::Rgb(0x4FC3F7), (t * t) >> 8, 26 + band * 4);
            }
        }
        AddLight(accum, Color::Rgb(0x80DEEA), Glow(x, y, (w * 3) / 4, 0, w / 2, h / 3), 60);
        Vignette(accum, x, y, w, h, 90);
        return accum;
    }

    Accum Forest(std::int32_t x, std::int32_t y, std::int32_t w, std::int32_t h) {
        static constexpr Color stops[4] = {Color::Rgb(0x0B1E26), Color::Rgb(0x1D3B46),
                                           Color::Rgb(0x2C5364), Color::Rgb(0x3D6B6A)};
        Accum accum = Vertical(stops, y, h);
        AddLight(accum, Color::Rgb(0xC8E6C9), Glow(x, y, (w * 3) / 10, (h * 3) / 10, w / 6, h / 6), 70);
        static constexpr Color ridges[3] = {Color::Rgb(0x1E4038), Color::Rgb(0x132B25),
                                            Color::Rgb(0x0A1814)};
        for (std::int32_t layer = 0; layer < 3; ++layer) {
            const std::int32_t phase = (x * (900 + layer * 500)) / (w > 0 ? w : 1);
            std::int32_t wave = Sine(phase + layer * 260);
            if (wave < 0) wave = -wave;  // Cretes pointues : |sin|.
            const std::int32_t crest = (h * (52 + layer * 12)) / 100 - (wave * h) / (900 + layer * 400) +
                                       (Sine(phase * 4) * h) / 9000;
            if (y >= crest) {
                MixTo(accum, ridges[layer], 256);
            } else if (crest - y < h / 14) {
                // Brume au pied des cretes.
                AddLight(accum, Color::Rgb(0x9FB8B0), ((h / 14 - (crest - y)) * 256) / (h / 14 > 0 ? h / 14 : 1), 22);
            }
        }
        Vignette(accum, x, y, w, h, 80);
        return accum;
    }

    Accum Graphite(std::int32_t x, std::int32_t y, std::int32_t w, std::int32_t h) {
        static constexpr Color stops[4] = {Color::Rgb(0x23262E), Color::Rgb(0x1B1E24),
                                           Color::Rgb(0x16181D), Color::Rgb(0x101216)};
        Accum accum = Vertical(stops, y, h);
        if (((x + y) % 28) < 1) AddLight(accum, Color::Rgb(0xFFFFFF), 256, 8);
        AddLight(accum, Color::Rgb(0x4C9AFF), Glow(x, y, w / 5, h / 5, w / 2, h / 2), 26);
        Vignette(accum, x, y, w, h, 100);
        return accum;
    }

    Accum Dawn(std::int32_t x, std::int32_t y, std::int32_t w, std::int32_t h) {
        static constexpr Color stops[4] = {Color::Rgb(0xDCE8FF), Color::Rgb(0xEAF0FF),
                                           Color::Rgb(0xF6EEF4), Color::Rgb(0xFBEDE3)};
        Accum accum = Vertical(stops, y, h);
        const std::int32_t pink = Glow(x, y, (w * 3) / 4, (h * 7) / 10, w / 2, h / 2);
        const std::int32_t blue = Glow(x, y, w / 4, h / 4, w / 2, h / 2);
        MixTo(accum, Color::Rgb(0xF8C8DC), (pink * 120) >> 8);
        MixTo(accum, Color::Rgb(0xB8D4FF), (blue * 120) >> 8);
        return accum;
    }

    using Generator = Accum (*)(std::int32_t, std::int32_t, std::int32_t, std::int32_t);
    constexpr Generator GENERATORS[STYLE_COUNT] = {&Aurora, &Bloom, &Sunset, &Ocean,
                                                   &Forest, &Graphite, &Dawn};

    // Les styles sont des degrades et des halos : un contenu sans detail
    // fin. On l'evalue sur une grille de STEP pixels puis on interpole :
    // seize fois moins de calcul pour une image indiscernable, ce qui compte
    // a chaque changement de resolution ou d'ecran (et en emulation).
    constexpr std::int32_t STEP = 4;
    constexpr std::size_t GRID_COLUMNS = 4096 / STEP + 2;
    constinit aura::kernel::memory::Spinlock g_grid_lock{};
    Accum g_grid[2][GRID_COLUMNS]{};

    void EvaluateRow(Generator generate, std::int32_t gy, std::int32_t columns, std::int32_t w,
                     std::int32_t h, Accum* row) {
        const std::int32_t y = gy * STEP < h ? gy * STEP : h - 1;
        for (std::int32_t gx = 0; gx < columns; ++gx) {
            const std::int32_t x = gx * STEP < w ? gx * STEP : w - 1;
            row[gx] = generate(x, y, w, h);
        }
    }

    void RenderProcedural(std::size_t index, Canvas& target) {
        const Generator generate = GENERATORS[index < STYLE_COUNT ? index : 0];
        const std::int32_t w = target.Width();
        const std::int32_t h = target.Height();
        std::uint32_t* pixels = target.Pixels();
        const std::int32_t columns = (w + STEP - 1) / STEP + 1;
        if (static_cast<std::size_t>(columns) > GRID_COLUMNS) {
            // Hors grille (tres grande largeur) : calcul exact.
            for (std::int32_t y = 0; y < h; ++y) {
                std::uint32_t* row = pixels + static_cast<std::size_t>(y) * static_cast<std::size_t>(target.Stride());
                for (std::int32_t x = 0; x < w; ++x) row[x] = Pack(generate(x, y, w, h), x, y);
            }
            return;
        }
        const aura::kernel::memory::LockGuard guard(g_grid_lock);
        Accum* top = g_grid[0];
        Accum* bottom = g_grid[1];
        EvaluateRow(generate, 0, columns, w, h, top);
        EvaluateRow(generate, 1, columns, w, h, bottom);
        std::int32_t band = 0;
        for (std::int32_t y = 0; y < h; ++y) {
            if (y / STEP != band) {
                band = y / STEP;
                Accum* swap = top;
                top = bottom;
                bottom = swap;
                EvaluateRow(generate, band + 1, columns, w, h, bottom);
            }
            const std::int32_t fy = y - band * STEP;
            std::uint32_t* row = pixels + static_cast<std::size_t>(y) * static_cast<std::size_t>(target.Stride());
            for (std::int32_t x = 0; x < w; ++x) {
                const std::int32_t gx = x / STEP;
                const std::int32_t fx = x - gx * STEP;
                const Accum& a = top[gx];
                const Accum& b = top[gx + 1];
                const Accum& c = bottom[gx];
                const Accum& d = bottom[gx + 1];
                const auto mix = [fx, fy](std::int32_t p, std::int32_t q, std::int32_t r, std::int32_t t) {
                    const std::int32_t upper = p * (STEP - fx) + q * fx;
                    const std::int32_t lower = r * (STEP - fx) + t * fx;
                    return (upper * (STEP - fy) + lower * fy) / (STEP * STEP);
                };
                row[x] = Pack(Accum{mix(a.r, b.r, c.r, d.r), mix(a.g, b.g, c.g, d.g), mix(a.b, b.b, c.b, d.b)}, x, y);
            }
        }
    }

    // ------------------------------------------------------------------
    // BMP lu en flux : jamais plus d'une ligne source en memoire.
    // ------------------------------------------------------------------

    constexpr std::size_t ROW_CAPACITY = 4096 * 4;
    constinit aura::kernel::memory::Spinlock g_bmp_lock{};
    alignas(16) std::uint8_t g_row[ROW_CAPACITY]{};

    [[nodiscard]] std::uint32_t Read32(const std::uint8_t* data) {
        return static_cast<std::uint32_t>(data[0]) | (static_cast<std::uint32_t>(data[1]) << 8) |
               (static_cast<std::uint32_t>(data[2]) << 16) |
               (static_cast<std::uint32_t>(data[3]) << 24);
    }

    [[nodiscard]] std::int64_t ReadFile(aura::kernel::lib::StringView path, std::uint64_t offset,
                                        void* buffer, std::size_t size) {
        const auto read = aura::kernel::sys::Invoke(
            aura::kernel::sys::Number::FileRead,
            aura::kernel::sys::Args::Of(reinterpret_cast<std::uintptr_t>(path.Data()), path.Size(),
                                  offset, reinterpret_cast<std::uintptr_t>(buffer), size));
        return read.IsOk() ? read.value : -1;
    }

    [[nodiscard]] bool RenderBmp(aura::kernel::lib::StringView path, Canvas& target) {
        std::uint8_t header[54]{};
        if (ReadFile(path, 0, header, sizeof(header)) != static_cast<std::int64_t>(sizeof(header)) ||
            header[0] != 'B' || header[1] != 'M') {
            return false;
        }
        const std::uint32_t pixel_offset = Read32(header + 10);
        const auto source_width = static_cast<std::int32_t>(Read32(header + 18));
        auto source_height = static_cast<std::int32_t>(Read32(header + 22));
        const std::uint32_t bits = static_cast<std::uint32_t>(header[28]) |
                                   (static_cast<std::uint32_t>(header[29]) << 8);
        const std::uint32_t compression = Read32(header + 30);
        const bool top_down = source_height < 0;
        if (top_down) source_height = -source_height;
        if (source_width <= 0 || source_height <= 0 || (bits != 24 && bits != 32) ||
            (compression != 0 && compression != 3)) {
            return false;
        }
        const std::size_t bytes = bits / 8;
        const std::size_t row_bytes =
            ((static_cast<std::size_t>(source_width) * bytes) + 3u) & ~static_cast<std::size_t>(3);
        if (row_bytes > ROW_CAPACITY) {
            return false;
        }

        // Recadrage « cover » : l'image remplit l'ecran sans deformation, la
        // partie qui deborde est rognee de facon centree.
        const std::int32_t w = target.Width();
        const std::int32_t h = target.Height();
        std::int32_t crop_x = 0;
        std::int32_t crop_y = 0;
        std::int32_t crop_w = source_width;
        std::int32_t crop_h = source_height;
        if (static_cast<std::int64_t>(w) * source_height > static_cast<std::int64_t>(h) * source_width) {
            crop_h = static_cast<std::int32_t>((static_cast<std::int64_t>(source_width) * h) / w);
            crop_y = (source_height - crop_h) / 2;
        } else {
            crop_w = static_cast<std::int32_t>((static_cast<std::int64_t>(source_height) * w) / h);
            crop_x = (source_width - crop_w) / 2;
        }
        if (crop_w <= 0 || crop_h <= 0) return false;

        const aura::kernel::memory::LockGuard guard(g_bmp_lock);
        std::int32_t cached = -1;
        for (std::int32_t y = 0; y < h; ++y) {
            const std::int32_t source_y = crop_y + static_cast<std::int32_t>(
                                                       (static_cast<std::int64_t>(y) * crop_h) / h);
            const std::int32_t file_row = top_down ? source_y : source_height - 1 - source_y;
            if (file_row != cached) {
                const std::uint64_t offset =
                    pixel_offset + static_cast<std::uint64_t>(file_row) * row_bytes;
                if (ReadFile(path, offset, g_row, row_bytes) < static_cast<std::int64_t>(row_bytes)) {
                    return false;
                }
                cached = file_row;
            }
            std::uint32_t* row = target.Pixels() + static_cast<std::size_t>(y) *
                                                       static_cast<std::size_t>(target.Stride());
            for (std::int32_t x = 0; x < w; ++x) {
                const std::int32_t source_x =
                    crop_x + static_cast<std::int32_t>((static_cast<std::int64_t>(x) * crop_w) / w);
                const std::uint8_t* pixel = g_row + static_cast<std::size_t>(source_x) * bytes;
                row[x] = (static_cast<std::uint32_t>(pixel[2]) << 16) |
                         (static_cast<std::uint32_t>(pixel[1]) << 8) | pixel[0];
            }
        }
        return true;
    }

} /* namespace */

std::size_t Count() {
    return STYLE_COUNT;
}

const Style& At(std::size_t index) {
    return STYLES[index < STYLE_COUNT ? index : 0];
}

std::size_t IndexOf(aura::kernel::lib::StringView id) {
    for (std::size_t index = 0; index < STYLE_COUNT; ++index) {
        if (id == aura::kernel::lib::StringView{STYLES[index].id}) return index;
    }
    return STYLE_COUNT;
}

bool Render(aura::kernel::lib::StringView spec, Canvas& target) {
    if (!target.IsValid() || target.Width() <= 0 || target.Height() <= 0) {
        return false;
    }
    if (!spec.Empty() && spec[0] == '/') {
        if (RenderBmp(spec, target)) return true;
        RenderProcedural(0, target);
        return false;
    }
    const std::size_t index = IndexOf(spec);
    RenderProcedural(index, target);
    return index < STYLE_COUNT;
}

} /* namespace aura::gfx::wallpaper */
