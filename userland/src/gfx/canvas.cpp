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
}

void Canvas::SetSize(std::int32_t width, std::int32_t height) {
    if (width <= 0 || height <= 0 || m_pixels == nullptr) {
        return;
    }
    m_width = width;
    m_height = height;
    m_stride = width;
}

void Canvas::Clear(Color color) {
    FillRect(Rect<std::int32_t>{0, 0, m_width, m_height}, color);
}

void Canvas::SetPixel(std::int32_t x, std::int32_t y, Color color) {
    if (m_pixels == nullptr || x < 0 || y < 0 || x >= m_width || y >= m_height) {
        return;
    }
    m_pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(m_stride) +
             static_cast<std::size_t>(x)] = color.Xrgb();
}

void Canvas::BlendPixel(std::int32_t x, std::int32_t y, Color color) {
    if (m_pixels == nullptr || x < 0 || y < 0 || x >= m_width || y >= m_height) {
        return;
    }
    if (color.alpha == 0) {
        return;
    }
    auto& destination = m_pixels[static_cast<std::size_t>(y) *
                                     static_cast<std::size_t>(m_stride) +
                                 static_cast<std::size_t>(x)];
    if (color.alpha == 255) {
        destination = color.Xrgb();
        return;
    }
    const Color under = Color::Rgb(destination);
    destination = Color{BlendChannel(under.red, color.red, color.alpha),
                        BlendChannel(under.green, color.green, color.alpha),
                        BlendChannel(under.blue, color.blue, color.alpha), 255}
                      .Xrgb();
}

Color Canvas::Pixel(std::int32_t x, std::int32_t y) const {
    if (m_pixels == nullptr || x < 0 || y < 0 || x >= m_width || y >= m_height) {
        return Color{};
    }
    return Color::Rgb(m_pixels[static_cast<std::size_t>(y) *
                                   static_cast<std::size_t>(m_stride) +
                               static_cast<std::size_t>(x)]);
}

void Canvas::FillRect(Rect<std::int32_t> rect, Color color) {
    const Rect<std::int32_t> clipped = Rect<std::int32_t>::Intersection(rect, Rect<std::int32_t>{0, 0, m_width, m_height});
    if (clipped.Empty()) {
        return;
    }
    for (std::int32_t y = clipped.y; y < clipped.Bottom(); ++y) {
        for (std::int32_t x = clipped.x; x < clipped.Right(); ++x) {
            SetPixel(x, y, color);
        }
    }
}

void Canvas::FillRectBlend(Rect<std::int32_t> rect, Color color) {
    const Rect<std::int32_t> clipped = Rect<std::int32_t>::Intersection(rect, Rect<std::int32_t>{0, 0, m_width, m_height});
    if (clipped.Empty()) {
        return;
    }
    for (std::int32_t y = clipped.y; y < clipped.Bottom(); ++y) {
        for (std::int32_t x = clipped.x; x < clipped.Right(); ++x) {
            BlendPixel(x, y, color);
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
                        std::int32_t height, Rect<std::int32_t> destination) {
    if (pixels == nullptr || width <= 0 || height <= 0 || destination.Empty()) {
        return;
    }
    const Rect<std::int32_t> clipped = Rect<std::int32_t>::Intersection(destination, Rect<std::int32_t>{0, 0, m_width, m_height});
    if (clipped.Empty()) {
        return;
    }
    for (std::int32_t y = clipped.y; y < clipped.Bottom(); ++y) {
        const std::int32_t source_y =
            ((y - destination.y) * height) / destination.height;
        for (std::int32_t x = clipped.x; x < clipped.Right(); ++x) {
            const std::int32_t source_x =
                ((x - destination.x) * width) / destination.width;
            const std::uint32_t word =
                pixels[static_cast<std::size_t>(source_y) *
                           static_cast<std::size_t>(width) +
                       static_cast<std::size_t>(source_x)];
            SetPixel(x, y, Color::Rgb(word));
        }
    }
}

} /* namespace aura::gfx */
