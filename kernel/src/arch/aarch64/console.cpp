/**
 * @file console_2.cpp
 * @brief Gestion de la console et de l'UART PL011 pour l'architecture ARM.
 */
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
    
    /// Données.
    constexpr VirtAddr UART_DR    = PL011_BASE + 0x00;
    
    /// Drapeaux d'état.
    constexpr VirtAddr UART_FR    = PL011_BASE + 0x18;
    
    /// Diviseur, partie entière.
    constexpr VirtAddr UART_IBRD  = PL011_BASE + 0x24;
    
    /// Diviseur, partie fractionnaire.
    constexpr VirtAddr UART_FBRD  = PL011_BASE + 0x28;
    
    /// Format de trame.
    constexpr VirtAddr UART_LCRH  = PL011_BASE + 0x2C;
    
    /// Contrôle.
    constexpr VirtAddr UART_CR    = PL011_BASE + 0x30;
    
    /// Masque d'interruptions.
    constexpr VirtAddr UART_IMSC  = PL011_BASE + 0x38;
    
    /// Acquittement d'interruptions.
    constexpr VirtAddr UART_ICR   = PL011_BASE + 0x44;
    
    /// File d'émission pleine.
    constexpr std::uint32_t FR_TX_FULL = 1u << 5;
    
    /// FIFO activées.
    constexpr std::uint32_t LCRH_FEN      = 1u << 4;
    
    /// 8 bits de données.
    constexpr std::uint32_t LCRH_WLEN_8   = 3u << 5;
    
    constexpr std::uint32_t CR_UART_ENABLE = 1u << 0;
    constexpr std::uint32_t CR_TX_ENABLE   = 1u << 8;
    constexpr std::uint32_t CR_RX_ENABLE   = 1u << 9;

    /// Le PL011 de QEMU est cadencé à 24 MHz ; on vise 115200 bauds.
    constexpr std::uint32_t UART_CLOCK = 24'000'000;
    constexpr std::uint32_t BAUD_RATE  = 115'200;

    bool g_ready = false;

    /**
     * @brief Tours d'attente avant d'abandonner un caractère.
     *
     * Une console qui se fige emporte tout le diagnostic avec elle : le noyau ne
     * peut plus **dire** qu'il va mal, et la panne se présente comme un gel inexplicable. Un UART absent, mal initialisé ou dont l'émulateur ne vide
     * jamais la file suffit à produire cela.
     *
     * Perdre un caractère est un moindre mal : la sortie se dégrade, le noyau
     * continue. La borne est large — bien plus que le temps d'émission d'un
     * octet même à 9600 bauds — pour ne jamais tronquer une sortie saine.
     */
    constexpr int TRANSMIT_SPINS = 100'000;
    
    [[nodiscard]] bool PutRaw(char character) {
        // Attendre que la FIFO d'émission ait de la place, sans quoi l'octet
        // serait purement et simplement perdu.
        for (int spins = 0; spins < TRANSMIT_SPINS; ++spins) {
            if ((IO::MmioRead32(UART_FR) & FR_TX_FULL) == 0) {
                IO::MmioWrite32(UART_DR, static_cast<std::uint32_t>(
                                             static_cast<std::uint8_t>(character)));
                return true;
            }
        }
        // La file ne s'est jamais vidée : le caractère est abandonné.
        return false;
    }

} /* namespace */

bool Init(void) {
    // L'UART doit être arrêté pendant la reprogrammation du débit.
    IO::MmioWrite32(UART_CR, 0);
    
    // Purger toutes les interruptions en attente.
    IO::MmioWrite32(UART_ICR, 0x7FF);
    
    // Diviseur = horloge / (16 * débit), la partie fractionnaire étant exprimée
    // en soixante-quatrièmes.
    const std::uint32_t divisor = (UART_CLOCK * 4) / BAUD_RATE;
    IO::MmioWrite32(UART_IBRD, divisor / 64);
    IO::MmioWrite32(UART_FBRD, divisor % 64);

    IO::MmioWrite32(UART_LCRH, LCRH_FEN | LCRH_WLEN_8);
    
    // Fonctionnement en scrutation pour l'instant.
    IO::MmioWrite32(UART_IMSC, 0);
    IO::MmioWrite32(UART_CR, CR_UART_ENABLE | CR_TX_ENABLE | CR_RX_ENABLE);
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
 * @brief Cette machine n'a pas d'écran texte.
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