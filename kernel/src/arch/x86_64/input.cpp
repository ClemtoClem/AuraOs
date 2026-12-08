#include "arch/input.hpp"

#include "hal/cpu.hpp"
#include "hal/interrupt.hpp"
#include "hal/io.hpp"
#include "input/input.hpp"

namespace arch::Input {

namespace {

    constexpr std::uint16_t PS2_DATA    = 0x60;
    constexpr std::uint16_t PS2_STATUS  = 0x64;
    constexpr std::uint16_t PS2_COMMAND = 0x64;

    constexpr std::uint8_t STATUS_OUTPUT_FULL  = 1u << 0;
    constexpr std::uint8_t STATUS_INPUT_FULL   = 1u << 1;
    constexpr std::uint8_t STATUS_AUX_DATA     = 1u << 5;

    constexpr std::uint8_t CONFIG_KEYBOARD_IRQ = 1u << 0;
    constexpr std::uint8_t CONFIG_MOUSE_IRQ    = 1u << 1;
    constexpr std::uint8_t CONFIG_TRANSLATION  = 1u << 6;

    bool g_keyboard = false;
    bool g_mouse    = false;

    kernel::input::Modifiers g_modifiers{};

    std::int16_t g_cursor_x = 0;
    std::int16_t g_cursor_y = 0;
    std::uint8_t g_buttons  = 0;

    bool WaitInputEmpty() {
        for (std::uint32_t attempt = 0; attempt < 100000; ++attempt) {
            if ((HAL::IO::PortIn8(PS2_STATUS) & STATUS_INPUT_FULL) == 0) {
                return true;
            }
        }
        return false;
    }

    bool WaitOutputFull() {
        for (std::uint32_t attempt = 0; attempt < 100000; ++attempt) {
            if ((HAL::IO::PortIn8(PS2_STATUS) & STATUS_OUTPUT_FULL) != 0) {
                return true;
            }
        }
        return false;
    }

    void SendCommand(std::uint8_t command) {
        (void)WaitInputEmpty();
        HAL::IO::PortOut8(PS2_COMMAND, command);
    }

    void SendData(std::uint8_t data) {
        (void)WaitInputEmpty();
        HAL::IO::PortOut8(PS2_DATA, data);
    }

    std::uint8_t ReadData() {
        (void)WaitOutputFull();
        return HAL::IO::PortIn8(PS2_DATA);
    }

    void Drain() {
        for (std::uint32_t attempt = 0; attempt < 32; ++attempt) {
            if ((HAL::IO::PortIn8(PS2_STATUS) & STATUS_OUTPUT_FULL) == 0) {
                return;
            }
            (void)HAL::IO::PortIn8(PS2_DATA);
        }
    }

    /// Traduction d'une touche ASCII, sans modificateur puis avec Maj.
    struct AsciiKey {
        char plain;
        char shifted;
    };

    constexpr AsciiKey ASCII_KEYS[] = {
        {  0,   0 }, // 0x00
        { 27,  27 }, // Echap
        { '1', '!' }, { '2', '@' }, { '3', '#' }, { '4', '$' }, { '5', '%' },
        { '6', '^' }, { '7', '&' }, { '8', '*' }, { '9', '(' }, { '0', ')' },
        { '-', '_' }, { '=', '+' }, { 8,   8  }, { 9,   9  },
        { 'q', 'Q' }, { 'w', 'W' }, { 'e', 'E' }, { 'r', 'R' }, { 't', 'T' },
        { 'y', 'Y' }, { 'u', 'U' }, { 'i', 'I' }, { 'o', 'O' }, { 'p', 'P' },
        { '[', '{' }, { ']', '}' }, { 13,  13  }, { 0,   0  },
        { 'a', 'A' }, { 's', 'S' }, { 'd', 'D' }, { 'f', 'F' }, { 'g', 'G' },
        { 'h', 'H' }, { 'j', 'J' }, { 'k', 'K' }, { 'l', 'L' },
        { ';', ':' }, { '\'', '"' }, { '`', '~' }, { 0,   0  },
        { '\\', '|' }, { 'z', 'Z' }, { 'x', 'X' }, { 'c', 'C' }, { 'v', 'V' },
        { 'b', 'B' }, { 'n', 'N' }, { 'm', 'M' }, { ',', '<' }, { '.', '>' },
        { '/', '?' }, { 0,   0  }, { '*', '*' }, { 0,   0  }, { ' ', ' ' },
    };

