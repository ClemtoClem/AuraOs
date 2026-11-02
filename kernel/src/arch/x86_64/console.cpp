#include "hal/console.hpp"

#include "hal/io.hpp"
#include "kernel/string.hpp"
#include "vga_font.hpp"

namespace HAL::Console {

namespace {

    // ====================================================
    // ÉCRAN VGA TEXTE 80x25 — la matrice
    // ====================================================
    constexpr VirtAddr      VGA_BUFFER = 0x000B8000;
    constexpr std::uint16_t VGA_WIDTH  = 80;
    constexpr std::uint16_t VGA_HEIGHT = 25;

    // Ports du contrôleur CRT : on écrit l'index du registre dans 0x3D4 puis sa
    // valeur dans 0x3D5.
    constexpr std::uint16_t CRTC_INDEX       = 0x3D4;
    constexpr std::uint16_t CRTC_DATA        = 0x3D5;
    constexpr std::uint8_t  CRTC_CURSOR_HIGH = 0x0E;
    constexpr std::uint8_t  CRTC_CURSOR_LOW  = 0x0F;

    volatile std::uint16_t* VgaCells() {
        return reinterpret_cast<volatile std::uint16_t*>(VGA_BUFFER);
    }

    /**
     * @brief Traduire un point de code Unicode vers la page de code 437.
     *
     * ## Pourquoi cette table existe
     *
     * Le générateur de caractères d'un écran VGA n'est pas de l'ASCII : c'est la
     * page de code 437, celle du PC d'origine. Elle attribue les positions 0x80
     * à 0xFF à des lettres accentuées, des symboles et — c'est ce qui nous
     * intéresse — **un jeu complet de traits de cadre**.
     *
     * Sans traduction, chaque caractère accentué arrivait sous forme de ses deux
     * octets UTF-8, affichés comme deux glyphes sans rapport : « amorçage »
     * devenait « amorÃ§age ». La table remet chaque point de code à sa place.
     *
     * ## Ce qu'elle couvre, et ce qui lui manque
     *
     * Tout le français y est — é è à ç ù â ê î ô û ë ï ü ö ÿ — **sauf l'e dans
     * l'o**, qu'aucun PC n'a jamais eu. Le moteur lui substitue « oe », ce qu'il
     * est seul à pouvoir faire : cela coûte deux cellules pour un point de code.
     *
     * @returns 0 si le point de code n'a pas de représentation. La valeur est
     *          sans ambiguïté : la position 0 de la page 437 est le caractère
     *          nul, qu'on n'affiche jamais.
     */
    [[nodiscard]] std::uint8_t ToCp437(char32_t codepoint) {
        // L'ASCII imprimable occupe les mêmes positions dans les deux jeux.
        if (codepoint >= 0x20 && codepoint < 0x7F) {
            return static_cast<std::uint8_t>(codepoint);
        }

        switch (codepoint) {
        // --- Lettres accentuées, positions 0x80 à 0xA7 ---
        case U'Ç': return 0x80;  case U'ü': return 0x81;  case U'é': return 0x82;
        case U'â': return 0x83;  case U'ä': return 0x84;  case U'à': return 0x85;
        case U'å': return 0x86;  case U'ç': return 0x87;  case U'ê': return 0x88;
        case U'ë': return 0x89;  case U'è': return 0x8A;  case U'ï': return 0x8B;
        case U'î': return 0x8C;  case U'ì': return 0x8D;  case U'Ä': return 0x8E;
        case U'Å': return 0x8F;  case U'É': return 0x90;  case U'æ': return 0x91;
        case U'Æ': return 0x92;  case U'ô': return 0x93;  case U'ö': return 0x94;
        case U'ò': return 0x95;  case U'û': return 0x96;  case U'ù': return 0x97;
        case U'ÿ': return 0x98;  case U'Ö': return 0x99;  case U'Ü': return 0x9A;
        case U'¢': return 0x9B;  case U'£': return 0x9C;  case U'¥': return 0x9D;
        case U'ƒ': return 0x9F;  case U'á': return 0xA0;  case U'í': return 0xA1;
        case U'ó': return 0xA2;  case U'ú': return 0xA3;  case U'ñ': return 0xA4;
        case U'Ñ': return 0xA5;  case U'ª': return 0xA6;  case U'º': return 0xA7;
        case U'¿': return 0xA8;  case U'¬': return 0xAA;  case U'½': return 0xAB;
        case U'¼': return 0xAC;  case U'¡': return 0xAD;  case U'«': return 0xAE;
        case U'»': return 0xAF;

        // --- Nuances et blocs, positions 0xB0 à 0xB2 et 0xDB à 0xDF ---
        case U'░': return 0xB0;  case U'▒': return 0xB1;  case U'▓': return 0xB2;
        case U'█': return 0xDB;  case U'▄': return 0xDC;  case U'▌': return 0xDD;
        case U'▐': return 0xDE;  case U'▀': return 0xDF;

        // --- Traits simples ---
        case U'│': return 0xB3;  case U'┤': return 0xB4;  case U'┐': return 0xBF;
        case U'└': return 0xC0;  case U'┴': return 0xC1;  case U'┬': return 0xC2;
        case U'├': return 0xC3;  case U'─': return 0xC4;  case U'┼': return 0xC5;
        case U'┘': return 0xD9;  case U'┌': return 0xDA;

        // --- Traits doubles ---
        case U'╣': return 0xB9;  case U'║': return 0xBA;  case U'╗': return 0xBB;
        case U'╝': return 0xBC;  case U'╚': return 0xC8;  case U'╔': return 0xC9;
        case U'╩': return 0xCA;  case U'╦': return 0xCB;  case U'╠': return 0xCC;
        case U'═': return 0xCD;  case U'╬': return 0xCE;

        // --- Coins mixtes simple/double ---
        case U'╡': return 0xB5;  case U'╢': return 0xB6;  case U'╖': return 0xB7;
        case U'╕': return 0xB8;  case U'╜': return 0xBD;  case U'╛': return 0xBE;
        case U'╞': return 0xC6;  case U'╟': return 0xC7;  case U'╧': return 0xCF;
        case U'╨': return 0xD0;  case U'╤': return 0xD1;  case U'╥': return 0xD2;
        case U'╙': return 0xD3;  case U'╘': return 0xD4;  case U'╒': return 0xD5;
        case U'╓': return 0xD6;  case U'╫': return 0xD7;  case U'╪': return 0xD8;

        // --- Symboles utiles aux diagnostics ---
        case U'ß': return 0xE1;  case U'µ': return 0xE6;  case U'±': return 0xF1;
        case U'÷': return 0xF6;  case U'°': return 0xF8;  case U'·': return 0xFA;
        case U'²': return 0xFD;  case U'≈': return 0xF7;  case U'→': return 0x1A;
        case U'←': return 0x1B;  case U'↑': return 0x18;  case U'↓': return 0x19;

        // --- L'e dans l'o, s'il a pu être installé ---
        //
        // Absent de la page 437, il n'existe que si `VgaFont` a réussi à le
        // dessiner dans deux positions réaffectées. Sinon on rend 0, et le
        // moteur retombe sur son substitut en deux lettres : ne jamais annoncer
        // un glyphe que le matériel afficherait comme une peseta.
        case U'œ':
            return x86_64::VgaFont::HasFrenchGlyphs() ? x86_64::VgaFont::SLOT_OE_LOWER
                                                      : std::uint8_t{0};
        case U'Œ':
            return x86_64::VgaFont::HasFrenchGlyphs() ? x86_64::VgaFont::SLOT_OE_UPPER
                                                      : std::uint8_t{0};

        default: return 0;
        }
    }

