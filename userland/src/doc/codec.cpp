#include "doc/codec.hpp"

#include "gfx/inflate.hpp"

namespace aura::doc {

std::uint32_t Adler32(const std::uint8_t* data, std::size_t size) {
    std::uint32_t a = 1;
    std::uint32_t b = 0;
    while (size > 0) {
        // 5552 octets au plus entre deux reductions : pas de depassement.
        std::size_t chunk = size < 5552 ? size : 5552;
        size -= chunk;
        while (chunk-- > 0) {
            a += *data++;
            b += a;
        }
        a %= 65521u;
        b %= 65521u;
    }
    return (b << 16) | a;
}

void ZlibStore(const std::uint8_t* data, std::size_t size, aura::kernel::lib::String& out) {
    out.Reserve(out.GetLength() + size + size / 65535 * 5 + 16);
    out.PushBack(static_cast<char>(0x78));
    out.PushBack(static_cast<char>(0x01));
    std::size_t offset = 0;
    do {
        const std::size_t length = size - offset < 65535 ? size - offset : 65535;
        const bool last = offset + length >= size;
        out.PushBack(static_cast<char>(last ? 1 : 0));
        out.PushBack(static_cast<char>(length & 0xFFu));
        out.PushBack(static_cast<char>((length >> 8) & 0xFFu));
        out.PushBack(static_cast<char>(~length & 0xFFu));
        out.PushBack(static_cast<char>((~length >> 8) & 0xFFu));
        if (length > 0) {
            out.Append(aura::kernel::lib::StringView{reinterpret_cast<const char*>(data + offset), length});
        }
        offset += length;
    } while (offset < size);
    const std::uint32_t adler = Adler32(data, size);
    for (int shift = 24; shift >= 0; shift -= 8) out.PushBack(static_cast<char>((adler >> shift) & 0xFFu));
}

bool ZlibInflate(const std::uint8_t* data, std::size_t size, std::uint8_t* output, std::size_t capacity,
                 std::size_t& written) {
    written = 0;
    if (size < 6) return false;
    const std::uint32_t cmf = data[0];
    const std::uint32_t flg = data[1];
    if ((cmf & 0x0Fu) != 8 || ((cmf << 8) | flg) % 31 != 0 || (flg & 0x20u) != 0) return false;
    if (!gfx::Inflate(data + 2, size - 2, output, capacity, written)) return false;
    // La somme suit le flux DEFLATE ; sa position exacte depend du dernier
    // bloc : on la verifie sur les quatre derniers octets.
    const std::uint32_t expected = (static_cast<std::uint32_t>(data[size - 4]) << 24) |
                                   (static_cast<std::uint32_t>(data[size - 3]) << 16) |
                                   (static_cast<std::uint32_t>(data[size - 2]) << 8) | data[size - 1];
    return Adler32(output, written) == expected;
}

std::uint64_t EncodeReal(std::int64_t numerator, std::int64_t denominator) {
    if (numerator == 0 || denominator == 0) return 0;
    std::uint64_t sign = 0;
    if ((numerator < 0) != (denominator < 0)) sign = 1ull << 63;
    const std::uint64_t n = numerator < 0 ? static_cast<std::uint64_t>(-numerator) : static_cast<std::uint64_t>(numerator);
    const std::uint64_t d = denominator < 0 ? static_cast<std::uint64_t>(-denominator) : static_cast<std::uint64_t>(denominator);
    std::uint64_t mantissa = n / d;
    std::uint64_t remainder = n % d;
    std::int32_t exponent = 0;  // valeur = mantissa * 2^exponent (+ reste)
    bool sticky = false;
    // Trop grand : on garde 55 bits significatifs.
    while (mantissa >= (1ull << 55)) {
        sticky = sticky || (mantissa & 1u) != 0;
        mantissa >>= 1;
        ++exponent;
    }
    // Bits fractionnaires par division longue jusqu'a 55 bits significatifs.
    while (mantissa < (1ull << 54)) {
        remainder <<= 1;
        mantissa <<= 1;
        if (remainder >= d) {
            mantissa |= 1u;
            remainder -= d;
        }
        --exponent;
    }
    sticky = sticky || remainder != 0;
    // 55 bits -> 53 bits, arrondi au plus proche pair.
    std::uint64_t result = mantissa >> 2;
    const bool round = (mantissa & 2u) != 0;
    sticky = sticky || (mantissa & 1u) != 0;
    exponent += 2;
    if (round && (sticky || (result & 1u) != 0)) ++result;
    if (result == (1ull << 53)) {
        result >>= 1;
        ++exponent;
    }
    const std::int32_t biased = exponent + 52 + 1023;
    if (biased <= 0) return sign;
    if (biased >= 0x7FF) return sign | (0x7FFull << 52);
    return sign | (static_cast<std::uint64_t>(biased) << 52) | (result & ((1ull << 52) - 1));
}

std::int64_t DecodeReal(std::uint64_t bits, std::int64_t scale) {
    const bool negative = (bits >> 63) != 0;
    const auto biased = static_cast<std::int32_t>((bits >> 52) & 0x7FFu);
    if (biased == 0 || biased == 0x7FF || scale <= 0) return 0;
    const std::uint64_t mantissa = (bits & ((1ull << 52) - 1)) | (1ull << 52);
    constexpr std::int64_t LIMIT = 1ll << 40;
    std::uint64_t product = 0;
    if (static_cast<std::uint64_t>(scale) > (1ull << 10)) return 0;  // echelles raisonnables seulement
    product = mantissa * static_cast<std::uint64_t>(scale);          // < 2^63
    const std::int32_t shift = biased - 1075;
    std::int64_t value = 0;
    if (shift >= 0) {
        if (shift > 2) {
            value = LIMIT;
        } else {
            const std::uint64_t shifted = product << shift;
            value = shifted > static_cast<std::uint64_t>(LIMIT) ? LIMIT : static_cast<std::int64_t>(shifted);
        }
    } else {
        const std::int32_t right = -shift;
        if (right < 64) {
            const std::uint64_t rounded = (product + (1ull << (right - 1))) >> right;
            value = rounded > static_cast<std::uint64_t>(LIMIT) ? LIMIT : static_cast<std::int64_t>(rounded);
        }
    }
    return negative ? -value : value;
}

} /* namespace aura::doc */
