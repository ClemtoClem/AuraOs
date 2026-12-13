#include "doc/image.hpp"

#include "doc/codec.hpp"
#include "gfx/bmp.hpp"
#include "kernel/memory.hpp"

namespace aura::doc {

namespace {

[[nodiscard]] std::uint32_t Be32(const std::uint8_t* data) {
    return (static_cast<std::uint32_t>(data[0]) << 24) | (static_cast<std::uint32_t>(data[1]) << 16) |
           (static_cast<std::uint32_t>(data[2]) << 8) | data[3];
}

[[nodiscard]] std::int32_t Le32(const std::uint8_t* data) {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(data[0]) | (static_cast<std::uint32_t>(data[1]) << 8) |
                                     (static_cast<std::uint32_t>(data[2]) << 16) |
                                     (static_cast<std::uint32_t>(data[3]) << 24));
}

[[nodiscard]] bool SizeAllowed(std::uint64_t width, std::uint64_t height) {
    return width != 0 && height != 0 && width <= MAX_PICTURE_SIDE && height <= MAX_PICTURE_SIDE &&
           width * height <= MAX_PICTURE_PIXELS;
}

[[nodiscard]] std::uint8_t* AllocateRgba(std::uint32_t width, std::uint32_t height) {
    return static_cast<std::uint8_t*>(malloc(static_cast<std::size_t>(width) * height * 4));
}

// ----------------------------------------------------------------------
// PNG
// ----------------------------------------------------------------------

[[nodiscard]] std::uint8_t Paeth(std::uint8_t a, std::uint8_t b, std::uint8_t c) {
    const std::int32_t p = static_cast<std::int32_t>(a) + b - c;
    const std::int32_t pa = p > a ? p - a : a - p;
    const std::int32_t pb = p > b ? p - b : b - p;
    const std::int32_t pc = p > c ? p - c : c - p;
    if (pa <= pb && pa <= pc) return a;
    return pb <= pc ? b : c;
}

/// Annule les filtres PNG ligne par ligne (en place).
bool Unfilter(std::uint8_t* raw, std::uint32_t height, std::size_t row_bytes, std::size_t pixel_bytes) {
    const std::uint8_t* previous = nullptr;
    for (std::uint32_t y = 0; y < height; ++y) {
        std::uint8_t* line = raw + static_cast<std::size_t>(y) * (row_bytes + 1);
        const std::uint8_t filter = line[0];
        std::uint8_t* row = line + 1;
        for (std::size_t x = 0; x < row_bytes; ++x) {
            const std::uint8_t left = x >= pixel_bytes ? row[x - pixel_bytes] : 0;
            const std::uint8_t up = previous != nullptr ? previous[x] : 0;
            const std::uint8_t corner = previous != nullptr && x >= pixel_bytes ? previous[x - pixel_bytes] : 0;
            switch (filter) {
            case 0: break;
            case 1: row[x] = static_cast<std::uint8_t>(row[x] + left); break;
            case 2: row[x] = static_cast<std::uint8_t>(row[x] + up); break;
            case 3: row[x] = static_cast<std::uint8_t>(row[x] + ((static_cast<std::uint32_t>(left) + up) >> 1)); break;
            case 4: row[x] = static_cast<std::uint8_t>(row[x] + Paeth(left, up, corner)); break;
            default: return false;
            }
        }
        previous = row;
    }
    return true;
}

/// Echantillon `index` d'une ligne, a la profondeur native (1 a 16 bits).
[[nodiscard]] std::uint32_t Sample(const std::uint8_t* row, std::size_t index, std::uint32_t depth) {
    if (depth == 8) return row[index];
    if (depth == 16) return (static_cast<std::uint32_t>(row[index * 2]) << 8) | row[index * 2 + 1];
    const std::size_t bit = index * depth;
    const std::uint32_t shift = 8 - depth - static_cast<std::uint32_t>(bit % 8);
    return (static_cast<std::uint32_t>(row[bit / 8]) >> shift) & ((1u << depth) - 1);
}

[[nodiscard]] std::uint8_t Scale(std::uint32_t value, std::uint32_t depth) {
    if (depth == 16) return static_cast<std::uint8_t>(value >> 8);
    if (depth == 8) return static_cast<std::uint8_t>(value);
    return static_cast<std::uint8_t>(value * 255 / ((1u << depth) - 1));
}

bool DecodePng(const std::uint8_t* data, std::size_t size, std::uint32_t& width, std::uint32_t& height,
               std::uint8_t*& rgba, aura::kernel::lib::SmallText& error) {
    std::size_t offset = 8;
    std::uint32_t depth = 0;
    std::uint32_t color = 0;
    bool header = false;
    std::uint8_t palette[256 * 4];
    std::uint32_t palette_size = 0;
    for (std::size_t index = 0; index < 256; ++index) palette[index * 4 + 3] = 255;
    bool key = false;
    std::uint32_t key_value[3] = {0, 0, 0};
    std::uint8_t* idat = static_cast<std::uint8_t*>(malloc(size));
    if (idat == nullptr) {
        error.Assign("memoire insuffisante");
        return false;
    }
    std::size_t idat_size = 0;
    bool ended = false;
    while (offset + 12 <= size && !ended) {
        const std::uint32_t length = Be32(data + offset);
        const std::uint8_t* type = data + offset + 4;
        const std::uint8_t* body = data + offset + 8;
        if (length > size - offset - 12) break;
        const auto is = [&](const char* name) {
            return type[0] == static_cast<std::uint8_t>(name[0]) && type[1] == static_cast<std::uint8_t>(name[1]) &&
                   type[2] == static_cast<std::uint8_t>(name[2]) && type[3] == static_cast<std::uint8_t>(name[3]);
        };
        if (is("IHDR") && length >= 13) {
            width = Be32(body);
            height = Be32(body + 4);
            depth = body[8];
            color = body[9];
            if (body[10] != 0 || body[11] != 0) {
                free(idat);
                error.Assign("PNG : compression inconnue");
                return false;
            }
            if (body[12] != 0) {
                free(idat);
                error.Assign("PNG entrelace non pris en charge");
                return false;
            }
            header = true;
        } else if (is("PLTE")) {
            palette_size = length / 3 > 256 ? 256 : length / 3;
            for (std::uint32_t index = 0; index < palette_size; ++index) {
                palette[index * 4] = body[index * 3];
                palette[index * 4 + 1] = body[index * 3 + 1];
                palette[index * 4 + 2] = body[index * 3 + 2];
            }
        } else if (is("tRNS")) {
            if (color == 3) {
                for (std::uint32_t index = 0; index < length && index < 256; ++index) palette[index * 4 + 3] = body[index];
            } else if (color == 0 && length >= 2) {
                key = true;
                key_value[0] = (static_cast<std::uint32_t>(body[0]) << 8) | body[1];
            } else if (color == 2 && length >= 6) {
                key = true;
                for (std::size_t channel = 0; channel < 3; ++channel) {
                    key_value[channel] = (static_cast<std::uint32_t>(body[channel * 2]) << 8) | body[channel * 2 + 1];
                }
            }
        } else if (is("IDAT")) {
            for (std::uint32_t index = 0; index < length; ++index) idat[idat_size + index] = body[index];
            idat_size += length;
        } else if (is("IEND")) {
            ended = true;
        }
        offset += static_cast<std::size_t>(length) + 12;
    }
    if (!header || idat_size == 0) {
        free(idat);
        error.Assign("PNG incomplet");
        return false;
    }
    std::uint32_t channels = 0;
    switch (color) {
    case 0: channels = 1; break;
    case 2: channels = 3; break;
    case 3: channels = 1; break;
    case 4: channels = 2; break;
    case 6: channels = 4; break;
    default: break;
    }
    const bool depth_ok = color == 3 ? (depth == 1 || depth == 2 || depth == 4 || depth == 8)
                          : color == 0 ? (depth == 1 || depth == 2 || depth == 4 || depth == 8 || depth == 16)
                                       : (depth == 8 || depth == 16);
    if (channels == 0 || !depth_ok || (color == 3 && palette_size == 0)) {
        free(idat);
        error.Assign("PNG : format de pixels inconnu");
        return false;
    }
    if (!SizeAllowed(width, height)) {
        free(idat);
        error.Assign("image trop grande (2048 px de cote, 1 Mpx au plus)");
        return false;
    }
    const std::size_t bits = static_cast<std::size_t>(channels) * depth;
    const std::size_t row_bytes = (static_cast<std::size_t>(width) * bits + 7) / 8;
    const std::size_t pixel_bytes = bits >= 8 ? bits / 8 : 1;
    const std::size_t raw_size = (row_bytes + 1) * height;
    auto* raw = static_cast<std::uint8_t*>(malloc(raw_size));
    if (raw == nullptr) {
        free(idat);
        error.Assign("memoire insuffisante");
        return false;
    }
    std::size_t written = 0;
    const bool inflated = ZlibInflate(idat, idat_size, raw, raw_size, written);
    free(idat);
    if (!inflated || written != raw_size || !Unfilter(raw, height, row_bytes, pixel_bytes)) {
        free(raw);
        error.Assign("PNG corrompu");
        return false;
    }
    rgba = AllocateRgba(width, height);
    if (rgba == nullptr) {
        free(raw);
        error.Assign("memoire insuffisante");
        return false;
    }
    for (std::uint32_t y = 0; y < height; ++y) {
        const std::uint8_t* row = raw + static_cast<std::size_t>(y) * (row_bytes + 1) + 1;
        std::uint8_t* out = rgba + static_cast<std::size_t>(y) * width * 4;
        for (std::uint32_t x = 0; x < width; ++x) {
            const std::size_t base = static_cast<std::size_t>(x) * channels;
            std::uint8_t* pixel = out + static_cast<std::size_t>(x) * 4;
            switch (color) {
            case 0: {
                const std::uint32_t value = Sample(row, base, depth);
                pixel[0] = pixel[1] = pixel[2] = Scale(value, depth);
                pixel[3] = key && value == key_value[0] ? 0 : 255;
                break;
            }
            case 2: {
                const std::uint32_t r = Sample(row, base, depth);
                const std::uint32_t g = Sample(row, base + 1, depth);
                const std::uint32_t b = Sample(row, base + 2, depth);
                pixel[0] = Scale(r, depth);
                pixel[1] = Scale(g, depth);
                pixel[2] = Scale(b, depth);
                pixel[3] = key && r == key_value[0] && g == key_value[1] && b == key_value[2] ? 0 : 255;
                break;
            }
            case 3: {
                std::uint32_t index = Sample(row, base, depth);
                if (index >= palette_size) index = 0;
                pixel[0] = palette[index * 4];
                pixel[1] = palette[index * 4 + 1];
                pixel[2] = palette[index * 4 + 2];
                pixel[3] = palette[index * 4 + 3];
                break;
            }
            case 4:
                pixel[0] = pixel[1] = pixel[2] = Scale(Sample(row, base, depth), depth);
                pixel[3] = Scale(Sample(row, base + 1, depth), depth);
                break;
            default:
                for (std::size_t channel = 0; channel < 4; ++channel) {
                    pixel[channel] = Scale(Sample(row, base + channel, depth), depth);
                }
                break;
            }
        }
    }
    free(raw);
    return true;
}

// ----------------------------------------------------------------------
// BMP
// ----------------------------------------------------------------------

bool DecodeBmp(const std::uint8_t* data, std::size_t size, std::uint32_t& width, std::uint32_t& height,
               std::uint8_t*& rgba, aura::kernel::lib::SmallText& error) {
    if (size < 26) {
        error.Assign("BMP tronque");
        return false;
    }
    const std::int32_t declared_width = Le32(data + 18);
    std::int32_t declared_height = Le32(data + 22);
    if (declared_height < 0) declared_height = -declared_height;
    if (declared_width <= 0 || !SizeAllowed(static_cast<std::uint64_t>(declared_width),
                                            static_cast<std::uint64_t>(declared_height))) {
        error.Assign("image trop grande (2048 px de cote, 1 Mpx au plus)");
        return false;
    }
    const auto count = static_cast<std::size_t>(declared_width) * static_cast<std::size_t>(declared_height);
    auto* pixels = static_cast<std::uint32_t*>(malloc(count * 4));
    if (pixels == nullptr) {
        error.Assign("memoire insuffisante");
        return false;
    }
    const gfx::Bmp::Result result = gfx::Bmp::Decode(data, size, pixels, declared_width, declared_height);
    if (!result.ok || result.width <= 0 || result.height <= 0) {
        free(pixels);
        error.Assign("BMP non pris en charge (24 ou 32 bits non compresse)");
        return false;
    }
    width = static_cast<std::uint32_t>(result.width);
    height = static_cast<std::uint32_t>(result.height);
    // Le tampon XRGB est converti sur place : 4 octets dans les deux cas.
    auto* bytes = reinterpret_cast<std::uint8_t*>(pixels);
    for (std::size_t index = 0; index < static_cast<std::size_t>(width) * height; ++index) {
        const std::uint32_t pixel = pixels[index];
        bytes[index * 4] = static_cast<std::uint8_t>(pixel >> 16);
        bytes[index * 4 + 1] = static_cast<std::uint8_t>(pixel >> 8);
        bytes[index * 4 + 2] = static_cast<std::uint8_t>(pixel);
        bytes[index * 4 + 3] = 255;
    }
    rgba = bytes;
    return true;
}

// ----------------------------------------------------------------------
// PPM / PGM binaires
// ----------------------------------------------------------------------

bool ReadNumber(const std::uint8_t* data, std::size_t size, std::size_t& offset, std::uint32_t& value) {
    while (offset < size) {
        const std::uint8_t c = data[offset];
        if (c == '#') {
            while (offset < size && data[offset] != '\n') ++offset;
        } else if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            ++offset;
        } else {
            break;
        }
    }
    if (offset >= size || data[offset] < '0' || data[offset] > '9') return false;
    value = 0;
    while (offset < size && data[offset] >= '0' && data[offset] <= '9') {
        value = value * 10 + (data[offset] - '0');
        if (value > 100000) return false;
        ++offset;
    }
    return true;
}

