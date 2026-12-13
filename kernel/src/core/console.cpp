#include "kernel/console.hpp"

#include "kernel/memory.hpp"
#include "kernel/string.hpp"
#include "kernel/terminal.hpp"
#include "memory/sync/lock_guard.hpp"
#include "memory/sync/spinlock.hpp"

namespace aura::kernel::Console {

namespace {
    memory::IrqSpinlock g_console_lock;
}

void SetColorImpl(Color foreground, Color background);
void VPrintfImpl(const char* format, va_list arguments);

namespace {

    /**
     * @brief Les trois portes par lesquelles ce fichier écrit.
     *
     * Tout passe par le moteur de terminal : c'est lui qui décode l'UTF-8, qui
     * interprète les séquences d'échappement pour l'écran texte, et qui
     * transmet les octets intacts au flux. Écrire directement dans la HAL
     * court-circuiterait le décodage, et les accents redeviendraient du
     * charabia sur l'écran.
     */
    void EmitBytes(const char* bytes, std::size_t length) {
        Terminal::Consume(bytes, length);
    }

    void Emit(char character) {
        Terminal::Consume(&character, 1);
    }

    void EmitString(const char* text) {
        if (text != nullptr) {
            Terminal::Consume(text, strlen(text));
        }
    }

    /**
     * @brief Émet la séquence ANSI correspondant à un couple de couleurs.
     *
     * Les codes ANSI ne suivent pas l'ordre du VGA : ANSI compte noir, rouge,
     * vert, jaune, bleu, magenta, cyan, blanc ; le VGA noir, bleu, vert, cyan,
     * rouge, magenta, brun, gris. Les envoyer sans traduire donnerait un
     * terminal aux couleurs permutées par rapport à l'écran texte.
     */
    void EmitAnsiColor(Color foreground, Color background) {
        // Index VGA -> index ANSI. La moitié claire (bit 3) se rend par les
        // codes 90..97, la sombre par 30..37.
        static constexpr std::uint8_t VGA_TO_ANSI[8] = {0, 4, 2, 6, 1, 5, 3, 7};
        const auto front = static_cast<std::uint8_t>(foreground);
        const auto back  = static_cast<std::uint8_t>(background);

        const unsigned front_code =
            (front & 0x8u ? 90u : 30u) + VGA_TO_ANSI[front & 0x7u];
        const unsigned back_code =
            (back & 0x8u ? 100u : 40u) + VGA_TO_ANSI[back & 0x7u];

        char sequence[16] = {};
        std::size_t length = 0;

        auto append = [&](unsigned value) {
            if (value >= 100) {
                sequence[length++] = static_cast<char>('0' + value / 100);
            }
            if (value >= 10) {
                sequence[length++] = static_cast<char>('0' + (value / 10) % 10);
            }
            sequence[length++] = static_cast<char>('0' + value % 10);
        };

        sequence[length++] = '\x1b';
        sequence[length++] = '[';
        append(front_code);
        sequence[length++] = ';';
        append(back_code);
        sequence[length++] = 'm';

        Terminal::Consume(sequence, length);
    }

    /// Longueur maximale d'un entier converti (64 bits en base 2 non géré -> base 8).
    constexpr std::size_t MAX_DIGITS = 24;

    /// Longueurs d'entier reconnues par le formateur.
    enum class Length { Int, Long, LongLong, Size };

    void PutRepeated(char character, int count) {
        for (int index = 0; index < count; ++index) {
            Emit(character);
        }
    }

