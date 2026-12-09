#include "gfx/bmp.hpp"

namespace aura::gfx::Bmp {

namespace {

    [[nodiscard]] std::uint16_t Read16(const std::uint8_t* data) {
        return static_cast<std::uint16_t>(data[0]) |
               static_cast<std::uint16_t>(static_cast<std::uint16_t>(data[1]) << 8);
    }

    [[nodiscard]] std::uint32_t Read32(const std::uint8_t* data) {
        return static_cast<std::uint32_t>(data[0]) |
               (static_cast<std::uint32_t>(data[1]) << 8) |
               (static_cast<std::uint32_t>(data[2]) << 16) |
               (static_cast<std::uint32_t>(data[3]) << 24);
    }

    [[nodiscard]] std::int32_t ReadSigned32(const std::uint8_t* data) {
        return static_cast<std::int32_t>(Read32(data));
    }

} /* namespace */

Result Decode(const std::uint8_t* data, std::size_t size, std::uint32_t* pixels,
              std::int32_t max_width, std::int32_t max_height) {
    Result result{};
    if (data == nullptr || pixels == nullptr || size < 54) {
        result.error = "fichier BMP trop court";
        return result;
    }
    if (data[0] != 'B' || data[1] != 'M') {
        result.error = "signature BMP absente";
        return result;
    }
    const std::uint32_t pixel_offset = Read32(data + 10);
    const std::uint32_t dib_size = Read32(data + 14);
    if (dib_size < 40) {
        result.error = "en-tete DIB non pris en charge";
        return result;
    }
    const std::int32_t width = ReadSigned32(data + 18);
    std::int32_t height = ReadSigned32(data + 22);
    const std::uint16_t planes = Read16(data + 26);
    const std::uint16_t bits = Read16(data + 28);
    const std::uint32_t compression = Read32(data + 30);
    if (width <= 0 || height == 0 || planes != 1) {
        result.error = "dimensions BMP invalides";
        return result;
    }
    if (bits != 24 && bits != 32) {
        result.error = "BMP : seuls 24 et 32 bits sont pris en charge";
        return result;
    }
    if (compression != 0) {
        result.error = "BMP compresse non pris en charge";
        return result;
    }
    const bool top_down = height < 0;
    if (height < 0) height = -height;
    if (width > max_width || height > max_height) {
        result.error = "BMP plus grand que la surface";
        return result;
    }

    const std::uint32_t bytes_per_pixel = bits / 8u;
    const std::uint64_t row_bytes =
        (static_cast<std::uint64_t>(width) * bytes_per_pixel + 3u) & ~3ull;
    const std::uint64_t needed =
        static_cast<std::uint64_t>(pixel_offset) + row_bytes * static_cast<std::uint64_t>(height);
    if (needed > size) {
        result.error = "donnees BMP tronquees";
        return result;
    }

    for (std::int32_t y = 0; y < height; ++y) {
        const std::int32_t source_y = top_down ? y : (height - 1 - y);
        const std::uint8_t* row =
            data + pixel_offset + static_cast<std::size_t>(source_y) * row_bytes;
        for (std::int32_t x = 0; x < width; ++x) {
            const std::uint8_t* pixel = row + static_cast<std::size_t>(x) * bytes_per_pixel;
            const std::uint32_t blue = pixel[0];
            const std::uint32_t green = pixel[1];
            const std::uint32_t red = pixel[2];
            pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                   static_cast<std::size_t>(x)] =
                (red << 16) | (green << 8) | blue;
        }
    }

    result.ok = true;
    result.width = width;
    result.height = height;
    return result;
}

} /* namespace aura::gfx::Bmp */
