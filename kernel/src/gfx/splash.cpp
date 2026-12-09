#include "gfx/splash.hpp"

#include "gfx/framebuffer.hpp"

namespace kernel::gfx::Splash {

namespace {

    // Pixel est en B,G,R : les literaux ci-dessous viennent de couleurs RGB.
    constexpr Pixel BACKGROUND{0x18, 0x11, 0x0D, 255};
    constexpr Pixel TRACK{0x3A, 0x2C, 0x24, 255};
    constexpr Pixel ACCENT{0xFF, 0x9A, 0x4C, 255};
    constexpr Pixel ACCENT_DARK{0xA8, 0x5C, 0x2B, 255};
    constexpr Pixel TEXT{0xF8, 0xF1, 0xEC, 255};
    constexpr Pixel TEXT_DIM{0xAD, 0x9B, 0x8F, 255};
    constexpr Pixel SUCCESS{0x8A, 0xC3, 0x4C, 255};

    struct Geometry {
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::uint32_t unit = 1;
        std::uint32_t title_scale = 2;
        std::uint32_t subtitle_scale = 1;
        std::uint32_t bar_x = 0;
        std::uint32_t bar_y = 0;
        std::uint32_t bar_width = 0;
        std::uint32_t bar_height = 0;
        std::uint32_t label_y = 0;
        std::uint32_t footer_y = 0;
        char label[64]{};
        std::uint32_t percent = 0;
    };

    Geometry g_geometry{};
    bool g_visible = false;

    [[nodiscard]] std::uint32_t TextWidth(const char* text, std::uint32_t scale) {
        std::uint32_t length = 0;
        while (text[length] != '\0') {
            ++length;
        }
        return length * 8u * scale;
    }

    void CopyLabel(char* destination, const char* source) {
        if (source == nullptr) {
            destination[0] = '\0';
            return;
        }
        std::size_t index = 0;
        while (source[index] != '\0' && index + 1 < 64) {
            destination[index] = source[index];
            ++index;
        }
        destination[index] = '\0';
    }

    void DrawCentered(const char* text, std::uint32_t center_x, std::uint32_t y,
                      std::uint32_t scale, Pixel colour) {
        const std::uint32_t width = TextWidth(text, scale);
        const std::uint32_t x = center_x > width / 2 ? center_x - width / 2 : 0;
        (void)Screen().DrawText(x, y, text, colour, scale);
    }

    void DrawStatic() {
        Geometry& geometry = g_geometry;

        (void)Screen().Fill(BACKGROUND);

        // Bande d'accent verticale et marque simple : un carre arrondi
        // approximé par trois rectangles, sans allocation.
        const std::uint32_t mark = 18u * geometry.unit;
        const std::uint32_t center_x = geometry.width / 2;
        const std::uint32_t mark_x = center_x - mark / 2;
        const std::uint32_t mark_y = geometry.height / 3 - mark;
        (void)Screen().FillRect(mark_x + mark / 6, mark_y, mark - mark / 3,
                                mark / 6, ACCENT_DARK);
        (void)Screen().FillRect(mark_x, mark_y + mark / 6, mark,
                                mark - mark / 3, ACCENT);
        (void)Screen().FillRect(mark_x + mark / 6, mark_y + mark - mark / 6,
                                mark - mark / 3, mark / 6, ACCENT_DARK);
        (void)Screen().DrawText(mark_x + mark / 2 - 4u * geometry.title_scale,
                                mark_y + mark / 2 - 8u * geometry.title_scale,
                                "A", TEXT, geometry.title_scale);

        DrawCentered("AuraOS", center_x, geometry.height / 3 + geometry.unit * 8,
                     geometry.title_scale, TEXT);
        DrawCentered("NOVA 0.2", center_x,
                     geometry.height / 3 + geometry.unit * 8 +
                         geometry.title_scale * 20,
                     geometry.subtitle_scale, ACCENT);
        DrawCentered("bare-metal operating system", center_x,
                     geometry.height / 3 + geometry.unit * 8 +
                         geometry.title_scale * 20 + geometry.subtitle_scale * 22,
                     geometry.subtitle_scale, TEXT_DIM);

        // Barre de progression.
        (void)Screen().FillRect(geometry.bar_x, geometry.bar_y, geometry.bar_width,
                                geometry.bar_height, TRACK);
        (void)Screen().FillRect(geometry.bar_x, geometry.bar_y, geometry.bar_width / 3,
                                geometry.bar_height, ACCENT_DARK);

        // Pied de page.
        DrawCentered("x86_64   -   AArch64   -   RISC-V 64", center_x,
                     geometry.footer_y, geometry.subtitle_scale, TEXT_DIM);
    }

