/**
 * @file number.cpp
 * @brief Nombres types d'Aura Shell (voir number.hpp).
 */

#include "shell/lang/number.hpp"

namespace aura::shell::lang {

namespace {

    using num::Int128;
    using num::Uint128;
    using Error = aura::kernel::lib::BasicText<96>;

    constexpr Uint128 ONE = 1;

    struct KindEntry {
        const char* name;
        ValueKind kind;
    };

    constexpr KindEntry KIND_NAMES[] = {
        {"int8", ValueKind::Int8},       {"int16", ValueKind::Int16},     {"int32", ValueKind::Int32},
        {"int64", ValueKind::Int},       {"int128", ValueKind::Int128},   {"uint8", ValueKind::Uint8},
        {"uint16", ValueKind::Uint16},   {"uint32", ValueKind::Uint32},   {"uint64", ValueKind::Uint64},
        {"uint128", ValueKind::Uint128}, {"float8", ValueKind::Float8},   {"float16", ValueKind::Float16},
        {"float32", ValueKind::Float32}, {"float64", ValueKind::Float64}, {"float128", ValueKind::Float128},
        // Alias courts (Zig) et types par defaut.
        {"i8", ValueKind::Int8},         {"i16", ValueKind::Int16},       {"i32", ValueKind::Int32},
        {"i64", ValueKind::Int},         {"i128", ValueKind::Int128},     {"u8", ValueKind::Uint8},
        {"u16", ValueKind::Uint16},      {"u32", ValueKind::Uint32},      {"u64", ValueKind::Uint64},
        {"u128", ValueKind::Uint128},    {"f8", ValueKind::Float8},       {"f16", ValueKind::Float16},
        {"f32", ValueKind::Float32},     {"f64", ValueKind::Float64},     {"f128", ValueKind::Float128},
        {"int", ValueKind::Int},         {"uint", ValueKind::Uint64},     {"float", ValueKind::Float64},
    };

    [[nodiscard]] Uint128 Combine(Value value) {
        return (static_cast<Uint128>(static_cast<std::uint64_t>(value.high)) << 64) |
               static_cast<std::uint64_t>(value.number);
    }

    /// Plus grande magnitude representable (positive, puis negative).
    [[nodiscard]] Uint128 PositiveLimit(ValueKind kind) {
        const std::uint32_t bits = NumberBits(kind);
        if (IsUnsignedKind(kind)) return bits >= 128 ? ~Uint128{0} : (ONE << bits) - 1;
        return (ONE << (bits - 1)) - 1;
    }

    [[nodiscard]] Uint128 NegativeLimit(ValueKind kind) {
        if (IsUnsignedKind(kind)) return 0;
        return ONE << (NumberBits(kind) - 1);
    }

    /// `small` tient toujours dans `big` (elargissement sans perte).
    [[nodiscard]] bool Includes(ValueKind big, ValueKind small) {
        if (IsIntegerKind(big) && IsIntegerKind(small)) {
            if (IsUnsignedKind(big) == IsUnsignedKind(small)) return NumberBits(small) <= NumberBits(big);
            return IsUnsignedKind(small) && NumberBits(small) < NumberBits(big);
        }
        if (IsFloatKind(big) && IsFloatKind(small)) return NumberBits(small) <= NumberBits(big);
        return false;
    }

    void Describe(Error& error, const char* before, ValueKind kind, const char* after) {
        error.Assign(before);
        error.Append(NumberKindName(kind));
        error.Append(after);
    }

    [[nodiscard]] int CompareWide(WideInteger left, WideInteger right) {
        const bool left_negative = left.negative && left.magnitude != 0;
        const bool right_negative = right.negative && right.magnitude != 0;
        if (left_negative != right_negative) return left_negative ? -1 : 1;
        if (left.magnitude == right.magnitude) return 0;
        const bool smaller = left.magnitude < right.magnitude;
        return smaller != left_negative ? -1 : 1;
    }

    [[nodiscard]] Int128 ToSigned(WideInteger value) {
        return value.negative ? static_cast<Int128>(~value.magnitude + 1) : static_cast<Int128>(value.magnitude);
    }

