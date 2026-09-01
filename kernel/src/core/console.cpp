#include "kernel/console.hpp"

#include "kernel/memory.hpp"
#include "kernel/string.hpp"

namespace kernel::Console {

namespace {

    /// Longueur maximale d'un entier converti (64 bits en base 2 non gère -> base 8).
    constexpr std::size_t MAX_DIGITS = 24;

    /// Longueurs d'entier reconnues par le formateur.
    enum class Length { Int, Long, LongLong, Size };

    void PutRepeated(char character, int count) {
        for (int index = 0; index < count; ++index) {
            HAL::Console::PutChar(character);
        }
    }

    /**
     * @brief Convertit `value` en base `base` dans `buffer` et renvoie le debut
     *        de la representation (le remplissage se fait de droite a gauche).
     */
    const char* FormatUnsigned(std::uint64_t value, unsigned base, bool uppercase,
                               char (&buffer)[MAX_DIGITS], std::size_t& length) {
        const char* const digits = uppercase ? "0123456789ABCDEF" : "0123456789abcdef";

        std::size_t index = MAX_DIGITS;
        do {
            buffer[--index] = digits[value % base];
            value /= base;
        } while (value != 0 && index > 0);

        length = MAX_DIGITS - index;
        return &buffer[index];
    }

    /// Drapeaux reconnus devant la largeur d'un spécificateur.
    struct Flags {
        bool left_align = false;  ///< '-' : remplissage a droite
        bool zero_pad   = false;  ///< '0' : remplissage par des zeros
    };

