/**
 * @file numeric.cpp
 * @brief Entiers 128 bits et flottants IEEE 754 logiciels (voir numeric.hpp).
 *
 * ## Representation interne
 * Un flottant fini non nul se decompose en (signe, exposant, mantisse) ou la
 * mantisse a son bit de tete en position 125 : valeur = mantisse x
 * 2^(exposant - 125). Les 125 - m bits sous la mantisse du format servent de
 * bits de garde ; un bit « collant » (sticky) note tout ce qui a ete perdu
 * plus bas. `Pack` arrondit une fois, a la fin : toutes les operations sont
 * donc correctement arrondies.
 */

#include "shell/lang/numeric.hpp"

namespace aura::shell::lang::num {

namespace {

    /// Nombre de bits significatifs d'un mot de 64 bits, sans instruction
    /// `clz` : riscv64 RV64IMAC n'en a pas, et __clzdi2 (libgcc) n'est pas lie.
    [[nodiscard]] constexpr std::uint32_t WordBits(std::uint64_t value) {
        std::uint32_t bits = 0;
        for (std::uint32_t step = 32; step != 0; step >>= 1) {
            if ((value >> step) != 0) {
                value >>= step;
                bits += step;
            }
        }
        return value != 0 ? bits + 1 : bits;
    }
    static_assert(WordBits(0) == 0 && WordBits(1) == 1 && WordBits(0x80) == 8 && WordBits(~0ull) == 64);

    constexpr int LEAD = 125;
    constexpr Uint128 ONE = 1;

    enum class Class : std::uint8_t { Zero, Finite, Infinite, Nan };

    struct Unpacked {
        Class kind = Class::Zero;
        bool negative = false;
        int exponent = 0;    ///< exposant du bit de tete
        Uint128 mantissa = 0;  ///< bit de tete en position `mantissa_bits`
    };

    [[nodiscard]] Uint128 Mask(std::uint32_t bits) {
        return bits >= 128 ? ~Uint128{0} : (ONE << bits) - 1;
    }

    /// Decalage a droite qui garde la trace des bits perdus.
    [[nodiscard]] Uint128 ShiftRightSticky(Uint128 value, std::uint32_t shift, bool& sticky) {
        if (shift == 0) return value;
        if (shift >= 128) {
            if (value != 0) sticky = true;
            return 0;
        }
        if ((value & Mask(shift)) != 0) sticky = true;
        return value >> shift;
    }

    [[nodiscard]] Unpacked Unpack(Float format, Uint128 bits) {
        const FloatFormat info = FormatOf(format);
        const std::uint32_t man = info.mantissa_bits;
        const std::uint32_t exp_bits = info.exponent_bits;
        const int bias = (1 << (exp_bits - 1)) - 1;
        const auto max_exponent = static_cast<std::uint32_t>((1u << exp_bits) - 1u);
        Unpacked result;
        result.negative = ((bits >> (man + exp_bits)) & 1) != 0;
        const auto field = static_cast<std::uint32_t>((bits >> man) & Mask(exp_bits));
        const Uint128 fraction = bits & Mask(man);
        if (field == max_exponent) {
            result.kind = fraction == 0 ? Class::Infinite : Class::Nan;
            return result;
        }
        if (field == 0) {
            if (fraction == 0) {
                result.kind = Class::Zero;
                return result;
            }
            // Sous-normal : normalise, le bit de tete remonte en `man`.
            const std::uint32_t lead = BitLength(fraction) - 1;
            result.kind = Class::Finite;
            result.mantissa = fraction << (man - lead);
            result.exponent = 1 - bias - static_cast<int>(man - lead);
            return result;
        }
        result.kind = Class::Finite;
        result.mantissa = fraction | (ONE << man);
        result.exponent = static_cast<int>(field) - bias;
        return result;
    }

    [[nodiscard]] Uint128 Infinity(Float format, bool negative) {
        const FloatFormat info = FormatOf(format);
        const Uint128 exponent = Mask(info.exponent_bits) << info.mantissa_bits;
        return exponent | (negative ? ONE << (info.mantissa_bits + info.exponent_bits) : 0);
    }

    [[nodiscard]] Uint128 QuietNan(Float format) {
        const FloatFormat info = FormatOf(format);
        return Infinity(format, false) | (ONE << (info.mantissa_bits - 1));
    }

    [[nodiscard]] Uint128 SignedZero(Float format, bool negative) {
        const FloatFormat info = FormatOf(format);
        return negative ? ONE << (info.mantissa_bits + info.exponent_bits) : 0;
    }

