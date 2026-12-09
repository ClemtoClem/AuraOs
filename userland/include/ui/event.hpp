#pragma once

/**
 * @file event.hpp
 * @brief Evenements d'interface, distincts de ceux du noyau.
 *
 * Le service d'entree traduit les codes materiels une seule fois. Les widgets
 * ne voient donc ni PS/2, ni port, ni disposition de clavier : seulement une
 * touche logique, un caractere et une position de souris.
 */

#include <cstdint>

#include "gfx/geometry.hpp"

namespace aura::ui {

    /// Touches non imprimables. Memes valeurs numeriques que le noyau.
    enum class Key : std::uint16_t {
        Unknown = 0,
        Escape = 0x100,
        Enter = 0x101,
        Backspace = 0x102,
        Tab = 0x103,
        Delete = 0x104,
        Insert = 0x105,
        Home = 0x106,
        End = 0x107,
        PageUp = 0x108,
        PageDown = 0x109,
        Left = 0x10A,
        Right = 0x10B,
        Up = 0x10C,
        Down = 0x10D,
        F1 = 0x120,
    };

    enum class EventType : std::uint8_t {
        None,
        KeyDown,
        KeyUp,
        Text,
        MouseMove,
        MouseDown,
        MouseUp,
        Wheel,
        Quit,
    };

    enum MouseButton : std::uint8_t {
        LEFT = 1u << 0,
        RIGHT = 1u << 1,
        MIDDLE = 1u << 2,
    };

    struct Event {
        EventType type = EventType::None;
        std::uint16_t key = 0;
        std::uint32_t codepoint = 0;
        bool shift = false;
        bool control = false;
        bool alt = false;
        gfx::Point<std::int32_t> position{};
        std::int32_t wheel = 0;
        std::uint8_t buttons = 0;
    };

    [[nodiscard]] inline Event KeyEvent(Key key, bool down, std::uint32_t codepoint,
                                        bool shift = false, bool control = false,
                                        bool alt = false) {
        Event event{};
        event.type = down ? EventType::KeyDown : EventType::KeyUp;
        event.key = static_cast<std::uint16_t>(key);
        event.codepoint = codepoint;
        event.shift = shift;
        event.control = control;
        event.alt = alt;
        return event;
    }

    [[nodiscard]] inline Event MouseEvent(EventType type, gfx::Point<std::int32_t> position,
                                          std::uint8_t buttons) {
        Event event{};
        event.type = type;
        event.position = position;
        event.buttons = buttons;
        return event;
    }

} /* namespace aura::ui */
