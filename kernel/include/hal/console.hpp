#pragma once

/**
 * @file console.hpp
 * @brief Sortie de diagnostic bas niveau, disponible dès les premières
 *        instructions C++ du noyau — avant la MMU et les interruptions.
 *
 * ## Deux natures de sortie, et pourquoi les distinguer
 *
 * Le noyau écrit sur deux sortes de périphériques, qui ne se ressemblent pas :
 *
 * | | **Flux** | **Matrice** |
 * | --- | --- | --- |
 * | Exemple | UART 16550, PL011, NS16550A | écran VGA texte 80×25 |
 * | Modèle | des octets qui défilent | des cellules adressables |
 * | Qui interprète | le terminal à l'autre bout | **le noyau lui-même** |
 * | Disponibilité | les trois architectures | x86_64 seulement |
 *
 * Un terminal moderne comprend l'UTF-8 et les séquences d'échappement ANSI :
 * lui transmettre les octets tels quels est non seulement suffisant, c'est
 * **mieux** que tout ce que le noyau saurait faire — il gère le défilement,
 * l'historique, le redimensionnement.
 *
 * Une matrice de cellules ne comprend rien. Il faut décoder l'UTF-8, interpréter
 * les séquences, suivre le curseur, faire défiler. C'est le travail du moteur de
 * terminal (`kernel/src/core/terminal.cpp`), et c'est pour lui que la matrice
 * expose des primitives et non un flux.
 *
 * La HAL ne tranche donc pas entre les deux : elle expose les deux, et le
 * moteur alimente celles qui existent.
 */
#include "types.hpp"

namespace HAL::Console {

    /// Palette 16 couleurs commune, calquée sur celle du VGA.
    enum class Color : std::uint8_t {
        Black = 0, Blue, Green, Cyan, Red, Magenta, Brown, LightGray,
        DarkGray, LightBlue, LightGreen, LightCyan, LightRed, LightMagenta,
        Yellow, White,
    };

    /**
     * @brief Attribut d'une cellule : couleur de caractère et de fond.
     *
     * Empaqueté comme le VGA l'attend — fond dans les quatre bits hauts — parce
     * que c'est le seul consommateur qui en impose la forme.
     */
    [[nodiscard]] constexpr std::uint8_t PackAttribute(Color foreground,
                                                       Color background) {
        return static_cast<std::uint8_t>(
            (static_cast<std::uint8_t>(background) << 4) |
            static_cast<std::uint8_t>(foreground));
    }

    /**
     * @brief Initialiser les périphériques de sortie disponibles.
     * @returns `false` si aucune sortie n'a pu être mise en service.
     */
    bool Init(void);
    // ========================================================================
    // Le flux — toujours présent
    // ========================================================================
    /**
     * @brief Émettre des octets **tels quels**, sans interprétation.
     *
     * L'UTF-8 et les séquences d'échappement traversent intacts : c'est le
     * terminal à l'autre bout qui les comprend, et il le fait mieux que le
     * noyau ne saurait le faire.
     *
     * @returns `false` si la sortie n'a pas pu tout émettre — file d'émission
     *          qui ne se vide pas, périphérique absent. Les octets perdus le
     *          sont définitivement.
     */
    bool WriteBytes(const char* bytes, std::size_t length);
    // ========================================================================
    // La matrice — présente seulement là où un écran texte existe
    // ========================================================================
/// Dimensions d'un écran texte, en cellules.
    struct Size {
        std::uint16_t rows    = 0;
        std::uint16_t columns = 0;
    };

    /// @returns `true` si cette machine possède un écran texte adressable.
    [[nodiscard]] bool HasMatrix(void);
    /// Dimensions de l'écran. Toutes nulles si `HasMatrix()` est faux.
    [[nodiscard]] Size MatrixSize(void);
    /**
     * @brief Écrire un point de code dans une cellule.
     *
     * @param codepoint Point de code Unicode, déjà décodé par le moteur.
     * @param attribute Attribut empaqueté par `PackAttribute`.
     *
     * @returns `false` si le jeu de caractères de l'écran ne sait pas
     *          représenter ce point de code. La cellule est alors **laissée
     *          intacte**, et il revient au moteur de choisir un substitut —
     *          lui seul sait s'il peut en dépenser plusieurs.
     *
     * @pre La position est dans les bornes rendues par `MatrixSize`.
     */
    bool MatrixWriteCell(std::uint16_t row, std::uint16_t column,
                         char32_t codepoint, std::uint8_t attribute);

    /**
     * @brief Faire remonter tout l'écran d'une ligne.
     *
     * La dernière ligne est remplie d'espaces portant @p attribute. L'opération
     * est en bloc plutôt que cellule par cellule : c'est deux mille écritures
     * projetées en mémoire, et les faire traverser l'interface une par une
     * coûterait bien plus que le défilement lui-même.
     */
    void MatrixScrollUp(std::uint8_t attribute);
    /// Déplacer le curseur **matériel** — le rectangle clignotant.
    void MatrixSetCursor(std::uint16_t row, std::uint16_t column);
} /* namespace HAL::Console */
