#include "input/keyboard_layout.hpp"

namespace aura::input {

namespace {

    using ui::Key;

    [[nodiscard]] bool IsLetter(Scancode code) {
        return code >= Scancode::A && code <= Scancode::Z;
    }

    [[nodiscard]] bool IsKeypadDigit(Scancode code) {
        return (code >= Scancode::KP_1 && code <= Scancode::KP_9) ||
               code == Scancode::KP_0;
    }

    [[nodiscard]] Key KeypadNavigation(Scancode code, Key fallback) {
        switch (code) {
        case Scancode::KP_0: return Key::Insert;
        case Scancode::KP_1: return Key::End;
        case Scancode::KP_2: return Key::Down;
        case Scancode::KP_3: return Key::PageDown;
        case Scancode::KP_4: return Key::Left;
        case Scancode::KP_6: return Key::Right;
        case Scancode::KP_7: return Key::Home;
        case Scancode::KP_8: return Key::Up;
        case Scancode::KP_9: return Key::PageUp;
        case Scancode::KP_Period: return Key::Delete;
        default: return fallback;
        }
    }

    [[nodiscard]] unsigned KeypadDigit(Scancode code) {
        switch (code) {
        case Scancode::KP_0: return 0;
        case Scancode::KP_1: return 1;
        case Scancode::KP_2: return 2;
        case Scancode::KP_3: return 3;
        case Scancode::KP_4: return 4;
        case Scancode::KP_5: return 5;
        case Scancode::KP_6: return 6;
        case Scancode::KP_7: return 7;
        case Scancode::KP_8: return 8;
        case Scancode::KP_9: return 9;
        default: return 0;
        }
    }

    [[nodiscard]] std::uint32_t Upper(std::uint32_t codepoint) {
        if (codepoint >= 'a' && codepoint <= 'z') {
            return codepoint - ('a' - 'A');
        }
        // Latin-1 : les majuscules accentuées sont à 0x20 au-dessus.
        if (codepoint >= 0xE0 && codepoint <= 0xFE) {
            return codepoint - 0x20;
        }
        return codepoint;
    }

    [[nodiscard]] char LetterBase(Scancode code, Layout layout) {
        if (layout == Layout::Qwerty) {
            return static_cast<char>('a' + (static_cast<unsigned>(code) -
                                            static_cast<unsigned>(Scancode::A)));
        }

        switch (code) {
        case Scancode::A: return 'q';
        case Scancode::Q: return 'a';
        case Scancode::Z: return 'w';
        case Scancode::W: return 'z';
        case Scancode::M: return ',';
        case Scancode::Semicolon: return 'm';
        default: break;
        }
        return static_cast<char>('a' + (static_cast<unsigned>(code) -
                                        static_cast<unsigned>(Scancode::A)));
    }

    [[nodiscard]] Key LetterKey(Scancode code, Layout layout) {
        if (layout == Layout::Qwerty) {
            return static_cast<Key>(static_cast<std::uint32_t>(Key::A) +
                                    (static_cast<unsigned>(code) -
                                     static_cast<unsigned>(Scancode::A)));
        }
        switch (code) {
        case Scancode::A: return Key::Q;
        case Scancode::Q: return Key::A;
        case Scancode::Z: return Key::W;
        case Scancode::W: return Key::Z;
        case Scancode::M: return Key::Comma;
        case Scancode::Semicolon: return Key::M;
        default:
            return static_cast<Key>(static_cast<std::uint32_t>(Key::A) +
                                    (static_cast<unsigned>(code) -
                                     static_cast<unsigned>(Scancode::A)));
        }
    }

