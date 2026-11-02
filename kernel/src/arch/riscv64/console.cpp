#include "hal/console.hpp"

#include "hal/io.hpp"
#include "kernel/string.hpp"
#include "sbi.hpp"

namespace HAL::Console {

namespace {

    /**
     * @brief UART NS16550A
     * 
     * C'est le même contrôleur que le COM1 du PC, mais projeté en mémoire au
     * lieu d'être derrière des ports d'E/S : la logique des registres est donc
     * identique à celle de l'implémentation x86_64, seul l'accès change.
     */
    constexpr VirtAddr UART_BASE = 0x1000'0000; ///< Machine `virt` de QEMU
    constexpr VirtAddr UART_DATA             = UART_BASE + 0; ///< Émission/réception
    constexpr VirtAddr UART_INTERRUPT_ENABLE = UART_BASE + 1;
    constexpr VirtAddr UART_FIFO_CONTROL     = UART_BASE + 2;
    constexpr VirtAddr UART_LINE_CONTROL     = UART_BASE + 3;
    constexpr VirtAddr UART_MODEM_CONTROL    = UART_BASE + 4;
    constexpr VirtAddr UART_LINE_STATUS      = UART_BASE + 5;

    constexpr std::uint8_t LINE_STATUS_TX_EMPTY = 0x20;

    bool g_ready = false;

    /**
     * @brief Tours d'attente avant d'abandonner un caractère.
     *
     * Une console qui se fige emporte tout le diagnostic avec elle : le noyau ne
     * peut plus **dire** qu'il va mal, et la panne se présente comme un gel inexplicable. 
     * Un UART absent, mal initialisé ou dont l’émulateur ne vide jamais la file suffit à produire cela.
     *
     * Perdre un caractère est un moindre mal : la sortie se dégrade, le noyau
     * continue. La borne est large — bien plus que le temps d'émission d'un
     * octet même à 9600 bauds — pour ne jamais tronquer une sortie saine.
     */
    constexpr int TRANSMIT_SPINS = 100'000;

    /**
     * @brief Émet un caractère brut sur l'UART.
     * @param character Le caractère à émettre.
     * @return true si le caractère a été transmis, false en cas d'abandon.
     */
    [[nodiscard]] bool PutRaw(char character) {
        // Attendre que le registre d'émission se libère, sans quoi l'octet
        // écraserait le précédent.
        for (int spins = 0; spins < TRANSMIT_SPINS; ++spins) {
            if ((IO::MmioRead8(UART_LINE_STATUS) & LINE_STATUS_TX_EMPTY) != 0) {
                IO::MmioWrite8(UART_DATA, static_cast<std::uint8_t>(character));
                return true;
            }
        }
        // La file ne s'est jamais vidée : le caractère est abandonné.
        return false;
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

    g_ready = true;
    return true;
}

bool WriteBytes(const char* bytes, std::size_t length) {
    if (bytes == nullptr) {
        return false;
    }

    bool complete = true;
    for (std::size_t index = 0; index < length; ++index) {
        // Le terminal à l'autre bout attend une fin de ligne complète.
        if (bytes[index] == '\n') {
            complete &= PutRaw('\r');
        }
        complete &= PutRaw(bytes[index]);
    }
    return complete;
}

/**
 * @brief Indique si la machine dispose d'un écran texte.
 * @return false, car cette machine n'a pas d'écran texte.
 *
 * La machine `virt` de QEMU n'expose aucune sortie graphique : son unique
 * console est l'UART. Le moteur de terminal s'en accommode — il transmet les
 * octets tels quels, et le terminal à l'autre bout fait le reste, y compris
 * l'UTF-8 et les séquences d'échappement, mieux que le noyau ne le ferait.
 *
 * Les primitives de matrice existent donc pour la forme, et ne font rien. Le
 * jour où un framebuffer sera piloté ici, c'est ce bloc qui changera, et lui
 * seul : ni le moteur ni la façade n'ont à savoir laquelle des deux sorties
 * existe.
 */
bool HasMatrix(void) {
    return false;
}

Size MatrixSize(void) {
    return Size{};
}

bool MatrixWriteCell(std::uint16_t, std::uint16_t, char32_t, std::uint8_t) {
    return false;
}

void MatrixScrollUp(std::uint8_t) {}

void MatrixSetCursor(std::uint16_t, std::uint16_t) {}

} /* namespace HAL::Console */