    [[nodiscard]] WideInteger FromSigned(Int128 value) {
        WideInteger result;
        result.negative = value < 0;
        result.magnitude = value < 0 ? ~static_cast<Uint128>(value) + 1 : static_cast<Uint128>(value);
        return result;
    }

    /// Valeur en float128 (exacte pour les decimaux, arrondie au-dela de
    /// 2^113 pour les entiers).
    [[nodiscard]] Uint128 AsFloat128(Value value) {
        if (IsFloatKind(value.kind)) return num::Convert(FloatFormatOf(value.kind), num::Float::F128, FloatBits(value));
        const WideInteger integer = IntegerOf(value);
        return num::FromInteger(num::Float::F128, integer.magnitude, integer.negative);
    }

    [[nodiscard]] bool IntegerArithmetic(TokenType op, ValueKind kind, WideInteger left, WideInteger right,
                                         WideInteger& result, Error& error) {
        const bool is_unsigned = IsUnsignedKind(kind);
        const auto overflow = [&error, kind]() {
            Describe(error, "depassement d'entier (", kind, ")");
            return false;
        };
        if (is_unsigned) {
            const Uint128 x = left.magnitude;
            const Uint128 y = right.magnitude;
            Uint128 value = 0;
            switch (op) {
            case TokenType::Plus:
                value = x + y;
                if (value < x) return overflow();
                break;
            case TokenType::Minus:
                if (x < y) return overflow();
                value = x - y;
                break;
            case TokenType::Star:
                if (num::MultiplyOverflowUnsigned(x, y, value)) return overflow();
                break;
            case TokenType::Slash:
            case TokenType::Percent: {
                if (y == 0) {
                    error.Assign(op == TokenType::Slash ? "division par zero" : "modulo par zero");
                    return false;
                }
                Uint128 rest = 0;
                const Uint128 quotient = num::DivideUnsigned(x, y, rest);
                value = op == TokenType::Slash ? quotient : rest;
                break;
            }
            case TokenType::PowBinary: {
                value = 1;
                Uint128 base = x;
                Uint128 exponent = y;
                while (exponent != 0) {
                    if ((exponent & 1) != 0 && num::MultiplyOverflowUnsigned(value, base, value)) return overflow();
                    exponent >>= 1;
                    if (exponent != 0 && num::MultiplyOverflowUnsigned(base, base, base)) return overflow();
                }
                break;
            }
            case TokenType::XorBinary: value = x ^ y; break;
            default: error.Assign("operateur inconnu"); return false;
            }
            result = WideInteger{false, value};
        } else {
            const Int128 x = ToSigned(left);
            const Int128 y = ToSigned(right);
            Int128 value = 0;
            switch (op) {
            case TokenType::Plus: {
                value = static_cast<Int128>(static_cast<Uint128>(x) + static_cast<Uint128>(y));
                if ((x > 0 && y > 0 && value < 0) || (x < 0 && y < 0 && value >= 0)) return overflow();
                break;
            }
            case TokenType::Minus: {
                value = static_cast<Int128>(static_cast<Uint128>(x) - static_cast<Uint128>(y));
                if ((x >= 0 && y < 0 && value < 0) || (x < 0 && y > 0 && value >= 0)) return overflow();
                break;
            }
            case TokenType::Star:
                if (num::MultiplyOverflowSigned(x, y, value)) return overflow();
                break;
            case TokenType::Slash:
            case TokenType::Percent: {
                if (y == 0) {
                    error.Assign(op == TokenType::Slash ? "division par zero" : "modulo par zero");
                    return false;
                }
                Int128 quotient = 0;
                Int128 rest = 0;
                if (!num::DivideSigned(x, y, quotient, rest)) {
                    // MIN / -1 deborde ; MIN % -1 vaut 0.
                    if (op == TokenType::Slash) return overflow();
                    rest = 0;
                }
                value = op == TokenType::Slash ? quotient : rest;
                break;
            }
            case TokenType::PowBinary: {
                if (y < 0) {
                    error.Assign("puissance entiere positive attendue");
                    return false;
                }
                value = 1;
                Int128 base = x;
                Int128 exponent = y;
                while (exponent != 0) {
                    if ((exponent & 1) != 0 && num::MultiplyOverflowSigned(value, base, value)) return overflow();
                    exponent >>= 1;
                    if (exponent != 0 && num::MultiplyOverflowSigned(base, base, base)) return overflow();
                }
                break;
            }
            case TokenType::XorBinary: value = x ^ y; break;
            default: error.Assign("operateur inconnu"); return false;
            }
            result = FromSigned(value);
        }
        if (!Fits(kind, result)) return overflow();
        return true;
    }

} /* namespace */

const char* NumberKindName(ValueKind kind) {
    for (const KindEntry& entry : KIND_NAMES) {
        if (entry.kind == kind) return entry.name;
    }
    return "nombre";
}

bool NumberKindFromName(aura::kernel::lib::StringView name, ValueKind& kind) {
    for (const KindEntry& entry : KIND_NAMES) {
        if (name == aura::kernel::lib::StringView{entry.name}) {
            kind = entry.kind;
            return true;
        }
    }
    return false;
}

num::Float FloatFormatOf(ValueKind kind) {
    switch (kind) {
    case ValueKind::Float8: return num::Float::F8;
    case ValueKind::Float16: return num::Float::F16;
    case ValueKind::Float32: return num::Float::F32;
    case ValueKind::Float128: return num::Float::F128;
    default: return num::Float::F64;
    }
}

Uint128 FloatBits(Value value) {
    if (value.kind == ValueKind::Float128) return Combine(value);
    return static_cast<std::uint64_t>(value.number);
}

Value MakeFloat(ValueKind kind, Uint128 bits) {
    Value value = Value::Make(kind, 0, 0, static_cast<std::int64_t>(static_cast<std::uint64_t>(bits)));
    if (kind == ValueKind::Float128) value.high = static_cast<std::int64_t>(static_cast<std::uint64_t>(bits >> 64));
    return value;
}

WideInteger IntegerOf(Value value) {
    WideInteger result;
    if (value.kind == ValueKind::Int128 || value.kind == ValueKind::Uint128) {
        const Uint128 bits = Combine(value);
        if (value.kind == ValueKind::Int128 && (bits >> 127) != 0) {
            result.negative = true;
            result.magnitude = ~bits + 1;
        } else {
            result.magnitude = bits;
        }
        return result;
    }
    if (IsUnsignedKind(value.kind)) {
        result.magnitude = static_cast<std::uint64_t>(value.number);
        return result;
    }
    if (value.number < 0) {
        result.negative = true;
        result.magnitude = ~static_cast<std::uint64_t>(value.number) + 1u;
    } else {
        result.magnitude = static_cast<std::uint64_t>(value.number);
    }
    return result;
}

bool Fits(ValueKind kind, WideInteger value) {
    if (value.magnitude == 0) return true;
    return value.negative ? value.magnitude <= NegativeLimit(kind) : value.magnitude <= PositiveLimit(kind);
}

Value MakeInteger(ValueKind kind, WideInteger integer) {
    const Uint128 bits = integer.negative ? ~integer.magnitude + 1 : integer.magnitude;
    Value value = Value::Make(kind, 0, 0, static_cast<std::int64_t>(static_cast<std::uint64_t>(bits)));
    if (kind == ValueKind::Int128 || kind == ValueKind::Uint128) {
        value.high = static_cast<std::int64_t>(static_cast<std::uint64_t>(bits >> 64));
    }
    return value;
}

bool CommonKind(ValueKind left, ValueKind right, ValueKind& common) {
    if (left == right) {
        common = left;
        return true;
    }
    const bool left_float = IsFloatKind(left);
    const bool right_float = IsFloatKind(right);
    if (left_float != right_float) {
        common = left_float ? left : right;
        return true;
    }
    // Le type par defaut (litteral) rejoint l'autre.
    const ValueKind fallback = left_float ? ValueKind::Float64 : ValueKind::Int;
    if (left == fallback) {
        common = right;
        return true;
    }
    if (right == fallback) {
        common = left;
        return true;
    }
    if (Includes(left, right)) {
        common = left;
        return true;
    }
    if (Includes(right, left)) {
        common = right;
        return true;
    }
    return false;
}

bool ConvertNumber(Value value, ValueKind target, Conversion mode, Value& result, Error& error) {
    if (value.kind == target) {
        result = value;
        return true;
    }
    const bool is_explicit = mode == Conversion::Explicit;
    if (!IsNumberKind(value.kind)) {
        if (is_explicit && value.kind == ValueKind::Bool) {
            const Value integer = Value::Int(value.number != 0 ? 1 : 0);
            return ConvertNumber(integer, target, mode, result, error);
        }
        error.Assign("nombre attendu");
        return false;
    }
    const auto lossy = [&]() {
        error.Assign("conversion ");
        error.Append(NumberKindName(value.kind));
        error.Append(" vers ");
        error.Append(NumberKindName(target));
        error.Append(" avec perte : ecrivez ");
        error.Append(NumberKindName(target));
        error.Append("(x)");
        return false;
    };
    if (IsIntegerKind(value.kind)) {
        const WideInteger integer = IntegerOf(value);
        if (IsIntegerKind(target)) {
            if (!is_explicit && value.kind != ValueKind::Int && !Includes(target, value.kind)) return lossy();
            if (!Fits(target, integer)) {
                char text[48]{};
                const bool negative = integer.negative && integer.magnitude != 0;
                if (negative) text[0] = '-';
                (void)num::FormatUnsigned(integer.magnitude, text + (negative ? 1 : 0), sizeof text - 1);
                error.Assign(text);
                error.Append(" ne tient pas dans ");
                error.Append(NumberKindName(target));
                return false;
            }
            result = MakeInteger(target, integer);
            return true;
        }
        const num::Float format = FloatFormatOf(target);
        const Uint128 bits = num::FromInteger(format, integer.magnitude, integer.negative);
        if (!is_explicit) {
            bool negative = false;
            Uint128 back = 0;
            if (!num::ToInteger(format, bits, negative, back) || back != integer.magnitude ||
                (back != 0 && negative != integer.negative)) {
                return lossy();
            }
        }
        result = MakeFloat(target, bits);
        return true;
    }
    // Source decimale.
    const num::Float from = FloatFormatOf(value.kind);
    const Uint128 bits = FloatBits(value);
    if (IsFloatKind(target)) {
        if (!is_explicit && value.kind != ValueKind::Float64 && !Includes(target, value.kind)) return lossy();
        result = MakeFloat(target, num::Convert(from, FloatFormatOf(target), bits));
        return true;
    }
    if (!is_explicit) {
        error.Assign("decimal vers entier : ecrivez ");
        error.Append(NumberKindName(target));
        error.Append("(x) (troncature vers zero)");
        return false;
    }
    WideInteger integer;
    if (!num::ToInteger(from, bits, integer.negative, integer.magnitude)) {
        error.Assign("conversion d'un decimal non fini (nan, inf) en entier");
        return false;
    }
    if (!Fits(target, integer)) {
        Describe(error, "valeur hors de portee de ", target, "");
        return false;
    }
    result = MakeInteger(target, integer);
    return true;
}

bool NumberArithmetic(TokenType op, Value left, Value right, Value& result, Error& error) {
    ValueKind kind = ValueKind::Int;
    if (!CommonKind(left.kind, right.kind, kind)) {
        error.Assign("types numeriques incompatibles : ");
        error.Append(NumberKindName(left.kind));
        error.Append(" et ");
        error.Append(NumberKindName(right.kind));
        error.Append(" (convertissez explicitement)");
        return false;
    }
    Value x;
    Value y;
    if (!ConvertNumber(left, kind, Conversion::Implicit, x, error) ||
        !ConvertNumber(right, kind, Conversion::Implicit, y, error)) {
        return false;
    }
    if (IsIntegerKind(kind)) {
        WideInteger value;
        if (!IntegerArithmetic(op, kind, IntegerOf(x), IntegerOf(y), value, error)) return false;
        result = MakeInteger(kind, value);
        return true;
    }
    const num::Float format = FloatFormatOf(kind);
    Uint128 bits = 0;
    switch (op) {
    case TokenType::Plus: bits = num::Add(format, FloatBits(x), FloatBits(y)); break;
    case TokenType::Minus: bits = num::Subtract(format, FloatBits(x), FloatBits(y)); break;
    case TokenType::Star: bits = num::Multiply(format, FloatBits(x), FloatBits(y)); break;
    case TokenType::Slash: bits = num::Divide(format, FloatBits(x), FloatBits(y)); break;
    default:
        error.Assign("operation non definie sur les decimaux (+ - * / seulement)");
        return false;
    }
    result = MakeFloat(kind, bits);
    return true;
}

bool NumberCompare(Value left, Value right, int& order, Error& error) {
    (void)error;
    if (IsIntegerKind(left.kind) && IsIntegerKind(right.kind)) {
        // Comparaison mathematique : jamais de conversion necessaire.
        order = CompareWide(IntegerOf(left), IntegerOf(right));
        return true;
    }
    order = num::Compare(num::Float::F128, AsFloat128(left), AsFloat128(right));
    return true;
}

bool NumberNegate(Value value, Value& result, Error& error) {
    if (IsFloatKind(value.kind)) {
        result = MakeFloat(value.kind, num::Negate(FloatFormatOf(value.kind), FloatBits(value)));
        return true;
    }
    WideInteger integer = IntegerOf(value);
    integer.negative = !integer.negative;
    if (!Fits(value.kind, integer)) {
        Describe(error, "depassement d'entier (", value.kind, ")");
        return false;
    }
    result = MakeInteger(value.kind, integer);
    return true;
}

bool NumbersEqual(Value left, Value right) {
    int order = 0;
    Error ignored;
    return NumberCompare(left, right, order, ignored) && order == 0;
}

bool NumberTruthy(Value value) {
    if (IsFloatKind(value.kind)) {
        const num::Float format = FloatFormatOf(value.kind);
        const Uint128 bits = FloatBits(value);
        return !num::IsZero(format, bits) && !num::IsNan(format, bits);
    }
    return IntegerOf(value).magnitude != 0;
}

void FormatNumber(Value value, aura::kernel::lib::BasicText<256>& output) {
    char text[96]{};
    if (IsFloatKind(value.kind)) {
        (void)num::Format(FloatFormatOf(value.kind), FloatBits(value), text, sizeof text);
    } else {
        const WideInteger integer = IntegerOf(value);
        if (integer.negative && integer.magnitude != 0) {
            text[0] = '-';
            (void)num::FormatUnsigned(integer.magnitude, text + 1, sizeof text - 1);
        } else {
            (void)num::FormatUnsigned(integer.magnitude, text, sizeof text);
        }
    }
    output.Append(text);
}

bool ParseNumber(aura::kernel::lib::StringView text, ValueKind target, Value& result, Error& error) {
    std::size_t start = 0;
    std::size_t end = text.Size();
    while (start < end && (text[start] == ' ' || text[start] == '\t' || text[start] == '\n')) ++start;
    while (end > start && (text[end - 1] == ' ' || text[end - 1] == '\t' || text[end - 1] == '\n')) --end;
    const aura::kernel::lib::StringView trimmed = text.Sub(start, end - start);
    if (IsFloatKind(target)) {
        Uint128 bits = 0;
        if (!num::Parse(FloatFormatOf(target), trimmed.Data(), trimmed.Size(), bits)) {
            Describe(error, "nombre decimal invalide pour ", target, "");
            return false;
        }
        result = MakeFloat(target, bits);
        return true;
    }
    WideInteger integer;
    std::size_t offset = 0;
    if (trimmed.Size() != 0 && (trimmed[0] == '-' || trimmed[0] == '+')) {
        integer.negative = trimmed[0] == '-';
        offset = 1;
    }
    if (!num::ParseUnsigned(trimmed.Data() + offset, trimmed.Size() - offset, integer.magnitude)) {
        Describe(error, "nombre entier invalide pour ", target, "");
        return false;
    }
    if (!Fits(target, integer)) {
        Describe(error, "valeur hors de portee de ", target, "");
        return false;
    }
    result = MakeInteger(target, integer);
    return true;
}

} /* namespace aura::shell::lang */