    /**
     * Arrondit et assemble : valeur = mantisse x 2^(exposant - 125), plus le
     * bit collant de ce qui a deja ete perdu.
     */
    [[nodiscard]] Uint128 Pack(Float format, bool negative, int exponent, Uint128 mantissa, bool sticky) {
        const FloatFormat info = FormatOf(format);
        if (mantissa == 0) return SignedZero(format, negative);
        const std::uint32_t man = info.mantissa_bits;
        const int bias = (1 << (info.exponent_bits - 1)) - 1;
        const int max_exponent = (1 << info.exponent_bits) - 1;
        // Bit de tete en 125.
        const auto lead = static_cast<int>(BitLength(mantissa)) - 1;
        if (lead > LEAD) {
            mantissa = ShiftRightSticky(mantissa, static_cast<std::uint32_t>(lead - LEAD), sticky);
            exponent += lead - LEAD;
        } else if (lead < LEAD) {
            mantissa <<= static_cast<std::uint32_t>(LEAD - lead);
            exponent -= LEAD - lead;
        }
        int biased = exponent + bias;
        if (biased >= max_exponent) return Infinity(format, negative);
        if (biased <= 0) {
            mantissa = ShiftRightSticky(mantissa, static_cast<std::uint32_t>(1 - biased), sticky);
            biased = 0;
        }
        const std::uint32_t drop = static_cast<std::uint32_t>(LEAD) - man;
        Uint128 kept = mantissa >> drop;
        const Uint128 rest = mantissa & Mask(drop);
        const Uint128 half = ONE << (drop - 1);
        if (rest > half || (rest == half && (sticky || (kept & 1) != 0))) ++kept;
        // Une retenue qui deborde passe d'elle-meme dans l'exposant ; elle
        // donne l'infini exactement au-dela du plus grand fini.
        Uint128 bits = biased == 0 ? kept : (static_cast<Uint128>(biased - 1) << man) + kept;
        if ((bits >> man) >= static_cast<Uint128>(max_exponent)) return Infinity(format, negative);
        if (negative) bits |= ONE << (man + info.exponent_bits);
        return bits;
    }

    [[nodiscard]] Uint128 ToLead(const Unpacked& value, Float format) {
        return value.mantissa << (static_cast<std::uint32_t>(LEAD) - FormatOf(format).mantissa_bits);
    }

    // --- Produit 128 x 128 -> 256 ---
    struct Wide {
        Uint128 high = 0;
        Uint128 low = 0;
    };

    [[nodiscard]] Wide MultiplyWide(Uint128 left, Uint128 right) {
        const auto l0 = static_cast<std::uint64_t>(left);
        const auto l1 = static_cast<std::uint64_t>(left >> 64);
        const auto r0 = static_cast<std::uint64_t>(right);
        const auto r1 = static_cast<std::uint64_t>(right >> 64);
        const Uint128 p00 = static_cast<Uint128>(l0) * r0;
        const Uint128 p01 = static_cast<Uint128>(l0) * r1;
        const Uint128 p10 = static_cast<Uint128>(l1) * r0;
        const Uint128 p11 = static_cast<Uint128>(l1) * r1;
        Wide result;
        const Uint128 middle = (p00 >> 64) + static_cast<std::uint64_t>(p01) + static_cast<std::uint64_t>(p10);
        result.low = (middle << 64) | static_cast<std::uint64_t>(p00);
        result.high = p11 + (p01 >> 64) + (p10 >> 64) + (middle >> 64);
        return result;
    }

    [[nodiscard]] std::uint32_t WideBitLength(const Wide& value) {
        return value.high != 0 ? 128 + BitLength(value.high) : BitLength(value.low);
    }

    // --- Grands entiers (conversions decimales exactes) ---
    class Big {
    public:
        static constexpr std::size_t WORDS = 1200;  // 38 400 bits

        Big() : m_words(new std::uint32_t[WORDS]) {}
        ~Big() { delete[] m_words; }
        Big(const Big&) = delete;
        Big& operator=(const Big&) = delete;

        [[nodiscard]] bool Valid() const { return m_words != nullptr; }
        void Set(Uint128 value) {
            m_size = 0;
            while (value != 0 && m_size < WORDS) {
                m_words[m_size++] = static_cast<std::uint32_t>(value);
                value >>= 32;
            }
        }
        void CopyFrom(const Big& other) {
            m_size = other.m_size;
            for (std::size_t index = 0; index < m_size; ++index) m_words[index] = other.m_words[index];
            m_overflow = other.m_overflow;
        }
        [[nodiscard]] bool Zero() const { return m_size == 0; }
        [[nodiscard]] bool Overflow() const { return m_overflow; }