    // ====================================================
    // UART 16550 SUR COM1
    // ====================================================
    constexpr std::uint16_t COM1 = 0x3F8;

    constexpr std::uint16_t UART_DATA             = 0; ///< Émission/réception (DLAB=0)
    constexpr std::uint16_t UART_INTERRUPT_ENABLE = 1;
    constexpr std::uint16_t UART_FIFO_CONTROL     = 2;
    constexpr std::uint16_t UART_LINE_CONTROL     = 3;
    constexpr std::uint16_t UART_MODEM_CONTROL    = 4;
    constexpr std::uint16_t UART_LINE_STATUS      = 5;

    constexpr std::uint8_t LINE_STATUS_TX_EMPTY = 0x20;

    bool g_serial_ready = false;

    bool SerialInit() {
        IO::PortOut8(COM1 + UART_INTERRUPT_ENABLE, 0x00); ///< Aucune interruption
        IO::PortOut8(COM1 + UART_LINE_CONTROL, 0x80);     ///< DLAB = 1 : accès au diviseur
        IO::PortOut8(COM1 + UART_DATA, 0x01);             ///< Diviseur bas : 115200 bauds
        IO::PortOut8(COM1 + UART_INTERRUPT_ENABLE, 0x00); ///< Diviseur haut
        IO::PortOut8(COM1 + UART_LINE_CONTROL, 0x03);     ///< 8 bits, sans parité, 1 stop
        IO::PortOut8(COM1 + UART_FIFO_CONTROL, 0xC7);     ///< FIFO activées, seuil 14 octets
        IO::PortOut8(COM1 + UART_MODEM_CONTROL, 0x0B);    ///< DTR + RTS + OUT2 (ligne IRQ)

        // Test de bouclage : si l'octet émis ne revient pas, aucun UART n'est
        // présent et on évite de bloquer sur une file d'émission qui ne se vide
        // jamais.
        IO::PortOut8(COM1 + UART_MODEM_CONTROL, 0x1E);    ///< Mode loopback
        IO::PortOut8(COM1 + UART_DATA, 0xAE);
        const bool present = IO::PortIn8(COM1 + UART_DATA) == 0xAE;

        IO::PortOut8(COM1 + UART_MODEM_CONTROL, 0x0B);    ///< Retour en mode normal
        return present;
    }

