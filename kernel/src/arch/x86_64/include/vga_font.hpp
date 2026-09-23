#pragma once

/**
 * @file vga_font.hpp
 * @brief Réécriture de glyphes dans le générateur de caractères VGA.
 *
 * ## Ce que le générateur de caractères est vraiment
 *
 * En mode texte, l'écran VGA ne stocke pas des images de lettres : chaque
 * cellule porte un numéro de caractère, et le matériel va chercher la forme de
 * ce caractère dans une **table de glyphes en RAM** — le plan 2 de la mémoire
 * vidéo. Le BIOS l'y a recopiée depuis sa ROM au démarrage, et c'est de là que
 * vient la page de code 437.
 *
 * Qui dit RAM dit réinscriptible. C'est le principe des polices PSF (*PC Screen
 * Font*) qu'emploie la console Linux : charger d'autres formes dans cette table.
 * Ce module en fait un usage minimal — deux glyphes, là où une police en
 * compte deux cent cinquante-six.
 *
 * ## Pourquoi deux glyphes, et pourquoi ceux-là
 *
 * La page 437 a tout le français **sauf l'e dans l'o**, qu'aucun PC n'a jamais
 * eu et que le noyau emploie partout. On l'installe dans deux positions que
 * rien dans le noyau n'utilise :
 *
 * | Position | Glyphe d'origine | Remplacé par |
 * | --- | --- | --- |
 * | 0x9E | ₧ (peseta, monnaie abolie en 2002) | œ |
 * | 0xA9 | ⌐ (négation inversée) | Œ |
 *
 * ## Le prix : un basculement du matériel
 *
 * Le plan 2 n'est pas accessible en mode texte. Il faut reprogrammer le
 * séquenceur et le contrôleur graphique pour le projeter à 0xA0000, écrire, puis
 * **tout restaurer** — faute de quoi l'écran reste projeté sur la table de
 * glyphes, et chaque écriture de texte corromprait une lettre au lieu d'afficher
 * un caractère.
 *
 * Pendant ce basculement, la mémoire de texte à 0xB8000 n'est plus projetée :
 * rien ne doit y écrire. D'où les interruptions masquées, et l'appel une seule
 * fois, au démarrage, avant que le moindre autre cœur n'existe.
 */
#include <cstddef>
#include <cstdint>

namespace x86_64::VgaFont {

    /// Hauteur d'un glyphe en mode texte 80×25 : seize lignes de huit points.
    inline constexpr std::size_t GLYPH_HEIGHT = 16;
    /// Une forme de caractère : une ligne par octet, le bit 7 à gauche.
    using Glyph = std::uint8_t[GLYPH_HEIGHT];
    /// Positions de la page 437 réaffectées au français.
    inline constexpr std::uint8_t SLOT_OE_LOWER = 0x9E;
  ///< œ, à la place de ₧
    inline constexpr std::uint8_t SLOT_OE_UPPER = 0xA9;
  ///< Œ, à la place de ⌐
    /**
     * @brief Écrire la forme d'un caractère dans la table du matériel.
     *
     * @pre Interruptions masquées et aucun autre écrivain de l'écran : la
     *      mémoire de texte n'est pas projetée pendant l'opération.
     */
    void WriteGlyph(std::uint8_t slot, const Glyph& glyph);
    /// Relire la forme d'un caractère, telle que le matériel l'affichera.
    void ReadGlyph(std::uint8_t slot, Glyph& glyph);
    /**
     * @brief Installer « œ » et « Œ », puis vérifier qu'ils ont été retenus.
     *
     * @returns `true` si les deux glyphes ont été relus identiques à ce qui a été
     *          écrit. Faux sur une carte qui ne permettrait pas la réécriture —
     *          ou sur un émulateur qui l'ignorerait — auquel cas l'appelant doit
     *          continuer de replier « œ » en « oe ».
     */
    [[nodiscard]] bool InstallFrenchGlyphs(void);
    /// @returns `true` si `InstallFrenchGlyphs` a réussi.
    [[nodiscard]] bool HasFrenchGlyphs(void);
    /// Les formes installées, exposées pour que les tests les comparent.
    extern const Glyph OE_LOWER;
    extern const Glyph OE_UPPER;

} /* namespace x86_64::VgaFont */
