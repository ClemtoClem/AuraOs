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

    constexpr std::uint8_t STATUS_OUTPUT_FULL = 1u << 0;
    constexpr std::uint8_t STATUS_INPUT_FULL  = 1u << 1;
    constexpr std::uint8_t STATUS_AUX_DATA    = 1u << 5;

    constexpr std::uint8_t CONFIG_KEYBOARD_IRQ = 1u << 0;
    constexpr std::uint8_t CONFIG_MOUSE_IRQ    = 1u << 1;
    constexpr std::uint8_t CONFIG_TRANSLATION  = 1u << 6;

    bool g_keyboard = false;
    bool g_mouse    = false;
    bool g_wheel    = false;



    bool         g_extended = false;
    std::uint8_t g_skip_bytes = 0;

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

    /// Decode le protocole PS/2 (prefixes E0/E1) et publie la touche
    /// physique. Modificateurs, repetition et disposition : userland.
    void OnKeyboardByte(std::uint8_t byte) {
        if (g_skip_bytes != 0) {
            --g_skip_bytes;
            return;
        }
        if (byte == 0xE0) {
            g_extended = true;
            return;
        }
        if (byte == 0xE1) {
            // Pause : E1 1D 45 E1 9D C5. Sans ce compteur, le 1D serait pris
            // pour Ctrl et le 45 pour Verr Num.
            g_extended  = false;
            g_skip_bytes = 5;
            return;
        }

        const bool pressed = (byte & 0x80) == 0;
        const std::uint8_t code = static_cast<std::uint8_t>(byte & 0x7F);
        const auto scancode = aura::kernel::input::FromSet1(code, g_extended);
        g_extended = false;

        if (scancode == aura::kernel::input::Scancode::Unknown) {
            return;
        }

        (void)aura::kernel::input::Publish(aura::kernel::input::RawEvent::Key(scancode, pressed));
    }

    std::uint8_t g_packet[4]{};
    std::size_t  g_packet_count = 0;

    [[nodiscard]] std::int16_t SignExtend9(std::uint8_t value, bool sign) {
        const auto wide = static_cast<std::int16_t>(value);
        if (sign) {
            return static_cast<std::int16_t>(wide | static_cast<std::int16_t>(0xFF00));
        }
        return wide;
    }

    void OnMouseByte(std::uint8_t byte) {
        const std::size_t packet_size = g_wheel ? 4 : 3;
        if (g_packet_count == 0 && (byte & 0x08) == 0) {
            // Paquet désynchronisé : attendre le prochain octet d'en-tête.
            return;
        }

        g_packet[g_packet_count++] = byte;
        if (g_packet_count < packet_size) {
            return;
        }
        g_packet_count = 0;

        const std::uint8_t flags = g_packet[0];
        if ((flags & 0x08) == 0) {
            return;
        }

        const std::int16_t dx = SignExtend9(g_packet[1], (flags & 0x10) != 0);
        const std::int16_t dy = static_cast<std::int16_t>(
            -SignExtend9(g_packet[2], (flags & 0x20) != 0));

        const std::uint8_t buttons = static_cast<std::uint8_t>(
            ((flags & 0x01) ? aura::kernel::input::POINTER_LEFT : 0) |
            ((flags & 0x02) ? aura::kernel::input::POINTER_RIGHT : 0) |
            ((flags & 0x04) ? aura::kernel::input::POINTER_MIDDLE : 0));
        // IntelliMouse : z positif vers l'utilisateur ; le contrat du noyau
        // compte la molette positive vers le haut, comme evdev.
        const std::int16_t wheel = g_wheel ? static_cast<std::int16_t>(
                                                 -static_cast<std::int8_t>(g_packet[3]))
                                           : std::int16_t{0};
        // Seul le paquet decode est publie : position absolue, bornes de
        // l'ecran et transitions de boutons sont l'affaire du userland.
        (void)aura::kernel::input::Publish(aura::kernel::input::RawEvent::Pointer(dx, dy, wheel, buttons));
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

    bool MouseCommand(std::uint8_t command, std::uint8_t value,
                      std::uint8_t& reply) {
        SendCommand(0xD4);
        SendData(command);
        if (ReadData() != 0xFA) {
            return false;
        }
        if (command == 0xF3) {
            SendCommand(0xD4);
            SendData(value);
            if (ReadData() != 0xFA) {
                return false;
            }
        }
        reply = command == 0xF2 ? ReadData() : 0xFA;
        return true;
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

        SendCommand(0xD4);
        SendData(0xF6);
        if (ReadData() != 0xFA) {
            return false;
        }

        // Séquence IntelliMouse : active la molette si le périphérique la
        // reconnaît. Un échec n'est pas fatal, on retombe sur trois octets.
        std::uint8_t reply = 0;
        if (MouseCommand(0xF3, 200, reply) &&
            MouseCommand(0xF3, 100, reply) &&
            MouseCommand(0xF3, 80, reply) &&
            MouseCommand(0xF2, 0, reply)) {
            g_wheel = reply == 3 || reply == 4;
        } else {
            g_wheel = false;
        }

        SendCommand(0xD4);
        SendData(0xF4);
        return ReadData() == 0xFA;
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
        return g_wheel ? "PS/2 (clavier + souris, molette)"
                       : "PS/2 (clavier + souris)";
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
