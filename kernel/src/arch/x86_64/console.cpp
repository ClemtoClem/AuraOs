#include "hal/console.hpp"

#include "hal/io.hpp"
#include "kernel/string.hpp"

namespace HAL::Console {

namespace {

    // ====================================================
    // ÉCRAN VGA TEXTE 80x25
    // ====================================================

    constexpr VirtAddr    VGA_BUFFER = 0x000B8000;
    constexpr std::size_t VGA_WIDTH  = 80;
    constexpr std::size_t VGA_HEIGHT = 25;

    // Ports du contrôleur CRT : on écrit l'index du registre dans 0x3D4 puis sa
    // valeur dans 0x3D5.
    constexpr std::uint16_t CRTC_INDEX = 0x3D4;
    constexpr std::uint16_t CRTC_DATA  = 0x3D5;
    constexpr std::uint8_t  CRTC_CURSOR_HIGH = 0x0E;
    constexpr std::uint8_t  CRTC_CURSOR_LOW  = 0x0F;

    std::size_t  g_column    = 0;
    std::size_t  g_row       = 0;
    std::uint8_t g_attribute = 0x07; // Gris clair sur noir

    volatile std::uint16_t* VgaCells() {
        return reinterpret_cast<volatile std::uint16_t*>(VGA_BUFFER);
    }

    std::uint16_t Cell(char character) {
        return static_cast<std::uint16_t>(static_cast<std::uint8_t>(character)) |
               static_cast<std::uint16_t>(g_attribute) << 8;
    }

    void UpdateHardwareCursor() {
        const auto position = static_cast<std::uint16_t>(g_row * VGA_WIDTH + g_column);

        IO::PortOut8(CRTC_INDEX, CRTC_CURSOR_LOW);
        IO::PortOut8(CRTC_DATA, static_cast<std::uint8_t>(position & 0xFF));
        IO::PortOut8(CRTC_INDEX, CRTC_CURSOR_HIGH);
        IO::PortOut8(CRTC_DATA, static_cast<std::uint8_t>(position >> 8));
    }

    void Scroll() {
        volatile std::uint16_t* cells = VgaCells();

        for (std::size_t row = 1; row < VGA_HEIGHT; ++row) {
            for (std::size_t column = 0; column < VGA_WIDTH; ++column) {
                cells[(row - 1) * VGA_WIDTH + column] = cells[row * VGA_WIDTH + column];
            }
        }

        for (std::size_t column = 0; column < VGA_WIDTH; ++column) {
            cells[(VGA_HEIGHT - 1) * VGA_WIDTH + column] = Cell(' ');
        }

        g_row = VGA_HEIGHT - 1;
    }

    void VgaNewLine() {
        g_column = 0;
        if (++g_row >= VGA_HEIGHT) {
            Scroll();
        }
    }

    void VgaPutChar(char character) {
        switch (character) {
        case '\n':
            VgaNewLine();
            return;

        case '\r':
            g_column = 0;
            return;

        case '\t':
            // Tabulation alignée sur le multiple de 4 suivant.
            do {
                VgaPutChar(' ');
            } while ((g_column % 4) != 0 && g_column != 0);
            return;

        case '\b':
            if (g_column > 0) {
                --g_column;
                VgaCells()[g_row * VGA_WIDTH + g_column] = Cell(' ');
            }
            return;

        default:
            break;
        }

        VgaCells()[g_row * VGA_WIDTH + g_column] = Cell(character);
        if (++g_column >= VGA_WIDTH) {
            VgaNewLine();
        }
    }

    // ====================================================
    // UART 16550 SUR COM1
    // ====================================================

    constexpr std::uint16_t COM1 = 0x3F8;

    constexpr std::uint16_t UART_DATA            = 0; // Émission/réception (DLAB=0)
    constexpr std::uint16_t UART_INTERRUPT_ENABLE= 1;
    constexpr std::uint16_t UART_FIFO_CONTROL    = 2;
    constexpr std::uint16_t UART_LINE_CONTROL    = 3;
    constexpr std::uint16_t UART_MODEM_CONTROL   = 4;
    constexpr std::uint16_t UART_LINE_STATUS     = 5;

    constexpr std::uint8_t LINE_STATUS_TX_EMPTY = 0x20;

    bool g_serial_ready = false;

    bool SerialInit() {
        IO::PortOut8(COM1 + UART_INTERRUPT_ENABLE, 0x00); // Aucune interruption
        IO::PortOut8(COM1 + UART_LINE_CONTROL, 0x80);     // DLAB = 1 : accès au diviseur
        IO::PortOut8(COM1 + UART_DATA, 0x01);             // Diviseur bas  : 115200 bauds
        IO::PortOut8(COM1 + UART_INTERRUPT_ENABLE, 0x00); // Diviseur haut
        IO::PortOut8(COM1 + UART_LINE_CONTROL, 0x03);     // 8 bits, sans parité, 1 stop
        IO::PortOut8(COM1 + UART_FIFO_CONTROL, 0xC7);     // FIFO activées, seuil 14 octets
        IO::PortOut8(COM1 + UART_MODEM_CONTROL, 0x0B);    // DTR + RTS + OUT2 (ligne IRQ)

        // Test de bouclage : si l'octet émis ne revient pas, aucun UART n'est
        // présent et on évite de bloquer sur une file d'émission qui ne se vide
        // jamais.
        IO::PortOut8(COM1 + UART_MODEM_CONTROL, 0x1E);    // Mode loopback
        IO::PortOut8(COM1 + UART_DATA, 0xAE);
        const bool present = IO::PortIn8(COM1 + UART_DATA) == 0xAE;

        IO::PortOut8(COM1 + UART_MODEM_CONTROL, 0x0B);    // Retour en mode normal
        return present;
    }

    void SerialPutChar(char character) {
        if (!g_serial_ready) {
            return;
        }

        while ((IO::PortIn8(COM1 + UART_LINE_STATUS) & LINE_STATUS_TX_EMPTY) == 0) {
        }
        IO::PortOut8(COM1 + UART_DATA, static_cast<std::uint8_t>(character));
    }

} /* namespace */

bool Init(void) {
    g_serial_ready = SerialInit();

    g_attribute = 0x07;
    Clear();

    return true;
}

void Clear(void) {
    volatile std::uint16_t* cells = VgaCells();
    for (std::size_t index = 0; index < VGA_WIDTH * VGA_HEIGHT; ++index) {
        cells[index] = Cell(' ');
    }

    g_row    = 0;
    g_column = 0;
    UpdateHardwareCursor();
}

void PutChar(char character) {
    // Le port série reçoit une fin de ligne complète : c'est ce qu'attendent les
    // terminaux auxquels QEMU redirige COM1.
    if (character == '\n') {
        SerialPutChar('\r');
    }
    SerialPutChar(character);

    VgaPutChar(character);
    UpdateHardwareCursor();
}

void Write(const char* text, std::size_t length) {
    for (std::size_t index = 0; index < length; ++index) {
        PutChar(text[index]);
    }
}

void WriteString(const char* text) {
    if (text == nullptr) {
        return;
    }
    Write(text, strlen(text));
}

void SetColor(Color foreground, Color background) {
    g_attribute = static_cast<std::uint8_t>(
        (static_cast<std::uint8_t>(background) << 4) | static_cast<std::uint8_t>(foreground));
}

} /* namespace HAL::Console */
