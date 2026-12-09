#include "gfx/canvas.hpp"

#include "gfx/font_cp437.hpp"
#include "gfx/font_unicode.hpp"

namespace aura::gfx {

namespace {

    [[nodiscard]] std::int32_t Isqrt(std::int32_t value) {
        if (value <= 0) {
            return 0;
        }
        std::int32_t result = 0;
        std::int32_t bit = 1 << 30;
        while (bit > value) {
            bit >>= 2;
        }
        std::int32_t remainder = value;
        while (bit != 0) {
            if (remainder >= result + bit) {
                remainder -= result + bit;
                result = (result >> 1) + bit;
            } else {
                result >>= 1;
            }
            bit >>= 2;
        }
        return result;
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
    for (std::int32_t y = 0; y < m_height; ++y) {
        for (std::int32_t x = 0; x < m_width; ++x) {
            m_pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(m_stride) +
                     static_cast<std::size_t>(x)] = color.Xrgb();
        }
    }
}

Rect<std::int32_t> Canvas::TargetRect() const {
    return m_viewport_set ? Rect<std::int32_t>{0, 0, m_viewport.width, m_viewport.height}
                          : Rect<std::int32_t>{0, 0, m_width, m_height};
}

Rect<std::int32_t> Canvas::EffectiveRect(Rect<std::int32_t> rect) const {
    return Rect<std::int32_t>::Intersection(rect, TargetRect());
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
    const Rect<std::int32_t> clipped = EffectiveRect(rect);
    if (clipped.Empty()) {
        return;
    }
    // Cas courant d'un rectangle opaque sans viewport : ecrire la ligne
    // directement evite quatre tests par pixel. Le fond du bureau, les barres
    // et les glyphes passent tous par ici.
    if (!m_viewport_set && m_pixels != nullptr &&
        (m_blend_mode == BlendMode::None ||
         (m_blend_mode == BlendMode::Blend && color.alpha == 255 &&
          m_draw_alpha == 255))) {
        const Rect<std::int32_t> target =
            Rect<std::int32_t>::Intersection(clipped, m_clip);
        if (target.Empty()) {
            return;
        }
        const std::uint32_t value = color.Xrgb();
        for (std::int32_t y = target.y; y < target.Bottom(); ++y) {
            std::uint32_t* row = m_pixels +
                                 static_cast<std::size_t>(y) *
                                     static_cast<std::size_t>(m_stride) +
                                 static_cast<std::size_t>(target.x);
            for (std::int32_t x = 0; x < target.width; ++x) {
                row[x] = value;
            }
        }
        return;
    }
    for (std::int32_t y = clipped.y; y < clipped.Bottom(); ++y) {
        for (std::int32_t x = clipped.x; x < clipped.Right(); ++x) {
            WritePixel(x, y, color, m_blend_mode);
        }
    }
}

void Canvas::FillRectBlend(Rect<std::int32_t> rect, Color color) {
    const Rect<std::int32_t> clipped = EffectiveRect(rect);
    if (clipped.Empty()) {
        return;
    }
    if (!m_viewport_set && m_pixels != nullptr &&
        (m_blend_mode == BlendMode::None ||
         (m_blend_mode == BlendMode::Blend && color.alpha == 255 &&
          m_draw_alpha == 255))) {
        FillRect(rect, color);
        return;
    }
    for (std::int32_t y = clipped.y; y < clipped.Bottom(); ++y) {
        for (std::int32_t x = clipped.x; x < clipped.Right(); ++x) {
            WritePixel(x, y, color, m_blend_mode);
        }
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
    if (rect.Empty()) {
        return;
    }
    const std::int32_t limit = (rect.width < rect.height ? rect.width : rect.height) / 2;
    if (radius <= 0 || radius > limit) {
        radius = limit;
    }
    if (radius <= 0) {
        FillRect(rect, color);
        return;
    }

    for (std::int32_t row = 0; row < rect.height; ++row) {
        std::int32_t inset = 0;
        if (row < radius) {
            const std::int32_t dy = radius - 1 - row;
            inset = radius - Isqrt(radius * radius - dy * dy);
        } else if (row >= rect.height - radius) {
            const std::int32_t dy = row - (rect.height - radius);
            inset = radius - Isqrt(radius * radius - dy * dy);
        }
        FillRect(Rect<std::int32_t>{rect.x + inset, rect.y + row, rect.width - 2 * inset, 1}, color);
    }
}

void Canvas::DrawRoundedRect(Rect<std::int32_t> rect, std::int32_t radius, Color color,
                             std::int32_t thickness) {
    if (thickness <= 0 || rect.Empty()) {
        return;
    }
    const std::int32_t limit = (rect.width < rect.height ? rect.width : rect.height) / 2;
    if (radius <= 0 || radius > limit) {
        radius = limit;
    }
    if (radius <= thickness) {
        DrawRect(rect, color, thickness);
        return;
    }

    for (std::int32_t row = 0; row < rect.height; ++row) {
        std::int32_t inset = 0;
        if (row < radius) {
            const std::int32_t dy = radius - 1 - row;
            inset = radius - Isqrt(radius * radius - dy * dy);
        } else if (row >= rect.height - radius) {
            const std::int32_t dy = row - (rect.height - radius);
            inset = radius - Isqrt(radius * radius - dy * dy);
        }
        if (row < thickness || row >= rect.height - thickness) {
            FillRect(Rect<std::int32_t>{rect.x + inset, rect.y + row, rect.width - 2 * inset, 1},
                     color);
        } else {
            FillRect(Rect<std::int32_t>{rect.x + inset, rect.y + row, thickness, 1}, color);
            FillRect(Rect<std::int32_t>{rect.Right() - inset - thickness, rect.y + row, thickness, 1},
                     color);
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

std::uint32_t DecodeUtf8(core::StringView text, std::size_t& index) {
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

std::uint8_t ToCp437(std::uint32_t codepoint) {
    if (codepoint < 0x80) {
        return static_cast<std::uint8_t>(codepoint);
    }
    const std::uint8_t mapped = UnicodeToGlyph(codepoint);
    if (mapped != 0) {
        return mapped;
    }
    // L'e dans l'o n'existe pas dans la police : deux caracteres le rendent
    // mieux qu'un point d'interrogation. Le glyphe 255 de Terminus le porte
    // heureusement, ce qui rend ce repli rare.
    return static_cast<std::uint8_t>('?');
}

void Canvas::DrawGlyph(std::int32_t x, std::int32_t y, std::uint32_t codepoint,
                       Color color, std::int32_t scale) {
    if (codepoint == '\n' || codepoint == '\r') {
        return;
    }
    if (codepoint == '\t') {
        codepoint = ' ';
    }
    const std::uint8_t glyph = ToCp437(codepoint);
    for (std::uint32_t row = 0; row < kernel::gfx::FONT_HEIGHT; ++row) {
        const std::uint8_t bits = kernel::gfx::FONT_DATA[glyph][row];
        for (std::uint32_t column = 0; column < kernel::gfx::FONT_WIDTH; ++column) {
            if ((bits & (0x80u >> column)) == 0) {
                continue;
            }
            FillRect(Rect<std::int32_t>{x + static_cast<std::int32_t>(column) * scale,
                          y + static_cast<std::int32_t>(row) * scale, scale, scale},
                     color);
        }
    }
}

void Canvas::DrawText(std::int32_t x, std::int32_t y, core::StringView text,
                      Color color, std::int32_t scale) {
    if (scale < 1) {
        scale = 1;
    }
    std::size_t index = 0;
    std::int32_t cursor = x;
    while (index < text.Size()) {
        const std::uint32_t codepoint = DecodeUtf8(text, index);
        if (codepoint == '\n') {
            cursor = x;
            y += static_cast<std::int32_t>(kernel::gfx::FONT_HEIGHT) * scale;
            continue;
        }
        DrawGlyph(cursor, y, codepoint, color, scale);
        cursor += static_cast<std::int32_t>(kernel::gfx::FONT_WIDTH) * scale;
    }
}

void Canvas::DrawTextClipped(Rect<std::int32_t> clip, std::int32_t x, std::int32_t y,
                             core::StringView text, Color color,
                             std::int32_t scale) {
    if (scale < 1) {
        scale = 1;
    }
    std::size_t index = 0;
    std::int32_t cursor = x;
    while (index < text.Size()) {
        const std::uint32_t codepoint = DecodeUtf8(text, index);
        if (codepoint == '\n') {
            cursor = x;
            y += static_cast<std::int32_t>(kernel::gfx::FONT_HEIGHT) * scale;
            continue;
        }
        const Rect<std::int32_t> cell{cursor, y, 8 * scale, 16 * scale};
        if (cell.Intersects(clip) && cell.y >= clip.y && cell.Bottom() <= clip.Bottom()) {
            DrawGlyph(cursor, y, codepoint, color, scale);
        }
        cursor += static_cast<std::int32_t>(kernel::gfx::FONT_WIDTH) * scale;
    }
}

std::int32_t Canvas::TextWidth(core::StringView text, std::int32_t scale) {
    if (scale < 1) {
        scale = 1;
    }
    std::size_t index = 0;
    std::int32_t width = 0;
    while (index < text.Size()) {
        const std::uint32_t codepoint = DecodeUtf8(text, index);
        if (codepoint != '\n') {
            width += 8 * scale;
        }
    }
    return width;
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