    void EmitPadded(const char* text, std::size_t length, int width, Flags flags,
                    bool negative) {
        int padding = width - static_cast<int>(length) - (negative ? 1 : 0);

        // Aligner a gauche exclut le remplissage par des zeros : « 42000 » ne
        // serait pas la meme valeur que « 42 ».
        if (flags.left_align) {
            if (negative) {
                HAL::Console::PutChar('-');
            }
            HAL::Console::Write(text, length);
            if (padding > 0) {
                PutRepeated(' ', padding);
            }
            return;
        }

        if (negative && flags.zero_pad) {
            HAL::Console::PutChar('-');
        }
        if (padding > 0) {
            PutRepeated(flags.zero_pad ? '0' : ' ', padding);
        }
        if (negative && !flags.zero_pad) {
            HAL::Console::PutChar('-');
        }

        HAL::Console::Write(text, length);
    }

} /* namespace */

void Print(const char* text) {
    HAL::Console::WriteString(text);
}

void PrintLine(const char* text) {
    HAL::Console::WriteString(text);
    HAL::Console::PutChar('\n');
}

void VPrintf(const char* format, va_list arguments) {
    if (format == nullptr) {
        return;
    }

    for (const char* cursor = format; *cursor != '\0'; ++cursor) {
        if (*cursor != '%') {
            HAL::Console::PutChar(*cursor);
            continue;
        }

        ++cursor;
        if (*cursor == '\0') {
            break;
        }

        // --- Drapeaux et largeur ---
        // Les drapeaux peuvent se cumuler et se presenter dans n'importe quel
        // ordre. Les reconnaitre est necessaire, pas facultatif : un drapeau non
        // consomme serait pris pour un specificateur, et l'argument
        // correspondant ne serait jamais lu — decalant tous les suivants.
        Flags flags;
        for (bool parsing = true; parsing;) {
            switch (*cursor) {
            case '-': flags.left_align = true; ++cursor; break;
            case '0': flags.zero_pad   = true; ++cursor; break;
            default:  parsing          = false;          break;
            }
        }

        int width = 0;
        while (*cursor >= '0' && *cursor <= '9') {
            width = width * 10 + (*cursor - '0');
            ++cursor;
        }

        // --- Longueur de l'argument ---
        Length length_modifier = Length::Int;
        if (*cursor == 'z') {
            length_modifier = Length::Size;
            ++cursor;
        } else if (*cursor == 'l') {
            ++cursor;
            if (*cursor == 'l') {
                length_modifier = Length::LongLong;
                ++cursor;
            } else {
                length_modifier = Length::Long;
            }
        }

        char        digits_buffer[MAX_DIGITS];
        std::size_t digits_length = 0;

        switch (*cursor) {
        case 'c': {
            const auto character = static_cast<char>(va_arg(arguments, int));
            HAL::Console::PutChar(character);
            break;
        }

        case 's': {
            const char* text = va_arg(arguments, const char*);
            if (text == nullptr) {
                text = "(null)";
            }
            EmitPadded(text, strlen(text), width, flags, false);
            break;
        }

        case 'd':
        case 'i': {
            std::int64_t value = 0;
            switch (length_modifier) {
            case Length::Int:      value = va_arg(arguments, int);          break;
            case Length::Long:     value = va_arg(arguments, long);         break;
            case Length::LongLong: value = va_arg(arguments, long long);    break;
            // %zd designe le type signe correspondant a size_t : la
            // conversion est voulue, et c'est bien un entier signe qui a ete
            // transmis par l'appelant.
            case Length::Size:
                value = static_cast<std::int64_t>(va_arg(arguments, std::size_t));
                break;
            }

            const bool negative = value < 0;
            // Passer par le type non signe evite le debordement sur INT64_MIN.
            const auto magnitude = negative
                ? (~static_cast<std::uint64_t>(value) + 1u)
                : static_cast<std::uint64_t>(value);

            const char* text = FormatUnsigned(magnitude, 10, false, digits_buffer,
                                              digits_length);
            EmitPadded(text, digits_length, width, flags, negative);
            break;
        }

        case 'u':
        case 'x':
        case 'X': {
            std::uint64_t value = 0;
            switch (length_modifier) {
            case Length::Int:      value = va_arg(arguments, unsigned int);       break;
            case Length::Long:     value = va_arg(arguments, unsigned long);      break;
            case Length::LongLong: value = va_arg(arguments, unsigned long long); break;
            case Length::Size:     value = va_arg(arguments, std::size_t);        break;
            }

            const unsigned base      = (*cursor == 'u') ? 10u : 16u;
            const bool     uppercase = (*cursor == 'X');

            const char* text = FormatUnsigned(value, base, uppercase, digits_buffer,
                                              digits_length);
            EmitPadded(text, digits_length, width, flags, false);
            break;
        }

        case 'p': {
            const auto value = reinterpret_cast<std::uint64_t>(va_arg(arguments, void*));
            const char* text = FormatUnsigned(value, 16, false, digits_buffer,
                                              digits_length);
            HAL::Console::WriteString("0x");
            EmitPadded(text, digits_length, 16, Flags{false, true}, false);
            break;
        }

        case '%':
            HAL::Console::PutChar('%');
            break;

        default:
            // Specificateur inconnu : on le restitue tel quel pour ne rien perdre.
            HAL::Console::PutChar('%');
            HAL::Console::PutChar(*cursor);
            break;
        }
    }
}

void Printf(const char* format, ...) {
    va_list arguments;
    va_start(arguments, format);
    VPrintf(format, arguments);
    va_end(arguments);
}

void SetColor(Color foreground, Color background) {
    HAL::Console::SetColor(foreground, background);
}

void Clear(void) {
    HAL::Console::Clear();
}

void Status(bool success, const char* label) {
    // Les appels sont qualifies : Color appartenant a HAL::Console, une
    // resolution par ADL rendrait HAL::Console::SetColor tout aussi candidate.
    HAL::Console::PutChar('[');
    kernel::Console::SetColor(success ? Color::LightGreen : Color::LightRed, Color::Black);
    Print(success ? "  OK  " : "FAILED");
    kernel::Console::SetColor(Color::LightGray, Color::Black);
    HAL::Console::PutChar(']');
    HAL::Console::PutChar(' ');
    PrintLine(label);
}

} /* namespace kernel::Console */