        void MultiplySmall(std::uint32_t factor) {
            std::uint64_t carry = 0;
            for (std::size_t index = 0; index < m_size; ++index) {
                const std::uint64_t product = static_cast<std::uint64_t>(m_words[index]) * factor + carry;
                m_words[index] = static_cast<std::uint32_t>(product);
                carry = product >> 32;
            }
            Push(carry);
        }
        void AddSmall(std::uint32_t value) {
            std::uint64_t carry = value;
            for (std::size_t index = 0; index < m_size && carry != 0; ++index) {
                const std::uint64_t sum = static_cast<std::uint64_t>(m_words[index]) + carry;
                m_words[index] = static_cast<std::uint32_t>(sum);
                carry = sum >> 32;
            }
            Push(carry);
        }
        void MultiplyPow10(std::uint32_t exponent) {
            while (exponent >= 9) {
                MultiplySmall(1000000000u);
                exponent -= 9;
            }
            static constexpr std::uint32_t POW10[9] = {1, 10, 100, 1000, 10000, 100000, 1000000, 10000000, 100000000};
            if (exponent != 0) MultiplySmall(POW10[exponent]);
        }
        void ShiftLeft(std::uint32_t bits) {
            if (m_size == 0 || bits == 0) return;
            const std::size_t words = bits / 32;
            const std::uint32_t rest = bits % 32;
            if (m_size + words + 1 > WORDS) {
                m_overflow = true;
                return;
            }
            if (rest != 0) {
                m_words[m_size] = 0;
                for (std::size_t index = m_size + 1; index != 0; --index) {
                    const std::size_t at = index - 1;
                    const std::uint32_t low = at == 0 ? 0 : m_words[at - 1] >> (32 - rest);
                    m_words[at] = (m_words[at] << rest) | low;
                }
                ++m_size;
            }
            if (words != 0) {
                for (std::size_t index = m_size; index != 0; --index) m_words[index - 1 + words] = m_words[index - 1];
                for (std::size_t index = 0; index < words; ++index) m_words[index] = 0;
                m_size += words;
            }
            Trim();
        }
        void ShiftRightOne() {
            for (std::size_t index = 0; index < m_size; ++index) {
                const std::uint32_t high = index + 1 < m_size ? m_words[index + 1] << 31 : 0;
                m_words[index] = (m_words[index] >> 1) | high;
            }
            Trim();
        }
        [[nodiscard]] std::uint32_t Bits() const {
            if (m_size == 0) return 0;
            return static_cast<std::uint32_t>((m_size - 1) * 32) +
                   WordBits(m_words[m_size - 1]);
        }
        [[nodiscard]] int CompareTo(const Big& other) const {
            if (m_size != other.m_size) return m_size < other.m_size ? -1 : 1;
            for (std::size_t index = m_size; index != 0; --index) {
                if (m_words[index - 1] != other.m_words[index - 1]) {
                    return m_words[index - 1] < other.m_words[index - 1] ? -1 : 1;
                }
            }
            return 0;
        }
        /// this -= other (this >= other).
        void Subtract(const Big& other) {
            std::int64_t borrow = 0;
            for (std::size_t index = 0; index < m_size; ++index) {
                std::int64_t value = static_cast<std::int64_t>(m_words[index]) - borrow -
                                     (index < other.m_size ? static_cast<std::int64_t>(other.m_words[index]) : 0);
                borrow = 0;
                if (value < 0) {
                    value += std::int64_t{1} << 32;
                    borrow = 1;
                }
                m_words[index] = static_cast<std::uint32_t>(value);
            }
            Trim();
        }

    private:
        void Push(std::uint64_t carry) {
            while (carry != 0) {
                if (m_size >= WORDS) {
                    m_overflow = true;
                    return;
                }
                m_words[m_size++] = static_cast<std::uint32_t>(carry);
                carry >>= 32;
            }
        }
        void Trim() {
            while (m_size != 0 && m_words[m_size - 1] == 0) --m_size;
        }

        std::uint32_t* m_words = nullptr;
        std::size_t m_size = 0;
        bool m_overflow = false;
    };

    /**
     * Quotient de `numerator / denominator` (moins de 128 bits par
     * construction) ; `numerator` devient le reste.
     */
    [[nodiscard]] Uint128 DivideBig(Big& numerator, Big& denominator, Big& scratch) {
        const std::uint32_t top = numerator.Bits();
        const std::uint32_t bottom = denominator.Bits();
        if (top < bottom) return 0;
        const std::uint32_t shift = top - bottom;
        if (shift > 127) return ~Uint128{0};
        scratch.CopyFrom(denominator);
        scratch.ShiftLeft(shift);
        Uint128 quotient = 0;
        for (std::uint32_t bit = shift + 1; bit != 0; --bit) {
            if (numerator.CompareTo(scratch) >= 0) {
                numerator.Subtract(scratch);
                quotient |= ONE << (bit - 1);
            }
            scratch.ShiftRightOne();
        }
        return quotient;
    }

    [[nodiscard]] bool IsDigit(char character) { return character >= '0' && character <= '9'; }