    /**
     * @brief Convertit `value` en base `base` dans `buffer` et renvoie le début
     *        de la représentation (le remplissage se fait de droite à gauche).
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
        bool left_align = false; ///< '-' : remplissage à droite
        bool zero_pad   = false; ///< '0' : remplissage par des zéros
    };

    void EmitPadded(const char* text, std::size_t length, int width, Flags flags,
                    bool negative) {
        int padding = width - static_cast<int>(length) - (negative ? 1 : 0);

        // Aligner à gauche exclut le remplissage par des zéros : « 42000 » ne
        // serait pas la même valeur que « 42 ».
        if (flags.left_align) {
            if (negative) {
                Emit('-');
            }
            EmitBytes(text, length);
            if (padding > 0) {
                PutRepeated(' ', padding);
            }
            return;
        }

        if (negative && flags.zero_pad) {
            Emit('-');
        }
        if (padding > 0) {
            PutRepeated(flags.zero_pad ? '0' : ' ', padding);
        }
        if (negative && !flags.zero_pad) {
            Emit('-');
        }

        EmitBytes(text, length);
    }

} /* namespace */

void Print(const char* text) {
    const memory::LockGuard guard(g_console_lock);
    EmitString(text);
}

void PrintLine(const char* text) {
    const memory::LockGuard guard(g_console_lock);
    EmitString(text);
    Emit('\n');
}

void VPrintfImpl(const char* format, va_list arguments) {
    if (format == nullptr) {
        return;
    }

    for (const char* cursor = format; *cursor != '\0'; ++cursor) {
        if (*cursor != '%') {
            Emit(*cursor);
            continue;
        }

        ++cursor;
        if (*cursor == '\0') {
            break;
        }

        // --- Drapeaux et largeur ---
        // Les drapeaux peuvent se cumuler et se présenter dans n'importe quel
        // ordre. Les reconnaître est nécessaire, pas facultatif : un drapeau non
        // consommé serait pris pour un spécificateur, et l'argument
        // correspondant ne serait jamais lu — décalant tous les suivants.
        Flags flags;
        for (bool parsing = true; parsing;) {
            switch (*cursor) {
            case '-': flags.left_align = true; ++cursor; break;
            case '0': flags.zero_pad   = true; ++cursor; break;
            default:  parsing          = false; break;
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

        char digits_buffer[MAX_DIGITS];
        std::size_t digits_length = 0;

        switch (*cursor) {
        case 'c': {
            const auto character = static_cast<char>(va_arg(arguments, int));
            Emit(character);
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
            case Length::Int:      value = va_arg(arguments, int); break;
            case Length::Long:     value = va_arg(arguments, long); break;
            case Length::LongLong: value = va_arg(arguments, long long); break;
            // %zd désigne le type signé correspondant à size_t : la
            // conversion est voulue, et c'est bien un entier signé qui a été
            // transmis par l'appelant.
            case Length::Size:
                value = static_cast<std::int64_t>(va_arg(arguments, std::size_t));
                break;
            }

            const bool negative = value < 0;
            // Passer par le type non signé évite le débordement sur INT64_MIN.
            const auto magnitude = negative ? (~static_cast<std::uint64_t>(value) + 1u)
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
            case Length::Int:      value = va_arg(arguments, unsigned int); break;
            case Length::Long:     value = va_arg(arguments, unsigned long); break;
            case Length::LongLong: value = va_arg(arguments, unsigned long long); break;
            case Length::Size:     value = va_arg(arguments, std::size_t); break;
            }

            const unsigned base = (*cursor == 'u') ? 10u : 16u;
            const bool uppercase = (*cursor == 'X');

            const char* text = FormatUnsigned(value, base, uppercase, digits_buffer,
                                              digits_length);
            EmitPadded(text, digits_length, width, flags, false);
            break;
        }

        case 'p': {
            const auto value = reinterpret_cast<std::uint64_t>(va_arg(arguments, void*));
            const char* text = FormatUnsigned(value, 16, false, digits_buffer,
                                              digits_length);
            EmitString("0x");
            EmitPadded(text, digits_length, 16, Flags{false, true}, false);
            break;
        }

        case '%':
            Emit('%');
            break;

        default:
            // Spécificateur inconnu : on le restitue tel quel pour ne rien perdre.
            Emit('%');
            Emit(*cursor);
            break;
        }
    }
}

void VPrintf(const char* format, va_list arguments) {
    const memory::LockGuard guard(g_console_lock);
    VPrintfImpl(format, arguments);
}

void Printf(const char* format, ...) {
    va_list arguments;
    va_start(arguments, format);
    VPrintf(format, arguments);
    va_end(arguments);
}

void SetColorImpl(Color foreground, Color background) {
    // Deux effets pour un seul appel, et c'est voulu : la séquence ANSI part
    // dans le flux — où un vrai terminal la rend bien mieux que nous — pendant
    // que le moteur retient l'attribut pour les cellules de l'écran texte.
    Terminal::SetColor(foreground, background);
    EmitAnsiColor(foreground, background);
}

void SetColor(Color foreground, Color background) {
    const memory::LockGuard guard(g_console_lock);
    SetColorImpl(foreground, background);
}

void Clear(void) {
    // `ESC [ 2 J` efface, `ESC [ H` ramène en haut à gauche. Le moteur les
    // interprète pour la matrice, le terminal les reçoit tels quels.
    const memory::LockGuard guard(g_console_lock);
    EmitString("\x1b[2J\x1b[H");
}

ConsoleResult<void> Init(void) {
    return Terminal::Initialise();
}

ConsoleResult<HAL::Console::Size> Size(void) {
    return Terminal::Size();
}

ConsoleResult<void> MoveTo(std::uint16_t row, std::uint16_t column) {
    // Le moteur bouge son curseur, et la séquence part dans le flux pour que le
    // terminal suive. Sans elle, l'écran texte et le terminal divergeraient dès
    // le premier déplacement.
    const auto moved = Terminal::MoveTo(row, column);
    if (moved.IsError()) {
        return moved;
    }

    // Les coordonnées ANSI comptent à partir de un.
    Printf("\x1b[%u;%uH", static_cast<unsigned>(row) + 1u,
           static_cast<unsigned>(column) + 1u);
    return lib::Ok<void>{};
}

void Status(bool success, const char* label) {
    const memory::LockGuard guard(g_console_lock);
    Emit('[');
    SetColorImpl(success ? Color::LightGreen : Color::LightRed, Color::Black);
    EmitString(success ? "  OK  " : "FAILED");
    SetColorImpl(Color::LightGray, Color::Black);
    Emit(']');
    Emit(' ');
    EmitString(label);
    Emit('\n');
}

namespace {

