#include "input/raw.hpp"

namespace aura::kernel::input {

/// Identité physique d'un code PS/2 set 1, préfixe E0 compris.
Scancode FromSet1(std::uint8_t code, bool extended) {
    if (extended) {
        switch (code) {
        case 0x1C: return Scancode::KP_Enter;
        case 0x1D: return Scancode::RightCtrl;
        case 0x35: return Scancode::KP_Divide;
        case 0x37: return Scancode::PrintScreen;
        case 0x38: return Scancode::RightAlt;
        case 0x47: return Scancode::Home;
        case 0x48: return Scancode::Up;
        case 0x49: return Scancode::PageUp;
        case 0x4B: return Scancode::Left;
        case 0x4D: return Scancode::Right;
        case 0x4F: return Scancode::End;
        case 0x50: return Scancode::Down;
        case 0x51: return Scancode::PageDown;
        case 0x52: return Scancode::Insert;
        case 0x53: return Scancode::Delete;
        case 0x5B: return Scancode::LeftGui;
        case 0x5C: return Scancode::RightGui;
        case 0x5D: return Scancode::Application;
        default:   return Scancode::Unknown;
        }
    }

    switch (code) {
    case 0x01: return Scancode::Escape;
    case 0x02: return Scancode::Num1;
    case 0x03: return Scancode::Num2;
    case 0x04: return Scancode::Num3;
    case 0x05: return Scancode::Num4;
    case 0x06: return Scancode::Num5;
    case 0x07: return Scancode::Num6;
    case 0x08: return Scancode::Num7;
    case 0x09: return Scancode::Num8;
    case 0x0A: return Scancode::Num9;
    case 0x0B: return Scancode::Num0;
    case 0x0C: return Scancode::Minus;
    case 0x0D: return Scancode::Equals;
    case 0x0E: return Scancode::Backspace;
    case 0x0F: return Scancode::Tab;
    case 0x10: return Scancode::Q;
    case 0x11: return Scancode::W;
    case 0x12: return Scancode::E;
    case 0x13: return Scancode::R;
    case 0x14: return Scancode::T;
    case 0x15: return Scancode::Y;
    case 0x16: return Scancode::U;
    case 0x17: return Scancode::I;
    case 0x18: return Scancode::O;
    case 0x19: return Scancode::P;
    case 0x1A: return Scancode::LeftBracket;
    case 0x1B: return Scancode::RightBracket;
    case 0x1C: return Scancode::Return;
    case 0x1D: return Scancode::LeftCtrl;
    case 0x1E: return Scancode::A;
    case 0x1F: return Scancode::S;
    case 0x20: return Scancode::D;
    case 0x21: return Scancode::F;
    case 0x22: return Scancode::G;
    case 0x23: return Scancode::H;
    case 0x24: return Scancode::J;
    case 0x25: return Scancode::K;
    case 0x26: return Scancode::L;
    case 0x27: return Scancode::Semicolon;
    case 0x28: return Scancode::Apostrophe;
    case 0x29: return Scancode::Grave;
    case 0x2A: return Scancode::LeftShift;
    case 0x2B: return Scancode::Backslash;
    case 0x2C: return Scancode::Z;
    case 0x2D: return Scancode::X;
    case 0x2E: return Scancode::C;
    case 0x2F: return Scancode::V;
    case 0x30: return Scancode::B;
    case 0x31: return Scancode::N;
    case 0x32: return Scancode::M;
    case 0x33: return Scancode::Comma;
    case 0x34: return Scancode::Period;
    case 0x35: return Scancode::Slash;
    case 0x36: return Scancode::RightShift;
    case 0x37: return Scancode::KP_Multiply;
    case 0x38: return Scancode::LeftAlt;
    case 0x39: return Scancode::Space;
    case 0x3A: return Scancode::CapsLock;
    case 0x3B: return Scancode::F1;
    case 0x3C: return Scancode::F2;
    case 0x3D: return Scancode::F3;
    case 0x3E: return Scancode::F4;
    case 0x3F: return Scancode::F5;
    case 0x40: return Scancode::F6;
    case 0x41: return Scancode::F7;
    case 0x42: return Scancode::F8;
    case 0x43: return Scancode::F9;
    case 0x44: return Scancode::F10;
    case 0x45: return Scancode::NumLockClear;
    case 0x46: return Scancode::ScrollLock;
    case 0x47: return Scancode::KP_7;
    case 0x48: return Scancode::KP_8;
    case 0x49: return Scancode::KP_9;
    case 0x4A: return Scancode::KP_Minus;
    case 0x4B: return Scancode::KP_4;
    case 0x4C: return Scancode::KP_5;
    case 0x4D: return Scancode::KP_6;
    case 0x4E: return Scancode::KP_Plus;
    case 0x4F: return Scancode::KP_1;
    case 0x50: return Scancode::KP_2;
    case 0x51: return Scancode::KP_3;
    case 0x52: return Scancode::KP_0;
    case 0x53: return Scancode::KP_Period;
    case 0x57: return Scancode::F11;
    case 0x56: return Scancode::NonUsBackslash;
    case 0x58: return Scancode::F12;
    case 0x59: return Scancode::KP_Equals;
    default:   return Scancode::Unknown;
    }
    }

Scancode FromEvdev(std::uint16_t code) {
    // Le bloc principal d'evdev (1..88) reprend les codes PS/2 du jeu 1.
    if (code != 0 && code < 0x59) {
        return FromSet1(static_cast<std::uint8_t>(code), false);
    }
    switch (code) {
    case 96: return FromSet1(0x1C, true);   // KEY_KPENTER
    case 97: return FromSet1(0x1D, true);   // KEY_RIGHTCTRL
    case 98: return FromSet1(0x35, true);   // KEY_KPSLASH
    case 99: return FromSet1(0x37, true);   // KEY_SYSRQ
    case 100: return FromSet1(0x38, true);  // KEY_RIGHTALT
    case 102: return FromSet1(0x47, true);  // KEY_HOME
    case 103: return FromSet1(0x48, true);  // KEY_UP
    case 104: return FromSet1(0x49, true);  // KEY_PAGEUP
    case 105: return FromSet1(0x4B, true);  // KEY_LEFT
    case 106: return FromSet1(0x4D, true);  // KEY_RIGHT
    case 107: return FromSet1(0x4F, true);  // KEY_END
    case 108: return FromSet1(0x50, true);  // KEY_DOWN
    case 109: return FromSet1(0x51, true);  // KEY_PAGEDOWN
    case 110: return FromSet1(0x52, true);  // KEY_INSERT
    case 111: return FromSet1(0x53, true);  // KEY_DELETE
    case 117: return Scancode::KP_Equals;   // KEY_KPEQUAL
    case 119: return Scancode::Pause;       // KEY_PAUSE
    case 125: return FromSet1(0x5B, true);  // KEY_LEFTMETA
    case 126: return FromSet1(0x5C, true);  // KEY_RIGHTMETA
    case 127: return FromSet1(0x5D, true);  // KEY_COMPOSE
    default: return Scancode::Unknown;
    }
}

const char* Describe(InputSource source) {
    switch (source) {
    case InputSource::Keyboard: return "clavier";
    case InputSource::Mouse: return "souris";
    case InputSource::Touchpad: return "pave tactile";
    case InputSource::Touchscreen: return "ecran tactile";
    case InputSource::Pen: return "stylet de tablette graphique";
    case InputSource::Tablet: return "pointeur absolu";
    case InputSource::Gamepad: return "manette";
    case InputSource::Unknown: break;
    }
    return "inconnu";
}

} /* namespace aura::kernel::input */
