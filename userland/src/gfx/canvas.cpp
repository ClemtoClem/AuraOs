#include "gfx/canvas.hpp"

#include "gfx/font.hpp"
#include "gfx/font_system.hpp"

namespace aura::gfx {

namespace {

    [[nodiscard]] std::uint64_t Isqrt64(std::uint64_t value) {
        std::uint64_t result = 0;
        std::uint64_t bit = 1ull << 62;
        while (bit > value) {
            bit >>= 2;
        }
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

    /// Division par 255 exacte pour 0..65025, sans division materielle.
    [[nodiscard]] constexpr std::uint32_t Div255(std::uint32_t value) {
        return (value + 1u + (value >> 8)) >> 8;
    }

    /// Melange un mot XRGB avec une source pre-multipliee.
    [[nodiscard]] constexpr std::uint32_t BlendWord(std::uint32_t destination,
                                                    std::uint32_t red,
                                                    std::uint32_t green,
                                                    std::uint32_t blue,
                                                    std::uint32_t inverse) {
        const std::uint32_t r = Div255(((destination >> 16) & 0xFFu) * inverse) + red;
        const std::uint32_t g = Div255(((destination >> 8) & 0xFFu) * inverse) + green;
        const std::uint32_t b = Div255((destination & 0xFFu) * inverse) + blue;
        return (r << 16) | (g << 8) | b;
    }

    /// Une ligne d'un rectangle arrondi : pixels pleins [x0, x1) et, si
    /// `coverage` < 256, un pixel de bord partiel de chaque cote.
    struct RowSpan {
        std::int32_t x0 = 0;
        std::int32_t x1 = 0;
        std::uint32_t coverage = 256;
    };

    [[nodiscard]] RowSpan RoundedRow(Rect<std::int32_t> rect, std::int32_t radius,
                                     std::int32_t row) {
        RowSpan span{rect.x, rect.Right(), 256};
        std::int32_t doubled = -1;
        if (row < radius) {
            doubled = 2 * radius - 2 * row - 1;
        } else if (row >= rect.height - radius) {
            doubled = 2 * row - 2 * (rect.height - radius) + 1;
        }
        if (doubled < 0) {
            return span;
        }
        // Distance au centre du coin en demi-pixels, racine en 8.8 : le bord
        // du cercle tombe a `inset` pixels du bord du rectangle.
        const std::int64_t r2 = static_cast<std::int64_t>(2 * radius) * (2 * radius);
        const std::int64_t d2 = static_cast<std::int64_t>(doubled) * doubled;
        const std::uint64_t inside = r2 > d2 ? static_cast<std::uint64_t>(r2 - d2) : 0u;
        const std::int32_t root = static_cast<std::int32_t>(Isqrt64(inside << 16));
        const std::int32_t inset = radius * 256 - root / 2;
        const std::int32_t full = inset >> 8;
        const std::int32_t fraction = inset & 0xFF;
        span.x0 = rect.x + full + (fraction != 0 ? 1 : 0);
        span.x1 = rect.Right() - full - (fraction != 0 ? 1 : 0);
        span.coverage = fraction != 0 ? static_cast<std::uint32_t>(256 - fraction) : 256u;
        return span;
    }

    [[nodiscard]] std::uint8_t BlendChannel(std::uint8_t destination,
                                            std::uint8_t source,
                                            std::uint8_t alpha) {
        const std::uint32_t inverse = 255u - alpha;
        return static_cast<std::uint8_t>(
            (static_cast<std::uint32_t>(source) * alpha +
             static_cast<std::uint32_t>(destination) * inverse) /
            255u);
    }

} /* namespace */

Canvas::Canvas(std::uint32_t* pixels, std::int32_t width, std::int32_t height,
               std::int32_t stride_pixels)
    : m_pixels(pixels), m_width(width), m_height(height), m_stride(stride_pixels) {
    if (m_stride < m_width) {
        m_stride = m_width;
    }
    m_clip = Rect<std::int32_t>{0, 0, m_width, m_height};
    m_viewport = m_clip;
}

void Canvas::SetSize(std::int32_t width, std::int32_t height) {
    if (width <= 0 || height <= 0 || m_pixels == nullptr) {
        return;
    }
    m_width = width;
    m_height = height;
    m_stride = width;
    m_clip = Rect<std::int32_t>{0, 0, m_width, m_height};
    m_viewport = m_clip;
    m_viewport_set = false;
    m_clip_depth = 0;
}

void Canvas::Clear(Color color) {
    if (m_pixels == nullptr) {
        return;
    }
    const std::uint32_t value = color.Xrgb();
    for (std::int32_t y = 0; y < m_height; ++y) {
        std::uint32_t* row = m_pixels + static_cast<std::size_t>(y) *
                                            static_cast<std::size_t>(m_stride);
        for (std::int32_t x = 0; x < m_width; ++x) {
            row[x] = value;
        }
    }
}

Rect<std::int32_t> Canvas::TargetRect() const {
    return m_viewport_set ? Rect<std::int32_t>{0, 0, m_viewport.width, m_viewport.height}
                          : Rect<std::int32_t>{0, 0, m_width, m_height};
}

Rect<std::int32_t> Canvas::EffectiveRect(Rect<std::int32_t> rect) const {
    // Le clip est exprime dans l'espace du canevas ; le ramener dans celui du
    // viewport permet de borner chaque primitive *avant* sa boucle, au lieu de
    // tester chaque pixel. Recomposer une petite zone devient alors peu couteux.
    const Rect<std::int32_t> target = Rect<std::int32_t>::Intersection(rect, TargetRect());
    if (target.Empty()) {
        return target;
    }
    const std::int32_t origin_x = m_viewport_set ? m_viewport.x : 0;
    const std::int32_t origin_y = m_viewport_set ? m_viewport.y : 0;
    return Rect<std::int32_t>::Intersection(target, m_clip.Offset(-origin_x, -origin_y));
}

Rect<std::int32_t> Canvas::CanvasRect(Rect<std::int32_t> rect) const {
    const Rect<std::int32_t> visible = EffectiveRect(rect);
    if (visible.Empty() || !m_viewport_set) {
        return visible;
    }
    return visible.Offset(m_viewport.x, m_viewport.y);
}

bool Canvas::OpaqueWrite(Color color) const {
    return m_blend_mode == BlendMode::None ||
           (m_blend_mode == BlendMode::Blend && color.alpha == 255 && m_draw_alpha == 255);
}

void Canvas::FillSpan(std::int32_t y, std::int32_t x0, std::int32_t x1, Color color) {
    if (m_pixels == nullptr || x0 >= x1) {
        return;
    }
    std::uint32_t* row = m_pixels + static_cast<std::size_t>(y) *
                                        static_cast<std::size_t>(m_stride);
    if (OpaqueWrite(color)) {
        const std::uint32_t value = color.Xrgb();
        for (std::int32_t x = x0; x < x1; ++x) {
            row[x] = value;
        }
        return;
    }
    if (m_blend_mode == BlendMode::Blend) {
        const std::uint32_t alpha = Div255(static_cast<std::uint32_t>(color.alpha) * m_draw_alpha);
        if (alpha == 0) {
            return;
        }
        const std::uint32_t inverse = 255u - alpha;
        const std::uint32_t red = Div255(static_cast<std::uint32_t>(color.red) * alpha);
        const std::uint32_t green = Div255(static_cast<std::uint32_t>(color.green) * alpha);
        const std::uint32_t blue = Div255(static_cast<std::uint32_t>(color.blue) * alpha);
        for (std::int32_t x = x0; x < x1; ++x) {
            row[x] = BlendWord(row[x], red, green, blue, inverse);
        }
        return;
    }
    // Modes Add et Mod : rares, le chemin general suffit.
    const std::int32_t origin_x = m_viewport_set ? m_viewport.x : 0;
    const std::int32_t origin_y = m_viewport_set ? m_viewport.y : 0;
    for (std::int32_t x = x0; x < x1; ++x) {
        WritePixel(x - origin_x, y - origin_y, color, m_blend_mode);
    }
}

void Canvas::SetClipRect(Rect<std::int32_t> clip) {
    m_clip = Rect<std::int32_t>::Intersection(
        clip, Rect<std::int32_t>{0, 0, m_width, m_height});
    if (m_clip.Empty()) m_clip = Rect<std::int32_t>{0, 0, m_width, m_height};
}

void Canvas::ClearClipRect() {
    m_clip = Rect<std::int32_t>{0, 0, m_width, m_height};
    m_clip_depth = 0;
}

void Canvas::PushClip(Rect<std::int32_t> clip) {
    if (m_clip_depth < MAX_CLIP_STACK) {
        m_clip_stack[m_clip_depth++] = m_clip;
    }
    m_clip = Rect<std::int32_t>::Intersection(m_clip, clip);
}

void Canvas::PopClip() {
    if (m_clip_depth != 0) {
        m_clip = m_clip_stack[--m_clip_depth];
    }
}

void Canvas::SetViewport(Rect<std::int32_t> viewport) {
    const Rect<std::int32_t> bounded = Rect<std::int32_t>::Intersection(
        viewport, Rect<std::int32_t>{0, 0, m_width, m_height});
    if (bounded.Empty()) {
        ClearViewport();
        return;
    }
    m_viewport = bounded;
    m_viewport_set = true;
}

void Canvas::ClearViewport() {
    m_viewport = Rect<std::int32_t>{0, 0, m_width, m_height};
    m_viewport_set = false;
}

void Canvas::WritePixel(std::int32_t x, std::int32_t y, Color color,
                        BlendMode mode) {
    if (m_pixels == nullptr) return;
    const std::int32_t target_x = x + (m_viewport_set ? m_viewport.x : 0);
    const std::int32_t target_y = y + (m_viewport_set ? m_viewport.y : 0);
    if (target_x < 0 || target_y < 0 || target_x >= m_width ||
        target_y >= m_height) {
        return;
    }
    if (target_x < m_clip.x || target_x >= m_clip.Right() ||
        target_y < m_clip.y || target_y >= m_clip.Bottom()) {
        return;
    }
    if (m_viewport_set &&
        (target_x < m_viewport.x || target_x >= m_viewport.Right() ||
         target_y < m_viewport.y || target_y >= m_viewport.Bottom())) {
        return;
    }
    auto& destination = m_pixels[static_cast<std::size_t>(target_y) *
                                     static_cast<std::size_t>(m_stride) +
                                 static_cast<std::size_t>(target_x)];
    std::uint32_t alpha = color.alpha;
    alpha = (alpha * static_cast<std::uint32_t>(m_draw_alpha)) / 255u;
    if (mode == BlendMode::None ||
        (mode == BlendMode::Blend && alpha == 255u)) {
        // Opaque : le resultat du melange est la source elle-meme.
        destination = color.Xrgb();
        return;
    }
    if (mode == BlendMode::Mod) {
        const Color under = Color::Rgb(destination);
        destination = Color{static_cast<std::uint8_t>(
                                (static_cast<std::uint32_t>(under.red) * color.red) / 255u),
                            static_cast<std::uint8_t>(
                                (static_cast<std::uint32_t>(under.green) * color.green) / 255u),
                            static_cast<std::uint8_t>(
                                (static_cast<std::uint32_t>(under.blue) * color.blue) / 255u),
                            255}
                          .Xrgb();
        return;
    }
    if (alpha == 0) return;
    const Color under = Color::Rgb(destination);
    if (mode == BlendMode::Add) {
        const auto add = [alpha](std::uint8_t destination_channel,
                                 std::uint8_t source_channel) {
            const std::uint32_t value =
                static_cast<std::uint32_t>(destination_channel) +
                (static_cast<std::uint32_t>(source_channel) * alpha) / 255u;
            return static_cast<std::uint8_t>(value > 255u ? 255u : value);
        };
        destination = Color{add(under.red, color.red), add(under.green, color.green),
                            add(under.blue, color.blue), 255}
                          .Xrgb();
        return;
    }
    if (alpha == 255) {
        destination = color.Xrgb();
        return;
    }
    destination = Color{BlendChannel(under.red, color.red,
                                     static_cast<std::uint8_t>(alpha)),
                        BlendChannel(under.green, color.green,
                                     static_cast<std::uint8_t>(alpha)),
                        BlendChannel(under.blue, color.blue,
                                     static_cast<std::uint8_t>(alpha)),
                        255}
                      .Xrgb();
}

void Canvas::SetPixel(std::int32_t x, std::int32_t y, Color color) {
    WritePixel(x, y, color, m_blend_mode);
}

void Canvas::BlendPixel(std::int32_t x, std::int32_t y, Color color) {
    WritePixel(x, y, color, m_blend_mode);
}

Color Canvas::Pixel(std::int32_t x, std::int32_t y) const {
    const std::int32_t target_x = x + (m_viewport_set ? m_viewport.x : 0);
    const std::int32_t target_y = y + (m_viewport_set ? m_viewport.y : 0);
    if (m_pixels == nullptr || target_x < 0 || target_y < 0 ||
        target_x >= m_width || target_y >= m_height) {
        return Color{};
    }
    return Color::Rgb(m_pixels[static_cast<std::size_t>(target_y) *
                                   static_cast<std::size_t>(m_stride) +
                               static_cast<std::size_t>(target_x)]);
}

void Canvas::FillRect(Rect<std::int32_t> rect, Color color) {
    const Rect<std::int32_t> target = CanvasRect(rect);
    for (std::int32_t y = target.y; y < target.Bottom(); ++y) {
        FillSpan(y, target.x, target.Right(), color);
    }
}

void Canvas::FillRectBlend(Rect<std::int32_t> rect, Color color) {
    FillRect(rect, color);
}

void Canvas::FillGradient(Rect<std::int32_t> rect, Color top, Color bottom) {
    const Rect<std::int32_t> target = CanvasRect(rect);
    if (target.Empty() || rect.height <= 0) {
        return;
    }
    const std::int32_t origin_y = m_viewport_set ? m_viewport.y : 0;
    for (std::int32_t y = target.y; y < target.Bottom(); ++y) {
        const std::int32_t row = y - origin_y - rect.y;
        const auto amount = static_cast<std::uint8_t>(
            (static_cast<std::uint32_t>(row) * 255u) /
            static_cast<std::uint32_t>(rect.height > 1 ? rect.height - 1 : 1));
        Color color = top.Mix(bottom, amount);
        color.alpha = static_cast<std::uint8_t>(
            (static_cast<std::uint32_t>(top.alpha) * (255u - amount) +
             static_cast<std::uint32_t>(bottom.alpha) * amount) / 255u);
        FillSpan(y, target.x, target.Right(), color);
    }
}

void Canvas::DrawRect(Rect<std::int32_t> rect, Color color, std::int32_t thickness) {
    if (thickness <= 0) {
        return;
    }
    FillRect(Rect<std::int32_t>{rect.x, rect.y, rect.width, thickness}, color);
    FillRect(Rect<std::int32_t>{rect.x, rect.Bottom() - thickness, rect.width, thickness}, color);
    FillRect(Rect<std::int32_t>{rect.x, rect.y + thickness, thickness, rect.height - 2 * thickness},
             color);
    FillRect(Rect<std::int32_t>{rect.Right() - thickness, rect.y + thickness, thickness,
                  rect.height - 2 * thickness},
             color);
}

void Canvas::FillRoundedRect(Rect<std::int32_t> rect, std::int32_t radius, Color color) {
    FillRoundedRect(rect, radius, color, color);
}

void Canvas::FillCircle(Point<std::int32_t> center, std::int32_t radius, Color color) {
    FillRoundedRect(Rect<std::int32_t>{center.x - radius, center.y - radius, radius * 2,
                                       radius * 2},
                    radius, color);
}

void Canvas::DrawCircle(Point<std::int32_t> center, std::int32_t radius, Color color,
                        std::int32_t thickness) {
    DrawRoundedRect(Rect<std::int32_t>{center.x - radius, center.y - radius, radius * 2,
                                       radius * 2},
                    radius, color, thickness);
}

void Canvas::DrawArc(Point<std::int32_t> center, std::int32_t radius, std::int32_t start,
                     std::int32_t end, Color color, std::int32_t thickness) {
    if (radius <= 0 || end <= start) {
        return;
    }
    // Cosinus et sinus approches par paraboles (periode 1024) : largement
    // assez precis pour une icone, sans table ni flottant.
    const auto sine = [](std::int32_t phase) {
        const std::int32_t t = phase & 1023;
        const std::int32_t u = t & 511;
        const std::int32_t value = (u * (512 - u)) >> 8;
        return t < 512 ? value : -value;
    };
    const std::int32_t steps = radius * 4 + 8;
    const std::int32_t half = thickness / 2;
    for (std::int32_t step = 0; step <= steps; ++step) {
        const std::int32_t angle = start + ((end - start) * step) / steps;
        const std::int32_t x = center.x + (sine(angle + 256) * radius) / 256;
        const std::int32_t y = center.y + (sine(angle) * radius) / 256;
        FillRect(Rect<std::int32_t>{x - half, y - half, thickness, thickness}, color);
    }
}

void Canvas::FillRoundedRect(Rect<std::int32_t> rect, std::int32_t radius, Color top,
                             Color bottom) {
    const Color color = top;
    const bool gradient = !(top == bottom);
    if (rect.Empty()) {
        return;
    }
    const std::int32_t limit = (rect.width < rect.height ? rect.width : rect.height) / 2;
    if (radius > limit) {
        radius = limit;
    }
    if (radius <= 0 && !gradient) {
        FillRect(rect, color);
        return;
    }
    if (radius < 0) radius = 0;
    const Rect<std::int32_t> visible = CanvasRect(rect);
    if (visible.Empty()) {
        return;
    }
    const std::int32_t origin_x = m_viewport_set ? m_viewport.x : 0;
    const std::int32_t origin_y = m_viewport_set ? m_viewport.y : 0;
    const Rect<std::int32_t> shape = rect.Offset(origin_x, origin_y);
    for (std::int32_t y = visible.y; y < visible.Bottom(); ++y) {
        Color row_color = color;
        if (gradient) {
            const auto amount = static_cast<std::uint8_t>(
                (static_cast<std::uint32_t>(y - shape.y) * 255u) /
                static_cast<std::uint32_t>(shape.height > 1 ? shape.height - 1 : 1));
            row_color = top.Mix(bottom, amount);
            row_color.alpha = top.alpha;
        }
        const RowSpan span = radius > 0 ? RoundedRow(shape, radius, y - shape.y)
                                        : RowSpan{shape.x, shape.Right(), 256};
        const std::int32_t left = span.x0 > visible.x ? span.x0 : visible.x;
        const std::int32_t right = span.x1 < visible.Right() ? span.x1 : visible.Right();
        FillSpan(y, left, right, row_color);
        if (span.coverage < 256) {
            Color edge = row_color;
            edge.alpha = static_cast<std::uint8_t>((row_color.alpha * span.coverage) >> 8);
            if (span.x0 - 1 >= visible.x && span.x0 - 1 < visible.Right()) {
                FillSpan(y, span.x0 - 1, span.x0, edge);
            }
            if (span.x1 >= visible.x && span.x1 < visible.Right() && span.x1 >= span.x0) {
                FillSpan(y, span.x1, span.x1 + 1, edge);
            }
        }
    }
}

void Canvas::DrawRoundedRect(Rect<std::int32_t> rect, std::int32_t radius, Color color,
                             std::int32_t thickness) {
    if (thickness <= 0 || rect.Empty()) {
        return;
    }
    const std::int32_t limit = (rect.width < rect.height ? rect.width : rect.height) / 2;
    if (radius > limit) {
        radius = limit;
    }
    if (radius <= 0) {
        DrawRect(rect, color, thickness);
        return;
    }
    const Rect<std::int32_t> visible = CanvasRect(rect);
    if (visible.Empty()) {
        return;
    }
    const std::int32_t origin_x = m_viewport_set ? m_viewport.x : 0;
    const std::int32_t origin_y = m_viewport_set ? m_viewport.y : 0;
    const Rect<std::int32_t> outer = rect.Offset(origin_x, origin_y);
    const Rect<std::int32_t> inner = outer.Inset(thickness);
    const std::int32_t inner_radius = radius > thickness ? radius - thickness : 0;

    const auto span_fill = [&](std::int32_t y, std::int32_t x0, std::int32_t x1, Color tint) {
        if (x0 < visible.x) x0 = visible.x;
        if (x1 > visible.Right()) x1 = visible.Right();
        FillSpan(y, x0, x1, tint);
    };
    const auto with_coverage = [color](std::uint32_t coverage) {
        Color tint = color;
        tint.alpha = static_cast<std::uint8_t>((color.alpha * coverage) >> 8);
        return tint;
    };

    for (std::int32_t y = visible.y; y < visible.Bottom(); ++y) {
        const RowSpan out = RoundedRow(outer, radius, y - outer.y);
        if (out.coverage < 256) {
            span_fill(y, out.x0 - 1, out.x0, with_coverage(out.coverage));
            span_fill(y, out.x1, out.x1 + 1, with_coverage(out.coverage));
        }
        if (inner.Empty() || y < inner.y || y >= inner.Bottom()) {
            span_fill(y, out.x0, out.x1, color);
            continue;
        }
        const RowSpan hole = inner_radius > 0 ? RoundedRow(inner, inner_radius, y - inner.y)
                                              : RowSpan{inner.x, inner.Right(), 256};
        const std::int32_t hole_left = hole.coverage < 256 ? hole.x0 - 1 : hole.x0;
        const std::int32_t hole_right = hole.coverage < 256 ? hole.x1 + 1 : hole.x1;
        span_fill(y, out.x0, hole_left, color);
        span_fill(y, hole_right, out.x1, color);
        if (hole.coverage < 256) {
            const std::uint32_t ring = 256u - hole.coverage;
            span_fill(y, hole.x0 - 1, hole.x0, with_coverage(ring));
            span_fill(y, hole.x1, hole.x1 + 1, with_coverage(ring));
        }
    }
}

void Canvas::DrawShadow(Rect<std::int32_t> rect, std::int32_t radius, std::int32_t blur,
                        std::int32_t offset_y, Color color) {
    if (rect.Empty() || blur <= 0 || color.alpha == 0) {
        return;
    }
    const Rect<std::int32_t> shape = rect.Offset(0, offset_y);
    const Rect<std::int32_t> visible = CanvasRect(shape.Expand(blur));
    if (visible.Empty()) {
        return;
    }
    const std::int32_t origin_x = m_viewport_set ? m_viewport.x : 0;
    const std::int32_t origin_y = m_viewport_set ? m_viewport.y : 0;
    const Rect<std::int32_t> body = shape.Offset(origin_x, origin_y);
    const Rect<std::int32_t> occluder = rect.Offset(origin_x, origin_y);
    const std::int32_t limit = (rect.width < rect.height ? rect.width : rect.height) / 2;
    if (radius > limit) radius = limit;
    if (radius < 0) radius = 0;
    const std::int32_t blur16 = blur * 16;

    for (std::int32_t y = visible.y; y < visible.Bottom(); ++y) {
        // La forme recouvre le centre de l'ombre : on saute directement les
        // colonnes que la fenetre masquera, seule la couronne est calculee.
        const bool occluded_row = y >= occluder.y + radius && y < occluder.Bottom() - radius;
        for (std::int32_t x = visible.x; x < visible.Right(); ++x) {
            if (occluded_row && x >= occluder.x && x < occluder.Right()) {
                x = occluder.Right() - 1;
                continue;
            }
            const std::int32_t cx = x < body.x + radius ? body.x + radius
                                   : (x > body.Right() - 1 - radius ? body.Right() - 1 - radius : x);
            const std::int32_t cy = y < body.y + radius ? body.y + radius
                                   : (y > body.Bottom() - 1 - radius ? body.Bottom() - 1 - radius : y);
            const std::int32_t dx = x - cx;
            const std::int32_t dy = y - cy;
            const auto squared = static_cast<std::uint64_t>(dx * dx + dy * dy);
            std::int32_t distance =
                static_cast<std::int32_t>(Isqrt64(squared << 8)) - radius * 16;
            if (distance < 0) distance = 0;
            if (distance >= blur16) continue;
            const std::uint32_t fade = static_cast<std::uint32_t>(blur16 - distance);
            const std::uint32_t alpha = (static_cast<std::uint32_t>(color.alpha) * fade * fade) /
                                        static_cast<std::uint32_t>(blur16 * blur16);
            if (alpha == 0) continue;
            Color tint = color;
            tint.alpha = static_cast<std::uint8_t>(alpha);
            FillSpan(y, x, x + 1, tint);
        }
    }
}

void Canvas::DrawLine(Point<std::int32_t> from, Point<std::int32_t> to, Color color, std::int32_t thickness) {
    std::int32_t x = from.x;
    std::int32_t y = from.y;
    const std::int32_t dx = to.x > x ? to.x - x : x - to.x;
    const std::int32_t dy = to.y > y ? to.y - y : y - to.y;
    const std::int32_t sx = x < to.x ? 1 : -1;
    const std::int32_t sy = y < to.y ? 1 : -1;
    std::int32_t error = dx - dy;

    for (;;) {
        FillRect(Rect<std::int32_t>{x - thickness / 2, y - thickness / 2, thickness, thickness},
                 color);
        if (x == to.x && y == to.y) {
            break;
        }
        const std::int32_t twice = 2 * error;
        if (twice > -dy) {
            error -= dy;
            x += sx;
        }
        if (twice < dx) {
            error += dx;
            y += sy;
        }
    }
}

std::uint32_t DecodeUtf8(aura::kernel::lib::StringView text, std::size_t& index) {
    if (index >= text.Size()) {
        return 0;
    }
    const auto first = static_cast<std::uint8_t>(text[index]);
    if (first < 0x80) {
        ++index;
        return first;
    }

    std::size_t length = 0;
    std::uint32_t codepoint = 0;
    if ((first & 0xE0) == 0xC0) {
        length = 2;
        codepoint = first & 0x1F;
    } else if ((first & 0xF0) == 0xE0) {
        length = 3;
        codepoint = first & 0x0F;
    } else if ((first & 0xF8) == 0xF0) {
        length = 4;
        codepoint = first & 0x07;
    } else {
        ++index;
        return '?';
    }
    if (index + length > text.Size()) {
        ++index;
        return '?';
    }
    for (std::size_t part = 1; part < length; ++part) {
        const auto byte = static_cast<std::uint8_t>(text[index + part]);
        if ((byte & 0xC0) != 0x80) {
            ++index;
            return '?';
        }
        codepoint = (codepoint << 6) | (byte & 0x3F);
    }
    index += length;
    return codepoint;
}

namespace {