bool DecodePnm(const std::uint8_t* data, std::size_t size, std::uint32_t& width, std::uint32_t& height,
               std::uint8_t*& rgba, aura::kernel::lib::SmallText& error) {
    const bool color = data[1] == '6';
    std::size_t offset = 2;
    std::uint32_t maximum = 0;
    if (!ReadNumber(data, size, offset, width) || !ReadNumber(data, size, offset, height) ||
        !ReadNumber(data, size, offset, maximum) || maximum == 0 || maximum > 255 || offset >= size) {
        error.Assign("PPM invalide (P5/P6 8 bits)");
        return false;
    }
    ++offset;  // un seul blanc avant les donnees
    if (!SizeAllowed(width, height)) {
        error.Assign("image trop grande (2048 px de cote, 1 Mpx au plus)");
        return false;
    }
    const std::size_t channels = color ? 3 : 1;
    const std::size_t count = static_cast<std::size_t>(width) * height;
    if (size - offset < count * channels) {
        error.Assign("PPM tronque");
        return false;
    }
    rgba = AllocateRgba(width, height);
    if (rgba == nullptr) {
        error.Assign("memoire insuffisante");
        return false;
    }
    for (std::size_t index = 0; index < count; ++index) {
        const std::uint8_t* source = data + offset + index * channels;
        for (std::size_t channel = 0; channel < 3; ++channel) {
            const std::uint32_t value = source[color ? channel : 0];
            rgba[index * 4 + channel] = static_cast<std::uint8_t>(value * 255 / maximum);
        }
        rgba[index * 4 + 3] = 255;
    }
    return true;
}

} /* namespace */