    /**
     * @brief Tours d'attente avant d'abandonner un caractère.
     *
     * Une console qui se fige emporte tout le diagnostic avec elle : le noyau ne
     * peut plus **dire** qu'il va mal, et la panne se présente comme un gel
     * inexplicable. Un UART absent, mal initialisé ou dont l'émulateur ne vide
     * jamais la file suffit à produire cela.
     *
     * Perdre un caractère est un moindre mal : la sortie se dégrade, le noyau
     * continue. La borne est large — bien plus que le temps d'émission d'un
     * octet même à 9600 bauds — pour ne jamais tronquer une sortie saine.
     */
    constexpr int TRANSMIT_SPINS = 100'000;
    [[nodiscard]] bool SerialPutChar(char character) {
        if (!g_serial_ready) {
            // Pas d'UART : ce n'est pas un échec, il n'y a simplement rien là.
            return true;
        }

        for (int spins = 0; spins < TRANSMIT_SPINS; ++spins) {
            if ((IO::PortIn8(COM1 + UART_LINE_STATUS) & LINE_STATUS_TX_EMPTY) != 0) {
                IO::PortOut8(COM1 + UART_DATA, static_cast<std::uint8_t>(character));
                return true;
            }
        }

        // La file ne s'est jamais vidée : le caractère est abandonné, et le
        // moteur en est informé.
        return false;
    }

} /* namespace */

bool Init(void) {
    g_serial_ready = SerialInit();

    // L'e dans l'o, dessiné dans deux positions de la table de glyphes. C'est le
    // seul moment sûr pour le faire : un seul cœur existe, et rien n'écrit
    // encore à l'écran pendant que la mémoire de texte est déprojetée. L'échec
    // n'est pas fatal — le moteur garde alors son repli « oe ».
    (void)x86_64::VgaFont::InstallFrenchGlyphs();

    // L'écran texte est effacé par le moteur, qui connaît l'attribut courant.
    // La HAL ne fait qu'ouvrir les périphériques.
    return true;
}

bool WriteBytes(const char* bytes, std::size_t length) {
    if (bytes == nullptr) {
        return false;
    }

    bool complete = true;
    for (std::size_t index = 0; index < length; ++index) {
        // Le port série reçoit une fin de ligne complète : c'est ce qu'attendent
        // les terminaux auxquels QEMU redirige COM1.
        if (bytes[index] == '\n') {
            complete &= SerialPutChar('\r');
        }
        complete &= SerialPutChar(bytes[index]);
    }
    return complete;
}

bool HasMatrix(void) {
    return true;
}

Size MatrixSize(void) {
    return Size{VGA_HEIGHT, VGA_WIDTH};
}

bool MatrixWriteCell(std::uint16_t row, std::uint16_t column, char32_t codepoint,
                     std::uint8_t attribute) {
    if (row >= VGA_HEIGHT || column >= VGA_WIDTH) {
        return false;
    }

    const std::uint8_t glyph = ToCp437(codepoint);
    if (glyph == 0) {
        // Aucune représentation. La cellule est laissée **intacte** : c'est au
        // moteur de choisir un substitut, lui seul pouvant en dépenser deux.
        return false;
    }

    VgaCells()[row * VGA_WIDTH + column] =
        static_cast<std::uint16_t>(glyph) |
        static_cast<std::uint16_t>(static_cast<std::uint16_t>(attribute) << 8);
    return true;
}

void MatrixScrollUp(std::uint8_t attribute) {
    volatile std::uint16_t* cells = VgaCells();

    for (std::uint16_t row = 1; row < VGA_HEIGHT; ++row) {
        for (std::uint16_t column = 0; column < VGA_WIDTH; ++column) {
            cells[(row - 1) * VGA_WIDTH + column] = cells[row * VGA_WIDTH + column];
        }
    }

    const auto blank = static_cast<std::uint16_t>(
        ' ' | static_cast<std::uint16_t>(static_cast<std::uint16_t>(attribute) << 8));
    for (std::uint16_t column = 0; column < VGA_WIDTH; ++column) {
        cells[(VGA_HEIGHT - 1) * VGA_WIDTH + column] = blank;
    }
}

void MatrixSetCursor(std::uint16_t row, std::uint16_t column) {
    const auto position = static_cast<std::uint16_t>(row * VGA_WIDTH + column);

    IO::PortOut8(CRTC_INDEX, CRTC_CURSOR_LOW);
    IO::PortOut8(CRTC_DATA, static_cast<std::uint8_t>(position & 0xFF));
    IO::PortOut8(CRTC_INDEX, CRTC_CURSOR_HIGH);
    IO::PortOut8(CRTC_DATA, static_cast<std::uint8_t>(position >> 8));
}

} /* namespace HAL::Console */