    /// Avance d'un caractère, police de secours comprise. En rôle monospace,
    /// toutes les cellules ont la largeur de « M » : la grille du terminal
    /// reste alignée même avec une police proportionnelle.
    [[nodiscard]] std::int32_t CharAdvance(Font& font, std::int32_t size, std::uint32_t codepoint,
                                           bool grid) {
        if (grid) {
            return font.Advance('M', size);
        }
        if (codepoint == '\t') {
            codepoint = ' ';
        }
        if (!font.IsBitmap() && codepoint > ' ' && !font.HasGlyph(codepoint) &&
            Font::Builtin().HasGlyph(codepoint)) {
            return Font::Builtin().Advance(codepoint, size);
        }
        return font.Advance(codepoint, size);
    }

} /* namespace */

void Canvas::DrawBitmapGlyph(const BitmapGlyph& glyph, std::int32_t x, std::int32_t y, Color color) {
    const std::int32_t scale = glyph.scale < 1 ? 1 : glyph.scale;
    const Rect<std::int32_t> visible =
        CanvasRect(Rect<std::int32_t>{x, y, glyph.width * scale, glyph.height * scale});
    if (visible.Empty()) {
        return;
    }
    const std::int32_t left = x + (m_viewport_set ? m_viewport.x : 0);
    const std::int32_t top = y + (m_viewport_set ? m_viewport.y : 0);
    // Les colonnes allumees consecutives forment un seul segment : un glyphe
    // coute quelques ecritures de ligne au lieu d'un appel par pixel.
    for (std::int32_t py = visible.y; py < visible.Bottom(); ++py) {
        const std::uint32_t bits = glyph.Row((py - top) / scale);
        if (bits == 0) {
            continue;
        }
        std::int32_t column = 0;
        while (column < glyph.width) {
            if ((bits & (0x80000000u >> column)) == 0) {
                ++column;
                continue;
            }
            std::int32_t end = column + 1;
            while (end < glyph.width && (bits & (0x80000000u >> end)) != 0) {
                ++end;
            }
            std::int32_t x0 = left + column * scale;
            std::int32_t x1 = left + end * scale;
            if (x0 < visible.x) x0 = visible.x;
            if (x1 > visible.Right()) x1 = visible.Right();
            FillSpan(py, x0, x1, color);
            column = end;
        }
    }
}

void Canvas::DrawCoverageGlyph(const GlyphImage& image, std::int32_t x, std::int32_t y, Color color) {
    if (image.coverage == nullptr || image.width <= 0 || image.height <= 0) {
        return;
    }
    const Rect<std::int32_t> visible = CanvasRect(
        Rect<std::int32_t>{x + image.left, y + image.top, image.width, image.height});
    if (visible.Empty()) {
        return;
    }
    const std::int32_t left = x + image.left + (m_viewport_set ? m_viewport.x : 0);
    const std::int32_t top = y + image.top + (m_viewport_set ? m_viewport.y : 0);
    for (std::int32_t py = visible.y; py < visible.Bottom(); ++py) {
        const std::uint8_t* row =
            image.coverage + static_cast<std::size_t>(py - top) * static_cast<std::size_t>(image.width);
        std::int32_t px = visible.x;
        while (px < visible.Right()) {
            const std::uint8_t coverage = row[px - left];
            if (coverage == 0) {
                ++px;
                continue;
            }
            if (coverage == 255) {
                // Les pixels pleins consecutifs sont ecrits d'un seul segment.
                std::int32_t end = px + 1;
                while (end < visible.Right() && row[end - left] == 255) {
                    ++end;
                }
                FillSpan(py, px, end, color);
                px = end;
                continue;
            }
            const auto alpha = static_cast<std::uint8_t>(
                Div255(static_cast<std::uint32_t>(color.alpha) * coverage));
            if (m_blend_mode == BlendMode::None) {
                // Sans melange, la couverture partielle n'a pas de sens : on
                // garde le dessin net plutot que d'ecrire des halos opaques.
                if (coverage >= 128) FillSpan(py, px, px + 1, color);
            } else {
                FillSpan(py, px, px + 1, color.WithAlpha(alpha));
            }
            ++px;
        }
    }
}

std::int32_t Canvas::DrawCodepoint(Font& font, std::int32_t size, std::int32_t x, std::int32_t y,
                                   std::uint32_t codepoint, Color color, bool grid) {
    const std::int32_t advance = CharAdvance(font, size, codepoint, grid);
    if (codepoint <= ' ') {
        return advance;  // espace, tabulation, controles : rien a dessiner
    }
    Font* source = &font;
    if (!font.IsBitmap() && !font.HasGlyph(codepoint) && Font::Builtin().HasGlyph(codepoint)) {
        source = &Font::Builtin();  // symbole absent de la police : Terminus
    }
    if (source->IsBitmap()) {
        BitmapGlyph glyph;
        if (source->Bitmap(codepoint, size, glyph)) {
            DrawBitmapGlyph(glyph, x, y, color);
        }
    } else {
        GlyphImage image;
        if (source->Render(codepoint, size, image)) {
            DrawCoverageGlyph(image, x, y, color);
        }
    }
    return advance;
}

void Canvas::DrawText(std::int32_t x, std::int32_t y, aura::kernel::lib::StringView text,
                      Color color, std::int32_t scale) {
    const FontLease lease(m_font_role);
    Font& font = lease.Get();
    const std::int32_t size = lease.Size(scale);
    const std::int32_t line = font.LineHeight(size);
    const bool grid = m_font_role == FontRole::Monospace;
    std::size_t index = 0;
    std::int32_t cursor = x;
    while (index < text.Size()) {
        const std::uint32_t codepoint = DecodeUtf8(text, index);
        if (codepoint == '\n') {
            cursor = x;
            y += line;
            continue;
        }
        if (codepoint == '\r') {
            continue;
        }
        cursor += DrawCodepoint(font, size, cursor, y, codepoint, color, grid);
    }
}

void Canvas::DrawTextClipped(Rect<std::int32_t> clip, std::int32_t x, std::int32_t y,
                             aura::kernel::lib::StringView text, Color color,
                             std::int32_t scale) {
    const FontLease lease(m_font_role);
    Font& font = lease.Get();
    const std::int32_t size = lease.Size(scale);
    const std::int32_t line = font.LineHeight(size);
    const bool grid = m_font_role == FontRole::Monospace;
    // Les glyphes sont rognes au rectangle plutot que les lignes ecartees :
    // une police plus haute que la boite prevue reste lisible, au lieu de
    // laisser un libelle vide.
    PushClip(clip);
    std::size_t index = 0;
    std::int32_t cursor = x;
    while (index < text.Size()) {
        const std::uint32_t codepoint = DecodeUtf8(text, index);
        if (codepoint == '\n') {
            cursor = x;
            y += line;
            continue;
        }
        if (codepoint == '\r') {
            continue;
        }
        const std::int32_t advance = CharAdvance(font, size, codepoint, grid);
        const Rect<std::int32_t> cell{cursor, y, advance, line};
        if (cell.Intersects(clip)) {
            (void)DrawCodepoint(font, size, cursor, y, codepoint, color, grid);
        }
        cursor += advance;
    }
    PopClip();
}

std::int32_t Canvas::TextWidth(aura::kernel::lib::StringView text, std::int32_t scale) {
    return TextWidth(text, scale, FontRole::Interface);
}

std::int32_t Canvas::TextWidth(aura::kernel::lib::StringView text, std::int32_t scale,
                               FontRole role) {
    const FontLease lease(role);
    Font& font = lease.Get();
    const std::int32_t size = lease.Size(scale);
    const bool grid = role == FontRole::Monospace;
    std::size_t index = 0;
    std::int32_t width = 0;
    while (index < text.Size()) {
        const std::uint32_t codepoint = DecodeUtf8(text, index);
        if (codepoint != '\n' && codepoint != '\r') {
            width += CharAdvance(font, size, codepoint, grid);
        }
    }
    return width;
}

std::int32_t Canvas::LineHeight(std::int32_t scale, FontRole role) {
    const FontLease lease(role);
    return lease.Get().LineHeight(lease.Size(scale));
}

std::int32_t Canvas::CharWidth(std::int32_t scale, FontRole role) {
    const FontLease lease(role);
    return lease.Get().Advance('M', lease.Size(scale));
}

std::uint64_t Canvas::Checksum() const {
    if (m_pixels == nullptr) {
        return 0;
    }
    std::uint64_t hash = 1469598103934665603ull;
    const std::size_t count = static_cast<std::size_t>(m_stride) *
                              static_cast<std::size_t>(m_height);
    for (std::size_t index = 0; index < count; ++index) {
        const auto word = static_cast<std::uint32_t>(m_pixels[index]);
        hash ^= static_cast<std::uint64_t>(word);
        hash *= 1099511628211ull;
    }
    return hash;
}

void Canvas::Blit(const Canvas& source, Point<std::int32_t> destination, std::uint8_t opacity) {
    if (!source.IsValid()) {
        return;
    }
    for (std::int32_t y = 0; y < source.Height(); ++y) {
        for (std::int32_t x = 0; x < source.Width(); ++x) {
            Color color = source.Pixel(x, y);
            color.alpha = static_cast<std::uint8_t>(
                (static_cast<std::uint32_t>(color.alpha) * opacity) / 255u);
            BlendPixel(destination.x + x, destination.y + y, color);
        }
    }
}

void Canvas::DrawPixels(const std::uint32_t* pixels, std::int32_t width,
                        std::int32_t height, Rect<std::int32_t> destination,
                        std::int32_t source_stride, ScaleMode scale) {
    if (pixels == nullptr || width <= 0 || height <= 0 || destination.Empty()) {
        return;
    }
    if (source_stride <= 0) source_stride = width;
    const Rect<std::int32_t> clipped = EffectiveRect(destination);
    if (clipped.Empty()) {
        return;
    }
    if (scale == ScaleMode::Nearest && m_draw_alpha == 255 &&
        (m_blend_mode == BlendMode::None || m_blend_mode == BlendMode::Blend)) {
        // Chemin du compositeur : chaque fenetre passe ici a chaque image.
        // Une copie de ligne a l'echelle 1, un pas entier (DDA) sinon ; ni
        // division ni test de clip par pixel.
        const std::int32_t origin_x = m_viewport_set ? m_viewport.x : 0;
        const std::int32_t origin_y = m_viewport_set ? m_viewport.y : 0;
        const std::int32_t first_column = clipped.x - destination.x;
        const std::int64_t start = static_cast<std::int64_t>(first_column) * width;
        const auto start_x = static_cast<std::int32_t>(start / destination.width);
        const auto start_remainder = static_cast<std::int32_t>(start % destination.width);
        for (std::int32_t y = clipped.y; y < clipped.Bottom(); ++y) {
            const std::int32_t source_y = static_cast<std::int32_t>(
                (static_cast<std::int64_t>(y - destination.y) * height) / destination.height);
            const std::uint32_t* source = pixels + static_cast<std::size_t>(source_y) *
                                                       static_cast<std::size_t>(source_stride);
            std::uint32_t* out = m_pixels +
                                 static_cast<std::size_t>(y + origin_y) *
                                     static_cast<std::size_t>(m_stride) +
                                 static_cast<std::size_t>(clipped.x + origin_x);
            if (width == destination.width) {
                const std::uint32_t* in = source + first_column;
                for (std::int32_t x = 0; x < clipped.width; ++x) {
                    out[x] = in[x] & 0x00FFFFFFu;
                }
                continue;
            }
            std::int32_t source_x = start_x;
            std::int32_t remainder = start_remainder;
            for (std::int32_t x = 0; x < clipped.width; ++x) {
                out[x] = source[source_x] & 0x00FFFFFFu;
                remainder += width;
                while (remainder >= destination.width) {
                    remainder -= destination.width;
                    ++source_x;
                }
            }
        }
        return;
    }
    for (std::int32_t y = clipped.y; y < clipped.Bottom(); ++y) {
        const std::int32_t source_y =
            ((y - destination.y) * height) / destination.height;
        for (std::int32_t x = clipped.x; x < clipped.Right(); ++x) {
            const std::int32_t source_x =
                ((x - destination.x) * width) / destination.width;
            Color color;
            if (scale == ScaleMode::Linear) {
                const std::int32_t u =
                    (((x - destination.x) * width * 256) / destination.width);
                const std::int32_t v =
                    (((y - destination.y) * height * 256) / destination.height);
                const std::int32_t x0 = u / 256;
                const std::int32_t y0 = v / 256;
                const std::int32_t x1 = x0 + 1 < width ? x0 + 1 : width - 1;
                const std::int32_t y1 = y0 + 1 < height ? y0 + 1 : height - 1;
                const std::uint32_t fx = static_cast<std::uint32_t>(u & 0xFF);
                const std::uint32_t fy = static_cast<std::uint32_t>(v & 0xFF);
                const auto at = [&](std::int32_t sx, std::int32_t sy) {
                    return Color::Rgb(pixels[static_cast<std::size_t>(sy) *
                                                 static_cast<std::size_t>(source_stride) +
                                             static_cast<std::size_t>(sx)]);
                };
                const Color c00 = at(x0, y0);
                const Color c10 = at(x1, y0);
                const Color c01 = at(x0, y1);
                const Color c11 = at(x1, y1);
                const auto mix = [fx, fy](std::uint8_t a, std::uint8_t b,
                                          std::uint8_t c, std::uint8_t d) {
                    const std::uint32_t top =
                        static_cast<std::uint32_t>(a) * (256u - fx) +
                        static_cast<std::uint32_t>(b) * fx;
                    const std::uint32_t bottom =
                        static_cast<std::uint32_t>(c) * (256u - fx) +
                        static_cast<std::uint32_t>(d) * fx;
                    return static_cast<std::uint8_t>(
                        ((top * (256u - fy) + bottom * fy) / 65536u));
                };
                color = Color{mix(c00.red, c10.red, c01.red, c11.red),
                              mix(c00.green, c10.green, c01.green, c11.green),
                              mix(c00.blue, c10.blue, c01.blue, c11.blue), 255};
            } else {
                color = Color::Rgb(
                    pixels[static_cast<std::size_t>(source_y) *
                               static_cast<std::size_t>(source_stride) +
                           static_cast<std::size_t>(source_x)]);
            }
            WritePixel(x, y, color, m_blend_mode);
        }
    }
}

void Canvas::DrawTexture(const Texture& texture,
                         Rect<std::int32_t> destination) {
    DrawTexture(texture,
                Rect<std::int32_t>{0, 0, texture.Width(), texture.Height()},
                destination);
}

void Canvas::DrawTexture(const Texture& texture, Rect<std::int32_t> source,
                         Rect<std::int32_t> destination) {
    const Surface& surface = texture.GetSurface();
    if (!surface.Valid() || source.Empty() || destination.Empty()) {
        return;
    }
    const Rect<std::int32_t> clipped = EffectiveRect(destination);
    if (clipped.Empty()) return;
    const std::int32_t max_x = source.x + source.width;
    const std::int32_t max_y = source.y + source.height;
    for (std::int32_t y = clipped.y; y < clipped.Bottom(); ++y) {
        const std::int32_t sy = source.y +
                                ((y - destination.y) * source.height) /
                                    destination.height;
        if (sy < source.y || sy >= max_y) continue;
        for (std::int32_t x = clipped.x; x < clipped.Right(); ++x) {
            const std::int32_t sx = source.x +
                                    ((x - destination.x) * source.width) /
                                        destination.width;
            if (sx < source.x || sx >= max_x) continue;
            Color color;
            if (texture.GetScaleMode() == ScaleMode::Linear) {
                const std::int32_t u =
                    (((x - destination.x) * source.width * 256) /
                     destination.width) + source.x * 256;
                const std::int32_t v =
                    (((y - destination.y) * source.height * 256) /
                     destination.height) + source.y * 256;
                const std::int32_t x0 = u / 256;
                const std::int32_t y0 = v / 256;
                const std::int32_t x1 = x0 + 1 < max_x ? x0 + 1 : max_x - 1;
                const std::int32_t y1 = y0 + 1 < max_y ? y0 + 1 : max_y - 1;
                const std::uint32_t fx = static_cast<std::uint32_t>(u & 0xFF);
                const std::uint32_t fy = static_cast<std::uint32_t>(v & 0xFF);
                const Color c00 = texture.Sample(x0, y0);
                const Color c10 = texture.Sample(x1, y0);
                const Color c01 = texture.Sample(x0, y1);
                const Color c11 = texture.Sample(x1, y1);
                const auto mix = [fx, fy](std::uint8_t a, std::uint8_t b,
                                          std::uint8_t c, std::uint8_t d) {
                    const std::uint32_t top =
                        static_cast<std::uint32_t>(a) * (256u - fx) +
                        static_cast<std::uint32_t>(b) * fx;
                    const std::uint32_t bottom =
                        static_cast<std::uint32_t>(c) * (256u - fx) +
                        static_cast<std::uint32_t>(d) * fx;
                    return static_cast<std::uint8_t>(
                        ((top * (256u - fy) + bottom * fy) / 65536u));
                };
                color = Color{mix(c00.red, c10.red, c01.red, c11.red),
                              mix(c00.green, c10.green, c01.green, c11.green),
                              mix(c00.blue, c10.blue, c01.blue, c11.blue),
                              mix(c00.alpha, c10.alpha, c01.alpha, c11.alpha)};
            } else {
                color = texture.Sample(sx, sy);
            }
            WritePixel(x, y, color, texture.GetBlendMode());
        }
    }
}

} /* namespace aura::gfx */