    [[nodiscard]] bool SameText(const char* text, std::size_t length, const char* word) {
        std::size_t index = 0;
        for (; index < length && word[index] != '\0'; ++index) {
            char character = text[index];
            if (character >= 'A' && character <= 'Z') character = static_cast<char>(character - 'A' + 'a');
            if (character != word[index]) return false;
        }
        return index == length && word[index] == '\0';
    }

    /// Chiffres significatifs de la valeur : `digits` (P chiffres) x 10^(D - P + 1).
    [[nodiscard]] bool Digits(const Unpacked& value, Float format, std::uint32_t precision, Uint128& digits,
                              int& decimal_exponent) {
        Big numerator;
        Big denominator;
        Big scratch;
        if (!numerator.Valid() || !denominator.Valid() || !scratch.Valid()) return false;
        Uint128 power = 1;
        for (std::uint32_t index = 0; index < precision; ++index) power *= 10;
        const int binary = value.exponent - static_cast<int>(FormatOf(format).mantissa_bits);
        // log10(2) ~ 78913 / 2^18 ; plancher, y compris pour les negatifs.
        int estimate = (value.exponent * 78913) >> 18;
        for (int attempt = 0; attempt < 4; ++attempt) {
            const int scale = static_cast<int>(precision) - 1 - estimate;
            numerator.Set(value.mantissa);
            denominator.Set(1);
            if (binary >= 0) numerator.ShiftLeft(static_cast<std::uint32_t>(binary));
            else denominator.ShiftLeft(static_cast<std::uint32_t>(-binary));
            if (scale >= 0) numerator.MultiplyPow10(static_cast<std::uint32_t>(scale));
            else denominator.MultiplyPow10(static_cast<std::uint32_t>(-scale));
            if (numerator.Overflow() || denominator.Overflow()) return false;
            Uint128 quotient = DivideBig(numerator, denominator, scratch);
            // Estimation du rang decimal fausse d'une unite : on corrige.
            if (quotient >= power) {
                ++estimate;
                continue;
            }
            if (quotient < power / 10) {
                --estimate;
                continue;
            }
            // Arrondi au plus proche, egalite vers le pair : 2 x reste vs diviseur.
            numerator.ShiftLeft(1);
            const int half = numerator.CompareTo(denominator);
            if (half > 0 || (half == 0 && (quotient & 1) != 0)) ++quotient;
            if (quotient == power) {
                digits = power / 10;
                decimal_exponent = estimate + 1;
                return true;
            }
            digits = quotient;
            decimal_exponent = estimate;
            return true;
        }
        return false;
    }

    std::size_t Emit(char* out, std::size_t capacity, std::size_t length, char character) {
        if (length + 1 < capacity) out[length] = character;
        return length + 1;
    }

    std::size_t Terminate(char* out, std::size_t capacity, std::size_t length) {
        if (capacity == 0) return length;
        out[length < capacity ? length : capacity - 1] = '\0';
        return length < capacity ? length : capacity - 1;
    }

