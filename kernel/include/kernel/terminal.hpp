#pragma once

/**
 * @file terminal.hpp
 * @brief Moteur de terminal : décodage UTF-8 et interprétation des séquences ANSI.
 *
 * ## Le problème qu'il résout
 *
 * Le noyau écrit du texte français — « amorçage », « cœur », « détectés » — et
 * voudrait des cadres. Ses deux sortes de sortie n'ont pas du tout les mêmes
 * besoins :
 *
 * - **L'UART** est raccordé à un terminal moderne, qui comprend l'UTF-8 et les
 *   séquences ANSI mieux que le noyau ne le fera jamais. On lui transmet les
 *   octets tels quels.
 *
 * Le moteur décode et interprète **une fois**, puis alimente chaque sortie dans
 * les termes qu'elle comprend.
 *
 * ```text
 *   octets ─┬─────────────────────────────► flux (UART), intacts
 *           │
 *           └─► UTF-8 ─► ANSI ─► curseur ──► matrice (VGA), cellule par cellule
 * ```
 *
 * ## Les séquences reconnues
 *
 * | Séquence | Effet |
 * | --- | --- |
 * | `ESC [ n A/B/C/D` | curseur haut / bas / droite / gauche |
 * | `ESC [ r ; c H` (ou `f`) | curseur à une position absolue |
 * | `ESC [ n G` | curseur à une colonne absolue |
 * | `ESC [ n J` | effacer l'écran (fin, début, tout) |
 * | `ESC [ n K` | effacer la ligne (fin, début, tout) |
 * | `ESC [ n ; … m` | attributs : couleurs, gras, inversion, remise à zéro |
 * | `ESC [ s` / `ESC [ u` | sauver / restaurer la position |
 * | `ESC [ ? … h/l` | modes privés — consommés, sans effet |
 * | `ESC c` | remise à zéro complète |
 *
 * **Toute séquence non reconnue est consommée et ignorée**, jamais affichée.
 * C'est la propriété qui compte : une séquence inconnue qui s'imprimerait
 * laisserait des `[0;1;33m` en travers de l'écran, et rendrait la sortie moins
 * lisible que si l'on n'avait rien tenté.
 */
#include <cstddef>
#include <cstdint>

#include "hal/console.hpp"
#include "kernel/console_error.hpp"

namespace aura::kernel::Terminal {

    using Color = HAL::Console::Color;

    // Les erreurs sont celles de la console : le moteur en est le producteur
    // principal, mais c'est la façade que l'appelant interroge. Deux familles
    // pour un seul sous-système n'auraient fait que compliquer le rendu.
    using Console::ConsoleError;
    template <typename T>
    using ConsoleResult = Console::ConsoleResult<T>;

    /**
     * @brief Mettre le moteur en service.
     *
     * @returns `NoOutput` si la HAL n'a mis aucune sortie en service.
     */
    ConsoleResult<void> Initialise(void);
    /**
     * @brief Consommer des octets : les transmettre au flux, les interpréter
     *        pour la matrice.
     *
     * L'analyse est **incrémentale** : une séquence coupée entre deux appels
     * reprend là où elle s'est arrêtée. C'est indispensable — `Printf` émet ses
     * arguments par morceaux, et une séquence d'échappement peut tomber à cheval.
     */
    void Consume(const char* bytes, std::size_t length);
    /// Dimensions de l'écran texte, ou `NoTextMatrix`.
    [[nodiscard]] ConsoleResult<HAL::Console::Size> Size(void);
    /// Position courante du curseur, ou `NoTextMatrix`.
    struct Position {
        std::uint16_t row    = 0;
        std::uint16_t column = 0;
    };
    [[nodiscard]] ConsoleResult<Position> Cursor(void);

    /**
     * @brief Placer le curseur.
     *
     * @returns `OutOfBounds` si la position sort de l'écran — une erreur de
     *          programmation, qu'il vaut mieux dire que dessiner de travers.
     */
    ConsoleResult<void> MoveTo(std::uint16_t row, std::uint16_t column);
    /// Couleurs des caractères suivants.
    void SetColor(Color foreground, Color background);
    /// Retenir la dernière erreur d'un chemin qui ne la rend pas.
    void NoteError(ConsoleError error);
} /* namespace aura::kernel::Terminal */
