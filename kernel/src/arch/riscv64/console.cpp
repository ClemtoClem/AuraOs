#include "hal/console.hpp"

#include "hal/io.hpp"
#include "kernel/string.hpp"
#include "sbi.hpp"

namespace HAL::Console {

namespace {

    // ====================================================
    // UART NS16550A
    // ====================================================
    //
    // C'est le même contrôleur que le COM1 du PC, mais projeté en mémoire au
    // lieu d'être derrière des ports d'E/S : la logique des registres est donc
    // identique à celle de l'implémentation x86_64, seul l'accès change.

    constexpr VirtAddr UART_BASE = 0x1000'0000; // Machine `virt` de QEMU

    constexpr VirtAddr UART_DATA             = UART_BASE + 0; // Émission/réception
    constexpr VirtAddr UART_INTERRUPT_ENABLE = UART_BASE + 1;
    constexpr VirtAddr UART_FIFO_CONTROL     = UART_BASE + 2;
    constexpr VirtAddr UART_LINE_CONTROL     = UART_BASE + 3;
    constexpr VirtAddr UART_MODEM_CONTROL    = UART_BASE + 4;
    constexpr VirtAddr UART_LINE_STATUS      = UART_BASE + 5;

    constexpr std::uint8_t LINE_STATUS_TX_EMPTY = 0x20;

    bool        g_ready  = false;
    std::size_t g_column = 0;

    void PutRaw(char character) {
        // Attendre que le registre d'émission se libère, sans quoi l'octet
        // écraserait le précédent.
        while ((IO::MmioRead8(UART_LINE_STATUS) & LINE_STATUS_TX_EMPTY) == 0) {
        }
        IO::MmioWrite8(UART_DATA, static_cast<std::uint8_t>(character));
    }

} /* namespace */

bool Init(void) {
    IO::MmioWrite8(UART_INTERRUPT_ENABLE, 0x00); // Aucune interruption : scrutation
    IO::MmioWrite8(UART_LINE_CONTROL, 0x80);     // DLAB = 1 : accès au diviseur
    IO::MmioWrite8(UART_DATA, 0x01);             // Diviseur bas
    IO::MmioWrite8(UART_INTERRUPT_ENABLE, 0x00); // Diviseur haut
    IO::MmioWrite8(UART_LINE_CONTROL, 0x03);     // 8 bits, sans parité, 1 stop
    IO::MmioWrite8(UART_FIFO_CONTROL, 0xC7);     // FIFO activées, seuil 14 octets
    IO::MmioWrite8(UART_MODEM_CONTROL, 0x0B);    // DTR + RTS + OUT2

    IO::Barrier();

    g_ready  = true;
    g_column = 0;
    return true;
}

void Clear(void) {
    // Un terminal série n'a pas de mémoire d'écran : on lui demande d'effacer
    // via les séquences ANSI (2J efface tout, H replace le curseur).
    WriteString("\033[2J\033[H");
    g_column = 0;
}

void PutChar(char character) {
    if (!g_ready) {
        // Avant l'initialisation de l'UART, le firmware sait encore écrire pour
        // nous : c'est le seul moyen de rapporter une panne très précoce.
        riscv64::SBI::Call(riscv64::SBI::LEGACY_CONSOLE_PUTCHAR, 0,
                           static_cast<std::uint8_t>(character));
        return;
    }

    switch (character) {
    case '\n':
        PutRaw('\r'); // Les terminaux attendent CR+LF
        PutRaw('\n');
        g_column = 0;
        return;

    case '\r':
        PutRaw('\r');
        g_column = 0;
        return;

    case '\t':
        do {
            PutRaw(' ');
            ++g_column;
        } while ((g_column % 4) != 0);
        return;

    default:
        PutRaw(character);
        ++g_column;
        return;
    }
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
    if (!g_ready) {
        return;
    }

    // Traduction de la palette 16 couleurs vers les codes SGR ANSI : les huit
    // premières couleurs sont les codes normaux, les huit suivantes leurs
    // variantes vives.
    static constexpr std::uint8_t ANSI_CODE[16] = {
        0, 4, 2, 6, 1, 5, 3, 7,
        0, 4, 2, 6, 1, 5, 3, 7,
    };

    const auto foreground_index = static_cast<std::uint8_t>(foreground) & 0x0F;
    const auto background_index = static_cast<std::uint8_t>(background) & 0x0F;

    char sequence[] = "\033[0;3_;4_m";
    sequence[5] = static_cast<char>('0' + ANSI_CODE[foreground_index]);
    sequence[8] = static_cast<char>('0' + ANSI_CODE[background_index]);
    sequence[2] = (foreground_index >= 8) ? '1' : '0'; // 1 = vif, 0 = normal

    Write(sequence, sizeof(sequence) - 1);
}

} /* namespace HAL::Console */