    /// Les six glyphes qui composent un cadre, dans un style donné.
    struct BoxGlyphs {
        const char* top_left;
        const char* top_right;
        const char* bottom_left;
        const char* bottom_right;
        const char* horizontal;
        const char* vertical;
    };

    /**
     * @brief Glyphes de chaque style, en UTF-8.
     *
     * Ils viennent du bloc *Box Drawing* d'Unicode et s'affichent fidèlement des
     * deux côtés : un terminal moderne les rend tels quels, et la page de code
     * 437 de l'écran VGA les possède tous. C'est l'une des rares choses qu'elle
     * fait mieux que l'ASCII — un cadre en `+---+` se lit toujours comme un
     * pis-aller.
     */
    [[nodiscard]] BoxGlyphs GlyphsFor(BoxStyle style) {
        switch (style) {
        case BoxStyle::Double:
            return {"\u2554", "\u2557", "\u255A", "\u255D", "\u2550", "\u2551"};
        case BoxStyle::Heavy:
            // Pas de vrai trait épais dans la page 437 : on emploie ses blocs,
            // qui donnent un cadre plein très lisible.
            return {"\u259B", "\u259C", "\u2599", "\u259F", "\u2580", "\u258C"};
        case BoxStyle::Light:
        default:
            return {"\u250C", "\u2510", "\u2514", "\u2518", "\u2500", "\u2502"};
        }
    }

