#pragma once

/**
 * @brief Couche de formatage au-dessus de HAL::Console.
 *
 * HAL::Console ne sait qu'ecrire des octets ; c'est ici qu'on ajoute le
 * formatage, sans dependre d'aucune bibliotheque standard.
 */

#include <cstdarg>
#include <cstddef>
#include <cstdint>

#include "hal/console.hpp"

namespace kernel::Console {

    using Color = HAL::Console::Color;

    /// Ecrire une chaine terminee par '\0'.
    void Print(const char* text);

    /// Ecrire une chaine suivie d'un retour a la ligne.
    void PrintLine(const char* text);

    /**
     * @brief Ecriture formatee.
     *
     * Specificateurs geres : %c %s %d %i %u %x %X %p %% ,
     * avec les modificateurs de largeur numerique ("%8x"), le remplissage par
     * zeros ("%016x") et les longueurs `l` / `ll` / `z`.
     */
    [[gnu::format(printf, 1, 2)]]
    void Printf(const char* format, ...);

    /// Variante prenant une liste d'arguments deja constituee.
    void VPrintf(const char* format, va_list arguments);

    /// Choisir la couleur des caracteres suivants.
    void SetColor(Color foreground, Color background = Color::Black);

    /// Effacer l'ecran.
    void Clear(void);

    /// Afficher "[  OK  ] libelle" ou "[FAILED] libelle" selon `success`.
    void Status(bool success, const char* label);

} /* namespace kernel::Console */