    std::uint16_t Translate(std::uint8_t code, bool shifted) {
        if (code >= 0x02 && code <= 0x39) {
            const AsciiKey key = ASCII_KEYS[code];
            const char value = shifted ? key.shifted : key.plain;
            if (value != 0) {
                if (g_modifiers.caps_lock && !shifted && value >= 'a' &&
                    value <= 'z') {
                    return static_cast<std::uint16_t>(value - 'a' + 'A');
                }
                if (g_modifiers.caps_lock && shifted && value >= 'A' &&
                    value <= 'Z') {
                    return static_cast<std::uint16_t>(value - 'A' + 'a');
                }
                return static_cast<std::uint16_t>(static_cast<std::uint8_t>(value));
            }
            return 0;
        }

        if (code >= 0x3B && code <= 0x44) {
            return static_cast<std::uint16_t>(
                static_cast<std::uint16_t>(kernel::input::Key::F1) + (code - 0x3B));
        }
        switch (code) {
        case 0x57:
            return static_cast<std::uint16_t>(kernel::input::Key::F11);
        case 0x58:
            return static_cast<std::uint16_t>(kernel::input::Key::F12);
        default:
            return 0;
        }
    }

    void Emit(std::uint16_t key, bool pressed) {
        if (key == 0) {
            return;
        }
        (void)kernel::input::Publish(
            kernel::input::Event::KeyEvent(key, pressed, g_modifiers));
    }

    void OnKeyboardByte(std::uint8_t byte) {
        static bool extended = false;

        if (byte == 0xE0) {
            extended = true;
            return;
        }

        const bool pressed = (byte & 0x80) == 0;
        const std::uint8_t code = static_cast<std::uint8_t>(byte & 0x7F);

        if (extended) {
            extended = false;
            switch (code) {
            case 0x48:
                Emit(static_cast<std::uint16_t>(kernel::input::Key::Up), pressed);
                return;
            case 0x50:
                Emit(static_cast<std::uint16_t>(kernel::input::Key::Down), pressed);
                return;
            case 0x4B:
                Emit(static_cast<std::uint16_t>(kernel::input::Key::Left), pressed);
                return;
            case 0x4D:
                Emit(static_cast<std::uint16_t>(kernel::input::Key::Right), pressed);
                return;
            case 0x47:
                Emit(static_cast<std::uint16_t>(kernel::input::Key::Home), pressed);
                return;
            case 0x4F:
                Emit(static_cast<std::uint16_t>(kernel::input::Key::End), pressed);
                return;
            case 0x53:
                Emit(static_cast<std::uint16_t>(kernel::input::Key::Delete), pressed);
                return;
            default:
                return;
            }
        }

        switch (code) {
        case 0x2A:
        case 0x36:
            g_modifiers.shift = pressed;
            return;
        case 0x1D:
            g_modifiers.control = pressed;
            return;
        case 0x38:
            g_modifiers.alt = pressed;
            return;
        case 0x3A:
            if (pressed) {
                g_modifiers.caps_lock = !g_modifiers.caps_lock;
            }
            return;
        case 0x1C:
            Emit(static_cast<std::uint16_t>(kernel::input::Key::Enter), pressed);
            return;
        case 0x0E:
            Emit(static_cast<std::uint16_t>(kernel::input::Key::Backspace), pressed);
            return;
        case 0x0F:
            Emit(static_cast<std::uint16_t>(kernel::input::Key::Tab), pressed);
            return;
        case 0x01:
            Emit(static_cast<std::uint16_t>(kernel::input::Key::Escape), pressed);
            return;
        default:
            Emit(Translate(code, g_modifiers.shift), pressed);
            return;
        }
    }

    std::uint8_t g_packet[3]{};
    std::size_t g_packet_count = 0;

    void OnMouseByte(std::uint8_t byte) {
        if (g_packet_count == 0 && (byte & 0x08) == 0) {
            // Paquet désynchronisé : attendre le prochain octet d'en-tête.
            return;
        }

        g_packet[g_packet_count++] = byte;
        if (g_packet_count < 3) {
            return;
        }
        g_packet_count = 0;

        const std::uint8_t flags = g_packet[0];
        if ((flags & 0x08) == 0) {
            return;
        }

        auto sign_extend = [](std::uint8_t value) -> std::int16_t {
            const auto wide = static_cast<std::int16_t>(value);
            return (value & 0x80) != 0 ? static_cast<std::int16_t>(wide - 256)
                                       : wide;
        };

        const std::int16_t dx = sign_extend(g_packet[1]);
        const std::int16_t dy = static_cast<std::int16_t>(-sign_extend(g_packet[2]));

        g_cursor_x = static_cast<std::int16_t>(g_cursor_x + dx);
        g_cursor_y = static_cast<std::int16_t>(g_cursor_y + dy);
        if (g_cursor_x < 0) g_cursor_x = 0;
        if (g_cursor_y < 0) g_cursor_y = 0;
        if (g_cursor_x > 8191) g_cursor_x = 8191;
        if (g_cursor_y > 8191) g_cursor_y = 8191;

        const std::uint8_t buttons =
            static_cast<std::uint8_t>(((flags & 0x01) ? kernel::input::MOUSE_LEFT : 0) |
                                      ((flags & 0x02) ? kernel::input::MOUSE_RIGHT : 0) |
                                      ((flags & 0x04) ? kernel::input::MOUSE_MIDDLE : 0));
        g_buttons = buttons;

        (void)kernel::input::Publish(kernel::input::Event::MouseEvent(
            g_cursor_x, g_cursor_y, buttons, 0, g_modifiers));
    }