    /// Vérifie qu'un rectangle tient dans l'écran, et rend ses dimensions.
    [[nodiscard]] ConsoleResult<HAL::Console::Size> CheckRectangle(
        std::uint16_t row, std::uint16_t column, std::uint16_t height,
        std::uint16_t width) {
        const auto size = Terminal::Size();
        if (size.IsError()) {
            return lib::Err(size.Error());
        }

        const std::uint32_t last_row    = static_cast<std::uint32_t>(row) + height;
        const std::uint32_t last_column = static_cast<std::uint32_t>(column) + width;

        if (last_row > size.Value().rows || last_column > size.Value().columns) {
            return lib::Err(ConsoleError::OutOfBounds);
        }
        return lib::Ok(size.Value());
    }

    /// Écrit un glyphe à une position, sans déplacer le curseur logique ensuite.
    void PutAt(std::uint16_t row, std::uint16_t column, const char* glyph) {
        if (Terminal::MoveTo(row, column).IsOk()) {
            EmitString(glyph);
        }
    }

} /* namespace */

ConsoleResult<void> HorizontalLine(std::uint16_t row, std::uint16_t column,
                                   std::uint16_t length, BoxStyle style) {
    const auto checked = CheckRectangle(row, column, 1, length);
    if (checked.IsError()) {
        return lib::Err(checked.Error());
    }

    const BoxGlyphs glyphs = GlyphsFor(style);
    for (std::uint16_t offset = 0; offset < length; ++offset) {
        PutAt(row, static_cast<std::uint16_t>(column + offset), glyphs.horizontal);
    }
    return lib::Ok<void>{};
}

ConsoleResult<void> VerticalLine(std::uint16_t row, std::uint16_t column,
                                 std::uint16_t length, BoxStyle style) {
    const auto checked = CheckRectangle(row, column, length, 1);
    if (checked.IsError()) {
        return lib::Err(checked.Error());
    }

    const BoxGlyphs glyphs = GlyphsFor(style);
    for (std::uint16_t offset = 0; offset < length; ++offset) {
        PutAt(static_cast<std::uint16_t>(row + offset), column, glyphs.vertical);
    }
    return lib::Ok<void>{};
}

ConsoleResult<void> Fill(std::uint16_t row, std::uint16_t column,
                         std::uint16_t height, std::uint16_t width,
                         char32_t codepoint) {
    const auto checked = CheckRectangle(row, column, height, width);
    if (checked.IsError()) {
        return lib::Err(checked.Error());
    }

    // Le point de code est réencodé en UTF-8 : c'est la forme que le moteur
    // consomme, et la seule que le flux me prenne.
    char utf8[5] = {};
    std::size_t length = 0;

    if (codepoint < 0x80) {
        utf8[length++] = static_cast<char>(codepoint);
    } else if (codepoint < 0x800) {
        utf8[length++] = static_cast<char>(0xC0 | (codepoint >> 6));
        utf8[length++] = static_cast<char>(0x80 | (codepoint & 0x3F));
    } else if (codepoint < 0x1'0000) {
        utf8[length++] = static_cast<char>(0xE0 | (codepoint >> 12));
        utf8[length++] = static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F));
        utf8[length++] = static_cast<char>(0x80 | (codepoint & 0x3F));
    } else {
        utf8[length++] = static_cast<char>(0xF0 | (codepoint >> 18));
        utf8[length++] = static_cast<char>(0x80 | ((codepoint >> 12) & 0x3F));
        utf8[length++] = static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F));
        utf8[length++] = static_cast<char>(0x80 | (codepoint & 0x3F));
    }

    for (std::uint16_t line = 0; line < height; ++line) {
        for (std::uint16_t cell = 0; cell < width; ++cell) {
            if (Terminal::MoveTo(static_cast<std::uint16_t>(row + line),
                                 static_cast<std::uint16_t>(column + cell)).IsOk()) {
                EmitBytes(utf8, length);
            }
        }
    }
    return lib::Ok<void>{};
}