    [[nodiscard]] std::uint32_t AzertyAltGr(Scancode code) {
        switch (code) {
            case Scancode::Grave: return '“';
            case Scancode::Num1: return '´';
            case Scancode::Num2: return '~';
            case Scancode::Num3: return '#';
            case Scancode::Num4: return '{';
            case Scancode::Num5: return '[';
            case Scancode::Num6: return '|';
            case Scancode::Num7: return '`';
            case Scancode::Num8: return '\\';
            case Scancode::Num9: return '^';
            case Scancode::Num0: return '@';
            case Scancode::Minus: return ']';
            case Scancode::Equals: return '}';
            case Scancode::E: return 0x20AC;  // €
            case Scancode::C: return 0x00A9;  // ©
            case Scancode::A: return 0x00E6;  // æ
            case Scancode::O: return 0x0153;  // œ
            default: return 0;
        }
    }

} /* namespace */

const char* Describe(Layout layout) {
    return layout == Layout::Azerty ? "azerty" : "qwerty";
}

Key KeyboardLayout::KeyFor(Scancode scancode) const {
    if (IsLetter(scancode)) {
        return LetterKey(scancode, m_layout);
    }

    switch (scancode) {
    case Scancode::Num0: return Key::Num0;
    case Scancode::Num1: return Key::Num1;
    case Scancode::Num2: return Key::Num2;
    case Scancode::Num3: return Key::Num3;
    case Scancode::Num4: return Key::Num4;
    case Scancode::Num5: return Key::Num5;
    case Scancode::Num6: return Key::Num6;
    case Scancode::Num7: return Key::Num7;
    case Scancode::Num8: return Key::Num8;
    case Scancode::Num9: return Key::Num9;
    case Scancode::Return: return Key::Enter;
    case Scancode::Escape: return Key::Escape;
    case Scancode::Backspace: return Key::Backspace;
    case Scancode::Tab: return Key::Tab;
    case Scancode::Space: return Key::Space;
    case Scancode::Minus:
        return m_layout == Layout::Azerty ? Key::RightParen : Key::Minus;
    case Scancode::Equals: return Key::Equals;
    case Scancode::LeftBracket:
        return m_layout == Layout::Azerty ? Key::Caret : Key::LeftBracket;
    case Scancode::RightBracket:
        return m_layout == Layout::Azerty ? Key::Dollar : Key::RightBracket;
    case Scancode::Backslash:
        return m_layout == Layout::Azerty ? Key::Asterisk : Key::Backslash;
    case Scancode::Semicolon:
        return m_layout == Layout::Azerty ? Key::M : Key::Semicolon;
    case Scancode::Apostrophe:
        return m_layout == Layout::Azerty ? Key::Unknown : Key::Apostrophe;
    case Scancode::Grave:
        return m_layout == Layout::Azerty ? Key::Unknown : Key::Grave;
    case Scancode::Comma:
        return m_layout == Layout::Azerty ? Key::Semicolon : Key::Comma;
    case Scancode::Period:
        return m_layout == Layout::Azerty ? Key::Colon : Key::Period;
    case Scancode::Slash:
        return m_layout == Layout::Azerty ? Key::Exclaim : Key::Slash;
    case Scancode::CapsLock: return Key::CapsLock;
    case Scancode::LeftShift: return Key::LeftShift;
    case Scancode::RightShift: return Key::RightShift;
    case Scancode::LeftCtrl: return Key::LeftCtrl;
    case Scancode::RightCtrl: return Key::RightCtrl;
    case Scancode::LeftAlt: return Key::LeftAlt;
    case Scancode::RightAlt: return Key::RightAlt;
    case Scancode::LeftGui: return Key::LeftGui;
    case Scancode::RightGui: return Key::RightGui;
    case Scancode::F1: return Key::F1;
    case Scancode::F2: return Key::F2;
    case Scancode::F3: return Key::F3;
    case Scancode::F4: return Key::F4;
    case Scancode::F5: return Key::F5;
    case Scancode::F6: return Key::F6;
    case Scancode::F7: return Key::F7;
    case Scancode::F8: return Key::F8;
    case Scancode::F9: return Key::F9;
    case Scancode::F10: return Key::F10;
    case Scancode::F11: return Key::F11;
    case Scancode::F12: return Key::F12;
    case Scancode::Insert: return Key::Insert;
    case Scancode::Home: return Key::Home;
    case Scancode::PageUp: return Key::PageUp;
    case Scancode::Delete: return Key::Delete;
    case Scancode::End: return Key::End;
    case Scancode::PageDown: return Key::PageDown;
    case Scancode::Right: return Key::Right;
    case Scancode::Left: return Key::Left;
    case Scancode::Down: return Key::Down;
    case Scancode::Up: return Key::Up;
    case Scancode::NumLockClear: return Key::NumLockClear;
    case Scancode::KP_Divide: return Key::KP_Divide;
    case Scancode::KP_Multiply: return Key::KP_Multiply;
    case Scancode::KP_Minus: return Key::KP_Minus;
    case Scancode::KP_Plus: return Key::KP_Plus;
    case Scancode::KP_Enter: return Key::Enter;
    case Scancode::KP_0: return Key::KP_0;
    case Scancode::KP_1: return Key::KP_1;
    case Scancode::KP_2: return Key::KP_2;
    case Scancode::KP_3: return Key::KP_3;
    case Scancode::KP_4: return Key::KP_4;
    case Scancode::KP_5: return Key::KP_5;
    case Scancode::KP_6: return Key::KP_6;
    case Scancode::KP_7: return Key::KP_7;
    case Scancode::KP_8: return Key::KP_8;
    case Scancode::KP_9: return Key::KP_9;
    case Scancode::KP_Period: return Key::KP_Period;
    case Scancode::KP_Equals: return Key::KP_Equals;
    case Scancode::Application: return Key::Application;
    default: return Key::Unknown;
    }
}

bool KeyboardLayout::CharacterFor(Scancode scancode, const Modifiers& modifiers,
                                  std::uint32_t& codepoint) const {
    if (modifiers.altgr && m_layout == Layout::Azerty) {
        const std::uint32_t altgr = AzertyAltGr(scancode);
        if (altgr != 0) {
            codepoint = altgr;
            return true;
        }
    }

    if (IsLetter(scancode)) {
        if (m_layout == Layout::Azerty && scancode == Scancode::M) {
            // La touche physique M est la virgule AZERTY ; son niveau majuscule
            // est le point d'interrogation, pas une lettre.
            codepoint = modifiers.shift ? '?' : ',';
            return true;
        }
        std::uint32_t base = static_cast<std::uint8_t>(LetterBase(scancode, m_layout));
        if (base == 0) {
            return false;
        }
        if (modifiers.caps_lock != modifiers.shift) {
            base = Upper(base);
        }
        codepoint = base;
        return true;
    }

    const bool shift = modifiers.shift;
    switch (scancode) {
    case Scancode::Num1:
        codepoint = m_layout == Layout::Azerty ? (shift ? '1' : '&') : (shift ? '!' : '1');
        return true;
    case Scancode::Num2:
        codepoint = m_layout == Layout::Azerty ? (shift ? '2' : 0x00E9)
                                               : (shift ? '@' : '2');
        return true;
    case Scancode::Num3:
        codepoint = m_layout == Layout::Azerty ? (shift ? '3' : '"')
                                               : (shift ? '#' : '3');
        return true;
    case Scancode::Num4:
        codepoint = m_layout == Layout::Azerty ? (shift ? '4' : '\'')
                                               : (shift ? '$' : '4');
        return true;
    case Scancode::Num5:
        codepoint = m_layout == Layout::Azerty ? (shift ? '5' : '(')
                                               : (shift ? '%' : '5');
        return true;
    case Scancode::Num6:
        codepoint = m_layout == Layout::Azerty ? (shift ? '6' : '-')
                                               : (shift ? '^' : '6');
        return true;
    case Scancode::Num7:
        codepoint = m_layout == Layout::Azerty ? (shift ? '7' : 0x00E8)
                                               : (shift ? '&' : '7');
        return true;
    case Scancode::Num8:
        codepoint = m_layout == Layout::Azerty ? (shift ? '8' : '_')
                                               : (shift ? '*' : '8');
        return true;
    case Scancode::Num9:
        codepoint = m_layout == Layout::Azerty ? (shift ? '9' : 0x00E7)
                                               : (shift ? '(' : '9');
        return true;
    case Scancode::Num0:
        codepoint = m_layout == Layout::Azerty ? (shift ? '0' : 0x00E0)
                                               : (shift ? ')' : '0');
        return true;
    case Scancode::Minus:
        codepoint = m_layout == Layout::Azerty ? (shift ? 0x00B0 : ')')
                                               : (shift ? '_' : '-');
        return true;
    case Scancode::Equals:
        codepoint = m_layout == Layout::Azerty ? (shift ? '+' : '=')
                                               : (shift ? '+' : '=');
        return true;
    case Scancode::LeftBracket:
        codepoint = m_layout == Layout::Azerty ? (shift ? 0x00A8 : '^')
                                               : (shift ? '{' : '[');
        return true;
    case Scancode::RightBracket:
        codepoint = m_layout == Layout::Azerty ? (shift ? 0x00A3 : '$')
                                               : (shift ? '}' : ']');
        return true;
    case Scancode::Backslash:
        codepoint = m_layout == Layout::Azerty ? (shift ? 0x00B5 : '*')
                                               : (shift ? '|' : '\\');
        return true;
    case Scancode::Apostrophe:
        codepoint = m_layout == Layout::Azerty ? (shift ? '%' : 0x00F9)
                                               : (shift ? '"' : '\'');
        return true;
    case Scancode::Grave:
        codepoint = m_layout == Layout::Azerty ? 0x00B2 : (shift ? '~' : '`');
        return true;
    case Scancode::Comma:
        codepoint = m_layout == Layout::Azerty ? (shift ? '.' : ';')
                                               : (shift ? '<' : ',');
        return true;
    case Scancode::Period:
        codepoint = m_layout == Layout::Azerty ? (shift ? '/' : ':')
                                               : (shift ? '>' : '.');
        return true;
    case Scancode::Slash:
        codepoint = m_layout == Layout::Azerty ? (shift ? 0x00A7 : '!')
                                               : (shift ? '?' : '/');
        return true;
    case Scancode::Semicolon:
        codepoint = m_layout == Layout::Azerty ? static_cast<std::uint8_t>(
                                                     shift ? 'M' : 'm')
                                               : (shift ? ':' : ';');
        return true;
    case Scancode::Space:
        codepoint = ' ';
        return true;
    case Scancode::KP_0:
    case Scancode::KP_1:
    case Scancode::KP_2:
    case Scancode::KP_3:
    case Scancode::KP_4:
    case Scancode::KP_5:
    case Scancode::KP_6:
    case Scancode::KP_7:
    case Scancode::KP_8:
    case Scancode::KP_9:
        if (!modifiers.num_lock) {
            return false;
        }
        codepoint = static_cast<std::uint32_t>('0' + KeypadDigit(scancode));
        return true;
    case Scancode::KP_Period:
        if (!modifiers.num_lock) {
            return false;
        }
        codepoint = '.';
        return true;
    case Scancode::KP_Divide: codepoint = '/'; return true;
    case Scancode::KP_Multiply: codepoint = '*'; return true;
    case Scancode::KP_Minus: codepoint = '-'; return true;
    case Scancode::KP_Plus: codepoint = '+'; return true;
    case Scancode::KP_Equals: codepoint = '='; return true;
    default:
        return false;
    }
}

bool KeyboardLayout::DeadFor(Scancode scancode, const Modifiers& modifiers,
                             std::uint32_t& codepoint) const {
    if (m_layout != Layout::Azerty) {
        return false;
    }

    if (modifiers.altgr) {
        switch (scancode) {
        case Scancode::Num7: codepoint = '`'; return true;
        case Scancode::Num2: codepoint = '~'; return true;
        case Scancode::Num6: codepoint = 0x00B4; return true;
        default: break;
        }
    }

    if (scancode == Scancode::LeftBracket) {
        codepoint = modifiers.shift ? 0x00A8 : '^';
        return true;
    }
    return false;
}

std::uint32_t KeyboardLayout::Compose(std::uint32_t dead,
                                      std::uint32_t base) const {
    if (base == ' ') {
        return dead;
    }

    const bool upper = base >= 'A' && base <= 'Z';
    const std::uint32_t lower = upper ? base + ('a' - 'A') : base;
    const std::uint32_t offset = upper ? 0x20 : 0;

    switch (dead) {
    case '^':
        switch (lower) {
        case 'a': return 0x00E2 - offset;
        case 'e': return 0x00EA - offset;
        case 'i': return 0x00EE - offset;
        case 'o': return 0x00F4 - offset;
        case 'u': return 0x00FB - offset;
        default: return 0;
        }
    case 0x00A8:
        switch (lower) {
        case 'a': return 0x00E4 - offset;
        case 'e': return 0x00EB - offset;
        case 'i': return 0x00EF - offset;
        case 'o': return 0x00F6 - offset;
        case 'u': return 0x00FC - offset;
        case 'y': return 0x00FF - offset;
        default: return 0;
        }
    case 0x00B4:
        switch (lower) {
        case 'a': return 0x00E1 - offset;
        case 'e': return 0x00E9 - offset;
        case 'i': return 0x00ED - offset;
        case 'o': return 0x00F3 - offset;
        case 'u': return 0x00FA - offset;
        default: return 0;
        }
    case '`':
        switch (lower) {
        case 'a': return 0x00E0 - offset;
        case 'e': return 0x00E8 - offset;
        case 'i': return 0x00EC - offset;
        case 'o': return 0x00F2 - offset;
        case 'u': return 0x00F9 - offset;
        default: return 0;
        }
    case '~':
        switch (lower) {
        case 'a': return 0x00E3 - offset;
        case 'n': return 0x00F1 - offset;
        case 'o': return 0x00F5 - offset;
        default: return 0;
        }
    default:
        return 0;
    }
}

Translation KeyboardLayout::OnKeyDown(Scancode scancode,
                                      const Modifiers& modifiers) {
    Translation result{};
    result.key = KeyFor(scancode);
    if (!modifiers.num_lock) {
        result.key = KeypadNavigation(scancode, result.key);
    }

    // Alt + pavé numérique : composition décimale d'un point de code.
    if (modifiers.alt && !modifiers.altgr && IsKeypadDigit(scancode)) {
        const unsigned digit = KeypadDigit(scancode);
        m_alt_value = m_alt_value * 10u + digit;
        if (m_alt_value > 0x10FFFFu) {
            m_alt_value = 0x10FFFFu;
        }
        m_alt_active = true;
        return result;
    }

    std::uint32_t dead = 0;
    if (DeadFor(scancode, modifiers, dead)) {
        m_dead_active = true;
        m_dead        = dead;
        result.dead   = true;
        result.codepoint = dead;
        return result;
    }

    std::uint32_t codepoint = 0;
    if (!CharacterFor(scancode, modifiers, codepoint)) {
        return result;
    }

    if (m_dead_active) {
        const std::uint32_t composed = Compose(m_dead, codepoint);
        m_dead_active = false;
        if (composed != 0) {
            result.codepoint = composed;
        } else {
            result.codepoint = codepoint;
        }
        m_dead = 0;
    } else {
        result.codepoint = codepoint;
    }
    result.has_text = true;
    return result;
}

Translation KeyboardLayout::OnKeyUp(Scancode scancode,
                                    const Modifiers& modifiers) {
    Translation result{};
    result.key = KeyFor(scancode);
    if (!modifiers.num_lock) {
        result.key = KeypadNavigation(scancode, result.key);
    }

    const bool alt_release =
        scancode == Scancode::LeftAlt || scancode == Scancode::RightAlt;
    if (alt_release && m_alt_active) {
        result.codepoint = m_alt_value;
        result.has_text  = m_alt_value >= 0x20 && m_alt_value != 0x7F;
        m_alt_active     = false;
        m_alt_value      = 0;
    }
    return result;
}

} // namespace aura::input

