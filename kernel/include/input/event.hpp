#pragma once

/**
 * @file event.hpp
 * @brief Evenements d'entree normalises.
 *
 * Le noyau ne connait ni PS/2, ni USB, ni fenetre. Il traduit ce que le
 * controleur lui donne en un vocabulaire stable, que le userland peut traiter
 * sans savoir quelle machine l'a produit.
 */

#include <cstdint>

namespace kernel::input {

    /// Nature d'un evenement.
    enum class EventType : std::uint16_t {
        None,
        Quit,
        Key,
        Mouse,
    };

    /// Touches non imprimables. Les caracteres ASCII utilisent leur code.
    enum class Key : std::uint16_t {
        Unknown    = 0,
        Escape     = 0x100,
        Enter      = 0x101,
        Backspace  = 0x102,
        Tab        = 0x103,
        Delete     = 0x104,
        Insert     = 0x105,
        Home       = 0x106,
        End        = 0x107,
        PageUp     = 0x108,
        PageDown   = 0x109,
        Left       = 0x10A,
        Right      = 0x10B,
        Up         = 0x10C,
        Down       = 0x10D,
        F1         = 0x120,
        F2         = 0x121,
        F3         = 0x122,
        F4         = 0x123,
        F5         = 0x124,
        F6         = 0x125,
        F7         = 0x126,
        F8         = 0x127,
        F9         = 0x128,
        F10        = 0x129,
        F11        = 0x12A,
        F12        = 0x12B,
    };

    /// Modificateurs actifs au moment de l'evenement.
    struct Modifiers {
        bool shift = false;
        bool control = false;
        bool alt = false;
        bool caps_lock = false;
    };

    /// Boutons de souris.
    enum MouseButton : std::uint8_t {
        MOUSE_LEFT   = 1u << 0,
        MOUSE_RIGHT  = 1u << 1,
        MOUSE_MIDDLE = 1u << 2,
    };

    /**
     * @brief Un evenement, tel que la file le transporte.
     *
     * Un seul type pour le clavier et la souris : la file n'a ainsi qu'un
     * element a stocker, et le lecteur filtre sur `type`. Le cout d'un champ
     * inutilise est nul a l'echelle d'une file de quelques dizaines d'entrees.
     */
    struct Event {
        EventType type = EventType::None;
        std::uint16_t code = 0;      ///< Key, ou caractere ASCII.
        bool pressed = false;
        Modifiers modifiers{};
        std::int16_t x = 0;          ///< Position absolue du curseur.
        std::int16_t y = 0;
        std::uint8_t buttons = 0;
        std::int8_t wheel = 0;
        std::uint64_t timestamp_ms = 0;

        [[nodiscard]] static Event KeyEvent(std::uint16_t key, bool down,
                                            Modifiers mods) {
            Event event{};
            event.type = EventType::Key;
            event.code = key;
            event.pressed = down;
            event.modifiers = mods;
            return event;
        }

        [[nodiscard]] static Event MouseEvent(std::int16_t position_x,
                                              std::int16_t position_y,
                                              std::uint8_t button_state,
                                              std::int8_t wheel_delta,
                                              Modifiers mods) {
            Event event{};
            event.type = EventType::Mouse;
            event.x = position_x;
            event.y = position_y;
            event.buttons = button_state;
            event.wheel = wheel_delta;
            event.modifiers = mods;
            return event;
        }
    };

} /* namespace kernel::input */