    std::size_t WriteDecimal(bool negative, Uint128 digits, int exponent, char* out, std::size_t capacity) {
        char text[48]{};
        std::size_t count = FormatUnsigned(digits, text, sizeof text);
        while (count > 1 && text[count - 1] == '0') --count;
        std::size_t length = 0;
        if (negative) length = Emit(out, capacity, length, '-');
        if (exponent >= -5 && exponent < 21) {
            if (exponent < 0) {
                length = Emit(out, capacity, length, '0');
                length = Emit(out, capacity, length, '.');
                for (int zero = 0; zero < -exponent - 1; ++zero) length = Emit(out, capacity, length, '0');
                for (std::size_t index = 0; index < count; ++index) length = Emit(out, capacity, length, text[index]);
            } else {
                const auto integer = static_cast<std::size_t>(exponent) + 1;
                for (std::size_t index = 0; index < integer; ++index) {
                    length = Emit(out, capacity, length, index < count ? text[index] : '0');
                }
                length = Emit(out, capacity, length, '.');
                if (count > integer) {
                    for (std::size_t index = integer; index < count; ++index) {
                        length = Emit(out, capacity, length, text[index]);
                    }
                } else {
                    length = Emit(out, capacity, length, '0');
                }
            }
        } else {
            length = Emit(out, capacity, length, text[0]);
            length = Emit(out, capacity, length, '.');
            if (count > 1) {
                for (std::size_t index = 1; index < count; ++index) length = Emit(out, capacity, length, text[index]);
            } else {
                length = Emit(out, capacity, length, '0');
            }
            length = Emit(out, capacity, length, 'e');
            length = Emit(out, capacity, length, exponent < 0 ? '-' : '+');
            char power[16]{};
            const std::size_t size =
                FormatUnsigned(static_cast<Uint128>(exponent < 0 ? -exponent : exponent), power, sizeof power);
            for (std::size_t index = 0; index < size; ++index) length = Emit(out, capacity, length, power[index]);
        }
        return Terminate(out, capacity, length);
    }

} /* namespace */

FloatFormat FormatOf(Float format) {
    switch (format) {
    case Float::F8: return FloatFormat{5, 2, 3};
    case Float::F16: return FloatFormat{5, 10, 5};
    case Float::F32: return FloatFormat{8, 23, 9};
    case Float::F64: return FloatFormat{11, 52, 17};
    default: return FloatFormat{15, 112, 36};
    }
}

// ============================================================================
// ENTIERS 128 BITS
// ============================================================================

std::uint32_t BitLength(Uint128 value) {
    const auto high = static_cast<std::uint64_t>(value >> 64);
    if (high != 0) return 64u + WordBits(high);
    return WordBits(static_cast<std::uint64_t>(value));
}

Uint128 DivideUnsigned(Uint128 dividend, Uint128 divisor, Uint128& remainder) {
    // Diviseur et dividende sur 64 bits : la division materielle suffit.
    if ((dividend >> 64) == 0 && (divisor >> 64) == 0) {
        const auto top = static_cast<std::uint64_t>(dividend);
        const auto bottom = static_cast<std::uint64_t>(divisor);
        remainder = top % bottom;
        return top / bottom;
    }
    if (divisor > dividend) {
        remainder = dividend;
        return 0;
    }
    const std::uint32_t shift = BitLength(dividend) - BitLength(divisor);
    Uint128 current = divisor << shift;
    Uint128 quotient = 0;
    for (std::uint32_t bit = shift + 1; bit != 0; --bit) {
        quotient <<= 1;
        if (dividend >= current) {
            dividend -= current;
            quotient |= 1;
        }
        current >>= 1;
    }
    remainder = dividend;
    return quotient;
}

bool DivideSigned(Int128 dividend, Int128 divisor, Int128& quotient, Int128& remainder) {
    const Int128 minimum = static_cast<Int128>(ONE << 127);
    if (dividend == minimum && divisor == -1) return false;
    const bool negative_dividend = dividend < 0;
    const bool negative_divisor = divisor < 0;
    const Uint128 top = negative_dividend ? ~static_cast<Uint128>(dividend) + 1 : static_cast<Uint128>(dividend);
    const Uint128 bottom = negative_divisor ? ~static_cast<Uint128>(divisor) + 1 : static_cast<Uint128>(divisor);
    Uint128 rest = 0;
    const Uint128 magnitude = DivideUnsigned(top, bottom, rest);
    // Troncature vers zero, reste du signe du dividende (comme C++).
    quotient = negative_dividend != negative_divisor ? static_cast<Int128>(~magnitude + 1)
                                                     : static_cast<Int128>(magnitude);
    remainder = negative_dividend ? static_cast<Int128>(~rest + 1) : static_cast<Int128>(rest);
    return true;
}

bool MultiplyOverflowUnsigned(Uint128 left, Uint128 right, Uint128& result) {
    const Wide product = MultiplyWide(left, right);
    result = product.low;
    return product.high != 0;
}

bool MultiplyOverflowSigned(Int128 left, Int128 right, Int128& result) {
    const bool negative = (left < 0) != (right < 0);
    const Uint128 a = left < 0 ? ~static_cast<Uint128>(left) + 1 : static_cast<Uint128>(left);
    const Uint128 b = right < 0 ? ~static_cast<Uint128>(right) + 1 : static_cast<Uint128>(right);
    Uint128 magnitude = 0;
    if (MultiplyOverflowUnsigned(a, b, magnitude)) return true;
    const Uint128 limit = negative ? ONE << 127 : (ONE << 127) - 1;
    if (magnitude > limit) return true;
    result = negative ? static_cast<Int128>(~magnitude + 1) : static_cast<Int128>(magnitude);
    return false;
}

std::size_t FormatUnsigned(Uint128 value, char* out, std::size_t capacity) {
    char reversed[48]{};
    std::size_t count = 0;
    do {
        Uint128 rest = 0;
        value = DivideUnsigned(value, 10, rest);
        reversed[count++] = static_cast<char>('0' + static_cast<int>(rest));
    } while (value != 0 && count < sizeof reversed);
    std::size_t length = 0;
    while (count != 0) length = Emit(out, capacity, length, reversed[--count]);
    return Terminate(out, capacity, length);
}

std::size_t FormatSigned(Int128 value, char* out, std::size_t capacity) {
    if (value >= 0) return FormatUnsigned(static_cast<Uint128>(value), out, capacity);
    if (capacity < 2) return Terminate(out, capacity, 0);
    out[0] = '-';
    return 1 + FormatUnsigned(~static_cast<Uint128>(value) + 1, out + 1, capacity - 1);
}

bool ParseUnsigned(const char* text, std::size_t length, Uint128& value) {
    value = 0;
    std::uint32_t base = 10;
    std::size_t index = 0;
    if (length > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
        base = 16;
        index = 2;
    } else if (length > 2 && text[0] == '0' && (text[1] == 'b' || text[1] == 'B')) {
        base = 2;
        index = 2;
    }
    bool any = false;
    for (; index < length; ++index) {
        const char character = text[index];
        if (character == '_') continue;
        std::uint32_t digit = 99;
        if (IsDigit(character)) digit = static_cast<std::uint32_t>(character - '0');
        else if (character >= 'a' && character <= 'f') digit = static_cast<std::uint32_t>(character - 'a' + 10);
        else if (character >= 'A' && character <= 'F') digit = static_cast<std::uint32_t>(character - 'A' + 10);
        if (digit >= base) return false;
        Uint128 next = 0;
        if (MultiplyOverflowUnsigned(value, base, next)) return false;
        if (next + digit < next) return false;
        value = next + digit;
        any = true;
    }
    return any;
}

// ============================================================================
// FLOTTANTS
// ============================================================================

bool IsNan(Float format, Uint128 value) { return Unpack(format, value).kind == Class::Nan; }

bool IsZero(Float format, Uint128 value) { return Unpack(format, value).kind == Class::Zero; }

Uint128 Negate(Float format, Uint128 value) {
    const FloatFormat info = FormatOf(format);
    return value ^ (ONE << (info.mantissa_bits + info.exponent_bits));
}

Uint128 Add(Float format, Uint128 left, Uint128 right) {
    const Unpacked a = Unpack(format, left);
    const Unpacked b = Unpack(format, right);
    if (a.kind == Class::Nan || b.kind == Class::Nan) return QuietNan(format);
    if (a.kind == Class::Infinite || b.kind == Class::Infinite) {
        if (a.kind == Class::Infinite && b.kind == Class::Infinite && a.negative != b.negative) return QuietNan(format);
        return Infinity(format, a.kind == Class::Infinite ? a.negative : b.negative);
    }
    if (a.kind == Class::Zero && b.kind == Class::Zero) return SignedZero(format, a.negative && b.negative);
    if (a.kind == Class::Zero) return right;
    if (b.kind == Class::Zero) return left;
    const Unpacked* big = &a;
    const Unpacked* small = &b;
    if (a.exponent < b.exponent) {
        big = &b;
        small = &a;
    }
    bool sticky = false;
    const Uint128 major = ToLead(*big, format);
    Uint128 minor = ShiftRightSticky(ToLead(*small, format),
                                     static_cast<std::uint32_t>(big->exponent - small->exponent), sticky);
    if (sticky) minor |= 1;
    if (big->negative == small->negative) return Pack(format, big->negative, big->exponent, major + minor, false);
    if (major == minor) return SignedZero(format, false);
    if (major > minor) return Pack(format, big->negative, big->exponent, major - minor, false);
    return Pack(format, small->negative, big->exponent, minor - major, false);
}

Uint128 Subtract(Float format, Uint128 left, Uint128 right) {
    if (IsNan(format, right)) return QuietNan(format);
    return Add(format, left, Negate(format, right));
}

Uint128 Multiply(Float format, Uint128 left, Uint128 right) {
    const Unpacked a = Unpack(format, left);
    const Unpacked b = Unpack(format, right);
    const bool negative = a.negative != b.negative;
    if (a.kind == Class::Nan || b.kind == Class::Nan) return QuietNan(format);
    if (a.kind == Class::Infinite || b.kind == Class::Infinite) {
        if (a.kind == Class::Zero || b.kind == Class::Zero) return QuietNan(format);
        return Infinity(format, negative);
    }
    if (a.kind == Class::Zero || b.kind == Class::Zero) return SignedZero(format, negative);
    const std::uint32_t man = FormatOf(format).mantissa_bits;
    Wide product = MultiplyWide(a.mantissa, b.mantissa);
    const auto lead = static_cast<int>(WideBitLength(product)) - 1;
    bool sticky = false;
    Uint128 mantissa = 0;
    if (lead > LEAD) {
        const auto shift = static_cast<std::uint32_t>(lead - LEAD);
        if (shift >= 128) {
            if (product.low != 0) sticky = true;
            mantissa = ShiftRightSticky(product.high, shift - 128, sticky);
        } else {
            if ((product.low & Mask(shift)) != 0) sticky = true;
            mantissa = (product.low >> shift) | (shift == 0 ? 0 : product.high << (128 - shift));
        }
    } else {
        mantissa = product.low << static_cast<std::uint32_t>(LEAD - lead);
    }
    const int exponent = a.exponent + b.exponent + lead - 2 * static_cast<int>(man);
    return Pack(format, negative, exponent, mantissa, sticky);
}

Uint128 Divide(Float format, Uint128 left, Uint128 right) {
    const Unpacked a = Unpack(format, left);
    const Unpacked b = Unpack(format, right);
    const bool negative = a.negative != b.negative;
    if (a.kind == Class::Nan || b.kind == Class::Nan) return QuietNan(format);
    if (a.kind == Class::Infinite) {
        return b.kind == Class::Infinite ? QuietNan(format) : Infinity(format, negative);
    }
    if (b.kind == Class::Infinite) return SignedZero(format, negative);
    if (b.kind == Class::Zero) return a.kind == Class::Zero ? QuietNan(format) : Infinity(format, negative);
    if (a.kind == Class::Zero) return SignedZero(format, negative);
    // Quotient (mantisse_a x 2^125) / mantisse_b, bit a bit.
    const Wide dividend{a.mantissa >> (128 - LEAD), a.mantissa << LEAD};
    const std::uint32_t bits = WideBitLength(dividend);
    Uint128 remainder = 0;
    Uint128 quotient = 0;
    for (std::uint32_t bit = bits; bit != 0; --bit) {
        const std::uint32_t at = bit - 1;
        const Uint128 incoming = at >= 128 ? (dividend.high >> (at - 128)) & 1 : (dividend.low >> at) & 1;
        remainder = (remainder << 1) | incoming;
        quotient <<= 1;
        if (remainder >= b.mantissa) {
            remainder -= b.mantissa;
            quotient |= 1;
        }
    }
    return Pack(format, negative, a.exponent - b.exponent, quotient, remainder != 0);
}

int Compare(Float format, Uint128 left, Uint128 right) {
    const Unpacked a = Unpack(format, left);
    const Unpacked b = Unpack(format, right);
    if (a.kind == Class::Nan || b.kind == Class::Nan) return 2;
    if (a.kind == Class::Zero && b.kind == Class::Zero) return 0;
    const FloatFormat info = FormatOf(format);
    const Uint128 magnitude_mask = Mask(info.mantissa_bits + info.exponent_bits);
    const Uint128 x = left & magnitude_mask;
    const Uint128 y = right & magnitude_mask;
    const bool x_negative = a.negative && a.kind != Class::Zero;
    const bool y_negative = b.negative && b.kind != Class::Zero;
    if (x_negative != y_negative) return x_negative ? -1 : 1;
    if (x == y) return 0;
    const bool smaller = x < y;
    return (smaller != x_negative) ? -1 : 1;
}

Uint128 Convert(Float from, Float to, Uint128 value) {
    const Unpacked unpacked = Unpack(from, value);
    switch (unpacked.kind) {
    case Class::Nan: return QuietNan(to);
    case Class::Infinite: return Infinity(to, unpacked.negative);
    case Class::Zero: return SignedZero(to, unpacked.negative);
    default: break;
    }
    return Pack(to, unpacked.negative, unpacked.exponent, ToLead(unpacked, from), false);
}

Uint128 FromInteger(Float format, Uint128 magnitude, bool negative) {
    if (magnitude == 0) return SignedZero(format, false);
    const auto lead = static_cast<int>(BitLength(magnitude)) - 1;
    bool sticky = false;
    Uint128 mantissa = magnitude;
    if (lead > LEAD) {
        mantissa = ShiftRightSticky(magnitude, static_cast<std::uint32_t>(lead - LEAD), sticky);
    } else {
        mantissa <<= static_cast<std::uint32_t>(LEAD - lead);
    }
    return Pack(format, negative, lead, mantissa, sticky);
}

bool ToInteger(Float format, Uint128 value, bool& negative, Uint128& magnitude) {
    const Unpacked unpacked = Unpack(format, value);
    negative = unpacked.negative;
    magnitude = 0;
    if (unpacked.kind == Class::Nan || unpacked.kind == Class::Infinite) return false;
    if (unpacked.kind == Class::Zero || unpacked.exponent < 0) return true;
    if (unpacked.exponent > 127) return false;
    const auto man = static_cast<int>(FormatOf(format).mantissa_bits);
    magnitude = unpacked.exponent >= man ? unpacked.mantissa << static_cast<std::uint32_t>(unpacked.exponent - man)
                                         : unpacked.mantissa >> static_cast<std::uint32_t>(man - unpacked.exponent);
    return true;
}

bool Parse(Float format, const char* text, std::size_t length, Uint128& value) {
    std::size_t index = 0;
    bool negative = false;
    if (index < length && (text[index] == '+' || text[index] == '-')) {
        negative = text[index] == '-';
        ++index;
    }
    if (SameText(text + index, length - index, "inf") || SameText(text + index, length - index, "infinity")) {
        value = Infinity(format, negative);
        return true;
    }
    if (SameText(text + index, length - index, "nan")) {
        value = QuietNan(format);
        return true;
    }
    Big numerator;
    Big denominator;
    Big scratch;
    if (!numerator.Valid() || !denominator.Valid() || !scratch.Valid()) return false;
    numerator.Set(0);
    long decimal = 0;
    std::size_t significant = 0;
    bool digits = false;
    bool point = false;
    bool dropped = false;
    for (; index < length; ++index) {
        const char character = text[index];
        if (character == '_') continue;
        if (character == '.') {
            if (point) return false;
            point = true;
            continue;
        }
        if (!IsDigit(character)) break;
        digits = true;
        if (significant >= 120) {
            // Au-dela de 120 chiffres, seuls l'ordre de grandeur et la
            // presence de chiffres non nuls comptent.
            if (character != '0') dropped = true;
            if (!point) ++decimal;
            continue;
        }
        if (significant != 0 || character != '0') ++significant;
        numerator.MultiplySmall(10);
        numerator.AddSmall(static_cast<std::uint32_t>(character - '0'));
        if (point) --decimal;
    }
    if (!digits) return false;
    if (index < length && (text[index] == 'e' || text[index] == 'E')) {
        ++index;
        bool exponent_negative = false;
        if (index < length && (text[index] == '+' || text[index] == '-')) {
            exponent_negative = text[index] == '-';
            ++index;
        }
        long exponent = 0;
        bool exponent_digits = false;
        for (; index < length && IsDigit(text[index]); ++index) {
            if (exponent < 100000) exponent = exponent * 10 + (text[index] - '0');
            exponent_digits = true;
        }
        if (!exponent_digits) return false;
        decimal += exponent_negative ? -exponent : exponent;
    }
    if (index != length) return false;
    if (numerator.Zero()) {
        value = SignedZero(format, negative);
        return true;
    }
    if (dropped) {
        // Chiffre perdu : un 1 de plus en derniere position garde le sens de
        // l'arrondi (le reste est non nul).
        numerator.MultiplySmall(10);
        numerator.AddSmall(1);
        --decimal;
    }
    if (decimal > 5200) {
        value = Infinity(format, negative);
        return true;
    }
    if (decimal < -5300) {
        value = SignedZero(format, negative);
        return true;
    }
    denominator.Set(1);
    if (decimal >= 0) numerator.MultiplyPow10(static_cast<std::uint32_t>(decimal));
    else denominator.MultiplyPow10(static_cast<std::uint32_t>(-decimal));
    // Quotient de 126 a 127 bits : de quoi arrondir correctement.
    const int shift = 126 - (static_cast<int>(numerator.Bits()) - static_cast<int>(denominator.Bits()));
    if (shift > 0) numerator.ShiftLeft(static_cast<std::uint32_t>(shift));
    else denominator.ShiftLeft(static_cast<std::uint32_t>(-shift));
    if (numerator.Overflow() || denominator.Overflow()) return false;
    const Uint128 quotient = DivideBig(numerator, denominator, scratch);
    value = Pack(format, negative, LEAD - shift, quotient, !numerator.Zero());
    return true;
}

std::size_t Format(Float format, Uint128 value, char* out, std::size_t capacity) {
    const Unpacked unpacked = Unpack(format, value);
    const char* special = nullptr;
    switch (unpacked.kind) {
    case Class::Nan: special = "nan"; break;
    case Class::Infinite: special = unpacked.negative ? "-inf" : "inf"; break;
    case Class::Zero: special = unpacked.negative ? "-0.0" : "0.0"; break;
    default: break;
    }
    if (special != nullptr) {
        std::size_t length = 0;
        for (const char* cursor = special; *cursor != '\0'; ++cursor) length = Emit(out, capacity, length, *cursor);
        return Terminate(out, capacity, length);
    }
    const std::uint32_t maximum = FormatOf(format).digits;
    char candidate[80]{};
    for (std::uint32_t precision = 1; precision <= maximum; ++precision) {
        Uint128 digits = 0;
        int exponent = 0;
        if (!Digits(unpacked, format, precision, digits, exponent)) break;
        const std::size_t length = WriteDecimal(unpacked.negative, digits, exponent, candidate, sizeof candidate);
        Uint128 back = 0;
        if (precision == maximum || (Parse(format, candidate, length, back) && back == value)) {
            std::size_t written = 0;
            for (std::size_t index = 0; index < length; ++index) written = Emit(out, capacity, written, candidate[index]);
            return Terminate(out, capacity, written);
        }
    }
    return Terminate(out, capacity, 0);
}

} /* namespace aura::shell::lang::num */