namespace aura::input {

const char* Describe(Scancode scancode) {
    const auto value = static_cast<std::uint16_t>(scancode);
    if (value >= static_cast<std::uint16_t>(Scancode::A) &&
        value <= static_cast<std::uint16_t>(Scancode::Z)) {
        static const char* const LETTERS[] = {
            "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M",
            "N", "O", "P", "Q", "R", "S", "T", "U", "V", "W", "X", "Y", "Z",
        };
        return LETTERS[value - static_cast<std::uint16_t>(Scancode::A)];
    }
    if (value >= static_cast<std::uint16_t>(Scancode::Num1) &&
        value <= static_cast<std::uint16_t>(Scancode::Num0)) {
        static const char* const DIGITS[] = {"1", "2", "3", "4", "5",
                                             "6", "7", "8", "9", "0"};
        return DIGITS[value - static_cast<std::uint16_t>(Scancode::Num1)];
    }
    if (value >= static_cast<std::uint16_t>(Scancode::F1) &&
        value <= static_cast<std::uint16_t>(Scancode::F12)) {
        static const char* const FUNCTIONS[] = {"F1", "F2", "F3", "F4",  "F5",  "F6",
                                                "F7", "F8", "F9", "F10", "F11", "F12"};
        return FUNCTIONS[value - static_cast<std::uint16_t>(Scancode::F1)];
    }
    switch (scancode) {
    case Scancode::Return: return "Return";
    case Scancode::Escape: return "Escape";
    case Scancode::Backspace: return "Backspace";
    case Scancode::Tab: return "Tab";
    case Scancode::Space: return "Space";
    case Scancode::CapsLock: return "CapsLock";
    case Scancode::Insert: return "Insert";
    case Scancode::Delete: return "Delete";
    case Scancode::Home: return "Home";
    case Scancode::End: return "End";
    case Scancode::PageUp: return "PageUp";
    case Scancode::PageDown: return "PageDown";
    case Scancode::Left: return "Left";
    case Scancode::Right: return "Right";
    case Scancode::Up: return "Up";
    case Scancode::Down: return "Down";
    case Scancode::LeftCtrl: return "LeftCtrl";
    case Scancode::LeftShift: return "LeftShift";
    case Scancode::LeftAlt: return "LeftAlt";
    case Scancode::LeftGui: return "LeftGui";
    case Scancode::RightCtrl: return "RightCtrl";
    case Scancode::RightShift: return "RightShift";
    case Scancode::RightAlt: return "RightAlt";
    case Scancode::RightGui: return "RightGui";
    case Scancode::KP_Enter: return "KP_Enter";
    default: return "Unknown";
    }
}

} /* namespace aura::input */
