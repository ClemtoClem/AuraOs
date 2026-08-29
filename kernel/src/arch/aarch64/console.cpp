#include "hal/console.hpp"

#include "hal/io.hpp"
#include "kernel/string.hpp"

namespace HAL::Console {

namespace {

    // ====================================================
    // UART PL011 (ARM PrimeCell)
    // ====================================================

    /// Adresse du premier PL011 sur la machine `virt` de QEMU.
    constexpr VirtAddr PL011_BASE = 0x0900'0000;

    constexpr VirtAddr UART_DR    = PL011_BASE + 0x00; // Données
    constexpr VirtAddr UART_FR    = PL011_BASE + 0x18; // Drapeaux d'état
    constexpr VirtAddr UART_IBRD  = PL011_BASE + 0x24; // Diviseur, partie entière
    constexpr VirtAddr UART_FBRD  = PL011_BASE + 0x28; // Diviseur, partie fractionnaire
    constexpr VirtAddr UART_LCRH  = PL011_BASE + 0x2C; // Format de trame
    constexpr VirtAddr UART_CR    = PL011_BASE + 0x30; // Contrôle
    constexpr VirtAddr UART_IMSC  = PL011_BASE + 0x38; // Masque d'interruptions
    constexpr VirtAddr UART_ICR   = PL011_BASE + 0x44; // Acquittement d'interruptions

    constexpr std::uint32_t FR_TX_FULL = 1u << 5; // File d'émission pleine

    constexpr std::uint32_t LCRH_FEN      = 1u << 4; // FIFO activées
    constexpr std::uint32_t LCRH_WLEN_8   = 3u << 5; // 8 bits de données

    constexpr std::uint32_t CR_UART_ENABLE = 1u << 0;
    constexpr std::uint32_t CR_TX_ENABLE   = 1u << 8;
    constexpr std::uint32_t CR_RX_ENABLE   = 1u << 9;

    /// Le PL011 de QEMU est cadencé à 24 MHz ; on vise 115200 bauds.
    constexpr std::uint32_t UART_CLOCK = 24'000'000;
    constexpr std::uint32_t BAUD_RATE  = 115'200;

    bool g_ready = false;

    /// Compteur de colonne, utilisé uniquement pour la tabulation.
    std::size_t g_column = 0;

    void PutRaw(char character) {
        // Attendre que la FIFO d'émission ait de la place, sans quoi l'octet
        // serait purement et simplement perdu.
        while ((IO::MmioRead32(UART_FR) & FR_TX_FULL) != 0) {
        }
        IO::MmioWrite32(UART_DR, static_cast<std::uint32_t>(
                                     static_cast<std::uint8_t>(character)));
    }

} /* namespace */

bool Init(void) {
    // L'UART doit être arrêté pendant la reprogrammation du débit.
    IO::MmioWrite32(UART_CR, 0);
    IO::MmioWrite32(UART_ICR, 0x7FF); // Purger toutes les interruptions en attente

    // Diviseur = horloge / (16 * débit), la partie fractionnaire étant exprimée
    // en soixante-quatrièmes.
    const std::uint32_t divisor   = (UART_CLOCK * 4) / BAUD_RATE;
    IO::MmioWrite32(UART_IBRD, divisor / 64);
    IO::MmioWrite32(UART_FBRD, divisor % 64);

    IO::MmioWrite32(UART_LCRH, LCRH_FEN | LCRH_WLEN_8);
    IO::MmioWrite32(UART_IMSC, 0); // Fonctionnement en scrutation pour l'instant
    IO::MmioWrite32(UART_CR, CR_UART_ENABLE | CR_TX_ENABLE | CR_RX_ENABLE);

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
        0, 4, 2, 6, 1, 5, 3, 7, // Noir, bleu, vert, cyan, rouge, magenta, brun, gris
        0, 4, 2, 6, 1, 5, 3, 7, // Mêmes teintes, en version claire
    };

    const auto foreground_index = static_cast<std::uint8_t>(foreground) & 0x0F;
    const auto background_index = static_cast<std::uint8_t>(background) & 0x0F;
    const bool bright           = foreground_index >= 8;

    char sequence[] = "\033[0;3_;4_m";
    sequence[5] = static_cast<char>('0' + ANSI_CODE[foreground_index]);
    sequence[8] = static_cast<char>('0' + ANSI_CODE[background_index]);
    sequence[2] = bright ? '1' : '0'; // 1 = gras/vif, 0 = normal

    Write(sequence, sizeof(sequence) - 1);
}

} /* namespace HAL::Console */
