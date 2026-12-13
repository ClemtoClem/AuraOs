#pragma once

/**
 * @file console.hpp
 * @brief Couche de formatage et de tracé au-dessus du moteur de terminal.
 *
 * ## Deux registres, et pourquoi ils ne rendent pas la même chose
 *
 * L'écriture de diagnostic — `Print`, `Printf`, `Status` — rend `void`. C'est
 * délibéré : une console est le chemin par lequel on rapporte les erreurs des
 * autres, et une écriture qui échoue **n'a nulle part où le dire**. Elle est de
 * plus appelée à plus de cent endroits, souvent depuis des chemins de panique ;
 * exiger un `(void)` partout ajouterait du bruit et aucune sûreté. Ce qui a
 * échoué reste consultable par `LastError()`.
 *
 * Le tracé et le positionnement rendent un `ConsoleResult`. Là, l'appelant peut
 * agir : un cadre qui déborde de l'écran est une erreur de programmation, et le
 * dire tôt vaut mieux que dessiner de travers.
 *
 * ## Le texte est de l'UTF-8
 *
 * Les chaînes du noyau contiennent des accents et l'e dans l'o. Le moteur les
 * décode et les rend sur chaque sortie dans les termes qu'elle comprend — voir
 * `kernel/terminal.hpp`.
 */
#include <cstdarg>
#include <cstddef>
#include <cstdint>

#include "hal/console.hpp"
#include "kernel/console_error.hpp"
#include "kernel/terminal.hpp"

namespace aura::kernel::Console {

    using Color = HAL::Console::Color;

    // ========================================================================
    // Mise en service
    // ========================================================================
/// Met la console en service. @returns `NoOutput` si aucune sortie n'existe.
    ConsoleResult<void> Init(void);
    // ========================================================================
    // Écriture — sans valeur de retour, par choix
    // ========================================================================
/// Écrire une chaîne UTF-8 terminée par '\0'.
    void Print(const char* text);
    /// Écrire une chaîne suivie d'un retour à la ligne.
    void PrintLine(const char* text);
    /**
     * @brief Écriture formatée.
     *
     * Spécificateurs gérés : `%c %s %d %i %u %x %X %p %%`, avec les
     * modificateurs de largeur (`%8x`), le remplissage par zéros (`%016x`) et
     * les longueurs `l` / `ll` / `z`.
     */
    [[gnu::format(printf, 1, 2)]]
    void Printf(const char* format, ...);

    /// Variante prenant une liste d'arguments déjà constituée.
    void VPrintf(const char* format, va_list arguments);
    /// Choisir la couleur des caractères suivants.
    void SetColor(Color foreground, Color background = Color::Black);
    /// Effacer l'écran et replacer le curseur en haut à gauche.
    void Clear(void);
    /// Afficher « [  OK  ] libellé » ou « [FAILED] libellé » selon `success`.
    void Status(bool success, const char* label);
    // ========================================================================
    // Positionnement
    // ========================================================================
/// Dimensions de l'écran texte, ou `NoTextMatrix`.
    [[nodiscard]] ConsoleResult<HAL::Console::Size> Size(void);
    /// Placer le curseur. @returns `OutOfBounds` si la position sort de l'écran.
    ConsoleResult<void> MoveTo(std::uint16_t row, std::uint16_t column);
    // ========================================================================
    // Tracé de cadres
    // ========================================================================
    /**
     * @brief Style de trait d'un cadre.
     *
     * Les glyphes viennent du bloc *Box Drawing* d'Unicode. Ils s'affichent
     * fidèlement sur un terminal moderne **et** sur un écran VGA — la page de
     * code 437 les possède tous, c'est même l'une des rares choses qu'elle fait
     * mieux que l'ASCII.
     */
    enum class BoxStyle : std::uint8_t {
        Light,
   ///< Trait simple : ┌─┐ │ └─┘
        Double,
  ///< Trait double : ╔═╗ ║ ╚═╝
        Heavy,
   ///< Blocs pleins : ▛▀▜ ▌ ▙▄▟
    };
    /**
     * @brief Tracer un cadre rectangulaire.
     *
     * @param row,column   Coin supérieur gauche.
     * @param height,width Dimensions, bordures comprises. Au moins deux chacune.
     *
     * @returns `NoTextMatrix` si la machine n'a pas d'écran texte,
     *          `OutOfBounds` si le cadre déborde, `InvalidArgument` s'il est
     *          trop petit pour avoir un intérieur.
     *
     * @post Le curseur est laissé où il était. Un tracé qui déplacerait le
     *       curseur obligerait chaque appelant à le sauver.
     */
    ConsoleResult<void> DrawBox(std::uint16_t row, std::uint16_t column,
                                std::uint16_t height, std::uint16_t width,
                                BoxStyle style = BoxStyle::Light);

    /**
     * @brief Tracer un cadre et y écrire un titre, centré sur la bordure haute.
     *
     * @param title Chaîne UTF-8. Tronquée si elle ne tient pas ; jamais
     *              débordante — un titre qui dépasserait effacerait le coin.
     */
    ConsoleResult<void> DrawFrame(std::uint16_t row, std::uint16_t column,
                                  std::uint16_t height, std::uint16_t width,
                                  const char* title,
                                  BoxStyle style = BoxStyle::Light);

    /// Tracer un trait horizontal de @p length cellules.
    ConsoleResult<void> HorizontalLine(std::uint16_t row, std::uint16_t column,
                                       std::uint16_t length,
                                       BoxStyle style = BoxStyle::Light);

    /// Tracer un trait vertical de @p length cellules.
    ConsoleResult<void> VerticalLine(std::uint16_t row, std::uint16_t column,
                                     std::uint16_t length,
                                     BoxStyle style = BoxStyle::Light);

    /**
     * @brief Remplir un rectangle d'un même caractère.
     *
     * @param codepoint Point de code Unicode. `U' '` efface la zone.
     */
    ConsoleResult<void> Fill(std::uint16_t row, std::uint16_t column,
                             std::uint16_t height, std::uint16_t width,
                             char32_t codepoint = U' ');

} /* namespace aura::kernel::Console */