    void OnKeyboardInterrupt(const HAL::Interrupt::Frame&) {
        const std::uint8_t status = HAL::IO::PortIn8(PS2_STATUS);
        if ((status & STATUS_OUTPUT_FULL) == 0 || (status & STATUS_AUX_DATA) != 0) {
            return;
        }
        OnKeyboardByte(HAL::IO::PortIn8(PS2_DATA));
    }

    void OnMouseInterrupt(const HAL::Interrupt::Frame&) {
        const std::uint8_t status = HAL::IO::PortIn8(PS2_STATUS);
        if ((status & STATUS_OUTPUT_FULL) == 0 || (status & STATUS_AUX_DATA) == 0) {
            return;
        }
        OnMouseByte(HAL::IO::PortIn8(PS2_DATA));
    }

    bool InitialiseController() {
        // Désactiver les deux ports le temps de la configuration : les octets
        // résiduels d'un pilote précédent ne doivent pas être pris pour les
        // réponses de nos commandes.
        SendCommand(0xAD);
        SendCommand(0xA7);
        Drain();

        SendCommand(0x20);
        if (!WaitOutputFull()) {
            return false;
        }
        std::uint8_t config = HAL::IO::PortIn8(PS2_DATA);

        config = static_cast<std::uint8_t>((config | CONFIG_KEYBOARD_IRQ |
                                            CONFIG_MOUSE_IRQ | CONFIG_TRANSLATION) &
                                           ~(1u << 4) & ~(1u << 5));
        SendCommand(0x60);
        SendData(config);

        SendCommand(0xAE);
        SendCommand(0xA8);

        Drain();
        return true;
    }

    bool InitialiseKeyboard() {
        SendData(0xF6); // valeurs par défaut
        (void)ReadData();
        SendData(0xF4); // activation du balayage
        const std::uint8_t ack = ReadData();
        return ack == 0xFA;
    }

    bool InitialiseMouse() {
        SendCommand(0xA8);
        SendCommand(0x20);
        if (!WaitOutputFull()) {
            return false;
        }
        std::uint8_t config = HAL::IO::PortIn8(PS2_DATA);
        config = static_cast<std::uint8_t>(config | CONFIG_MOUSE_IRQ);
        SendCommand(0x60);
        SendData(config);

        SendCommand(0xD4); // commande destinée au port auxiliaire
        SendData(0xF6);
        const std::uint8_t ack = ReadData();
        if (ack != 0xFA) {
            return false;
        }
        SendCommand(0xD4);
        SendData(0xF4);
        const std::uint8_t enabled = ReadData();
        return enabled == 0xFA;
    }

} /* namespace */

bool Initialise() {
    const HAL::CPU::InterruptGuard guard;

    if (!InitialiseController()) {
        return false;
    }

    g_keyboard = InitialiseKeyboard();
    g_mouse    = InitialiseMouse();

    if (!g_keyboard && !g_mouse) {
        return false;
    }

    if (g_keyboard) {
        (void)HAL::Interrupt::Register(HAL::Interrupt::ToVector(HAL::Interrupt::IRQ_KEYBOARD),
                                       &OnKeyboardInterrupt);
        HAL::Interrupt::Unmask(HAL::Interrupt::IRQ_KEYBOARD);
    }
    if (g_mouse) {
        (void)HAL::Interrupt::Register(HAL::Interrupt::ToVector(12),
                                       &OnMouseInterrupt);
        HAL::Interrupt::Unmask(12);
    }

    return true;
}

const char* Name() {
    if (g_keyboard && g_mouse) {
        return "PS/2 (clavier + souris)";
    }
    if (g_keyboard) {
        return "PS/2 (clavier)";
    }
    if (g_mouse) {
        return "PS/2 (souris)";
    }
    return "aucun";
}

} /* namespace arch::Input */