bool IsPng(const std::uint8_t* data, std::size_t size) {
    static constexpr std::uint8_t SIGNATURE[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    if (size < 8) return false;
    for (std::size_t index = 0; index < 8; ++index) {
        if (data[index] != SIGNATURE[index]) return false;
    }
    return true;
}

bool DecodeImage(const std::uint8_t* data, std::size_t size, std::uint32_t& width, std::uint32_t& height,
                 std::uint8_t*& rgba, aura::kernel::lib::SmallText& error) {
    width = 0;
    height = 0;
    rgba = nullptr;
    if (data == nullptr || size < 8) {
        error.Assign("image vide ou tronquee");
        return false;
    }
    bool ok = false;
    if (IsPng(data, size)) {
        ok = DecodePng(data, size, width, height, rgba, error);
    } else if (data[0] == 'B' && data[1] == 'M') {
        ok = DecodeBmp(data, size, width, height, rgba, error);
    } else if (data[0] == 'P' && (data[1] == '5' || data[1] == '6')) {
        ok = DecodePnm(data, size, width, height, rgba, error);
    } else {
        error.Assign("format d'image inconnu (PNG, BMP ou PPM)");
    }
    if (!ok && rgba != nullptr) {
        free(rgba);
        rgba = nullptr;
    }
    return ok;
}

} /* namespace aura::doc */