    void DrawProgress() {
        Geometry& geometry = g_geometry;

        // Effacer le libelle et la barre avant de redessiner : un libelle plus
        // court ne doit pas laisser de caracteres du precedent.
        const std::uint32_t clear_y = geometry.bar_y > geometry.unit * 8
                                          ? geometry.bar_y - geometry.unit * 8
                                          : 0;
        (void)Screen().FillRect(geometry.bar_x - geometry.unit * 4, clear_y,
                                geometry.bar_width + geometry.unit * 8,
                                geometry.bar_height + geometry.unit * 32 +
                                    geometry.subtitle_scale * 24,
                                BACKGROUND);
        (void)Screen().FillRect(geometry.bar_x, geometry.bar_y, geometry.bar_width,
                                geometry.bar_height, TRACK);
        const std::uint32_t filled =
            static_cast<std::uint32_t>(static_cast<std::uint64_t>(geometry.bar_width) *
                                       geometry.percent / 100u);
        if (filled != 0) {
            (void)Screen().FillRect(geometry.bar_x, geometry.bar_y, filled,
                                    geometry.bar_height,
                                    geometry.percent >= 100 ? SUCCESS : ACCENT);
        }

        char percent_text[8] = {' ', ' ', ' ', '0', '0', ' ', '%', '\0'};
        percent_text[3] = static_cast<char>('0' + (geometry.percent / 10) % 10);
        percent_text[4] = static_cast<char>('0' + geometry.percent % 10);
        if (geometry.percent >= 100) {
            percent_text[2] = '1';
            percent_text[3] = '0';
            percent_text[4] = '0';
        }
        DrawCentered(geometry.label, geometry.width / 2,
                     geometry.label_y, geometry.subtitle_scale, TEXT_DIM);
        (void)Screen().DrawText(geometry.bar_x + geometry.bar_width + geometry.unit * 4,
                                geometry.bar_y - geometry.unit, percent_text,
                                TEXT_DIM, geometry.subtitle_scale);
    }

} /* namespace */

Metrics MetricsFor(std::uint32_t width, std::uint32_t height) {
    Metrics metrics{};
    (void)height;
    metrics.unit = width / 1280u;
    if (metrics.unit < 1) metrics.unit = 1;
    if (metrics.unit > 4) metrics.unit = 4;
    metrics.title_scale = width / 960u;
    if (metrics.title_scale < 2) metrics.title_scale = 2;
    if (metrics.title_scale > 8) metrics.title_scale = 8;
    metrics.subtitle_scale = metrics.title_scale / 2;
    if (metrics.subtitle_scale < 1) metrics.subtitle_scale = 1;
    return metrics;
}

bool Show() {
    if (!Screen().IsReady()) {
        return false;
    }
    const DisplayInfo& info = Screen().Info();
    if (info.width < 320 || info.height < 200) {
        return false;
    }

    g_geometry = Geometry{};
    g_geometry.width = info.width;
    g_geometry.height = info.height;
    const Metrics metrics = MetricsFor(info.width, info.height);
    g_geometry.unit = metrics.unit;
    g_geometry.title_scale = metrics.title_scale;
    g_geometry.subtitle_scale = metrics.subtitle_scale;

    g_geometry.bar_width = info.width / 2u;
    if (g_geometry.bar_width > 1600) {
        g_geometry.bar_width = 1600;
    }
    g_geometry.bar_height = 6u * g_geometry.unit;
    g_geometry.bar_x = (info.width - g_geometry.bar_width) / 2u;
    g_geometry.bar_y = info.height * 3u / 5u;
    g_geometry.label_y = g_geometry.bar_y + g_geometry.bar_height +
                         g_geometry.unit * 10;
    g_geometry.footer_y = info.height - g_geometry.unit * 20;
    CopyLabel(g_geometry.label, "Initialisation du noyau");
    g_geometry.percent = 0;

    g_visible = true;
    DrawStatic();
    DrawProgress();
    return true;
}

void Advance(std::uint32_t percent, const char* label) {
    if (!g_visible) {
        return;
    }
    if (percent > 100) {
        percent = 100;
    }
    g_geometry.percent = percent;
    if (label != nullptr) {
        CopyLabel(g_geometry.label, label);
    }
    DrawProgress();
}

void Refresh() {
    if (!g_visible) {
        return;
    }
    DrawStatic();
    DrawProgress();
}

void Finish() {
    if (!g_visible) {
        return;
    }
    Advance(100, "Interface graphique");
}

bool IsVisible() {
    return g_visible;
}

} /* namespace kernel::gfx::Splash */
