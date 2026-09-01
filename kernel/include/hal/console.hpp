#pragma once

/**
 * @brief Sortie de diagnostic bas niveau, disponible des les premieres
 *        instructions C++ du noyau (avant meme la MMU et les interruptions).
 *
 * x86_64 : ecran VGA texte 80x25 (0xB8000) + UART 16550 sur COM1 (0x3F8).
 * AArch64 : UART PL011 de la machine `virt` de QEMU (0x0900_0000).
 */

#include "types.hpp"

namespace HAL::Console {

    /// Palette 16 couleurs commune (mappee sur VGA, ignoree sur UART pure).
    enum class Color : std::uint8_t {
        Black = 0, Blue, Green, Cyan, Red, Magenta, Brown, LightGray,
        DarkGray, LightBlue, LightGreen, LightCyan, LightRed, LightMagenta,
        Yellow, White,
    };

    /**
     * @brief Initialiser les peripheriques de sortie disponibles.
     * @returns `false` si aucune sortie n'a pu etre initialisee.
     */
    bool Init(void);

    /// Ecrire un caractere ('\n' gère le retour à la ligne, '\t' la tabulation).
    void PutChar(char character);

    /// Ecrire `length` octets bruts.
    void Write(const char* text, std::size_t length);

    /// Ecrire une chaine terminee par '\0'.
    void WriteString(const char* text);

    /// Effacer l'ecran et replacer le curseur en haut a gauche.
    void Clear(void);

    /// Choisir la couleur des caracteres suivants.
    void SetColor(Color foreground, Color background);

} /* namespace HAL::Console */