ConsoleResult<void> DrawBox(std::uint16_t row, std::uint16_t column,
                            std::uint16_t height, std::uint16_t width,
                            BoxStyle style) {
    // Un cadre sans intérieur n'est pas un cadre : deux cellules dans chaque
    // direction sont le minimum, et le dire ici évite un tracé incohérent.
    if (height < 2 || width < 2) {
        return lib::Err(ConsoleError::InvalidArgument);
    }

    const auto checked = CheckRectangle(row, column, height, width);
    if (checked.IsError()) {
        return lib::Err(checked.Error());
    }

    // Le curseur est rendu à sa place en sortant : un tracé qui le déplacerait
    // obligerait chaque appelant à le sauver lui-même.
    const auto saved = Terminal::Cursor();
    const BoxGlyphs glyphs = GlyphsFor(style);
    const std::uint16_t last_row    = static_cast<std::uint16_t>(row + height - 1);
    const std::uint16_t last_column = static_cast<std::uint16_t>(column + width - 1);

    PutAt(row, column, glyphs.top_left);
    PutAt(row, last_column, glyphs.top_right);
    PutAt(last_row, column, glyphs.bottom_left);
    PutAt(last_row, last_column, glyphs.bottom_right);

    for (std::uint16_t offset = 1; offset + 1 < width; ++offset) {
        const auto at = static_cast<std::uint16_t>(column + offset);
        PutAt(row, at, glyphs.horizontal);
        PutAt(last_row, at, glyphs.horizontal);
    }

    for (std::uint16_t offset = 1; offset + 1 < height; ++offset) {
        const auto at = static_cast<std::uint16_t>(row + offset);
        PutAt(at, column, glyphs.vertical);
        PutAt(at, last_column, glyphs.vertical);
    }

    if (saved.IsOk()) {
        (void)Terminal::MoveTo(saved.Value().row, saved.Value().column);
    }
    return lib::Ok<void>{};
}

ConsoleResult<void> DrawFrame(std::uint16_t row, std::uint16_t column,
                              std::uint16_t height, std::uint16_t width,
                              const char* title, BoxStyle style) {
    const auto drawn = DrawBox(row, column, height, width, style);
    if (drawn.IsError() || title == nullptr || *title == '\0') {
        return drawn;
    }

    // Le titre est encadré d'espaces et centré sur la bordure haute. Sa longueur
    // se compte en **caractères** et non en octets : « Mémoire détectée » tient
    // en seize cellules quel que soit le nombre d'octets de ses accents.
    std::size_t glyphs = 0;
    for (const char* cursor = title; *cursor != '\0'; ++cursor) {
        // Les octets de continuation UTF-8 (10xx'xxxx) ne comptent pas.
        if ((static_cast<std::uint8_t>(*cursor) & 0xC0) != 0x80) {
            ++glyphs;
        }
    }

    // Deux espaces d'encadrement, et jamais jusqu'aux coins : un titre qui les
    // atteindrait effacerait l'angle du cadre.
    const std::uint16_t room = static_cast<std::uint16_t>(width - 2);
    if (room < 3) {
        return lib::Ok<void>{};
    }

    const std::size_t shown = (glyphs + 2 > room) ? room - 2 : glyphs;
    const auto start = static_cast<std::uint16_t>(
        column + 1 + (room - (shown + 2)) / 2);

    const auto saved = Terminal::Cursor();

    if (Terminal::MoveTo(row, start).IsOk()) {
        Emit(' ');

        std::size_t written = 0;
        for (const char* cursor = title; *cursor != '\0'; ++cursor) {
            if ((static_cast<std::uint8_t>(*cursor) & 0xC0) != 0x80) {
                if (written == shown) {
                    break;
                }
                ++written;
            }
            Emit(*cursor);
        }

        Emit(' ');
    }

    if (saved.IsOk()) {
        (void)Terminal::MoveTo(saved.Value().row, saved.Value().column);
    }
    return lib::Ok<void>{};
}

} /* namespace aura::kernel::Console */