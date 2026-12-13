#pragma once

/**
 * @file display_config.hpp
 * @brief Politique du serveur d'affichage : des sorties detectees et des
 *        reglages a une configuration complete.
 *
 * Le noyau decrit les sorties (`aura::kernel::gfx::OutputInfo`) et applique une
 * configuration ; tout le reste se decide ici, par une fonction pure, donc
 * testable sans materiel :
 *
 * - **Sortie ciblee** (`display_output`) : `auto` ou `primary` designent
 *   l'ecran principal, sinon un nom (`HDMI-A-1`, `Virtual-2`). Les reglages de
 *   mode, d'echelle, de rotation et de position s'appliquent a elle ; les
 *   autres sorties prennent leur mode prefere.
 * - **Mode** : `preferred` ou `1920x1080@60` (frequence facultative : la plus
 *   proche disponible).
 * - **Ecran principal** (`display_primary`) : `auto` choisit l'ecran integre
 *   (eDP) s'il existe, sinon la premiere sortie connectee. La barre des taches
 *   y est placee.
 * - **Disposition** (`display_layout`) : `extend` juxtapose les ecrans dans un
 *   bureau commun, `mirror` affiche le meme bureau partout, `single` n'allume
 *   que l'ecran principal.
 * - **Position** (`display_position`) de la sortie ciblee par rapport a
 *   l'ecran principal : `right`, `left`, `above`, `below`.
 * - **Echelle** (`display_scale`) : `auto` deduit le facteur de la densite
 *   (EDID : taille physique), sinon `1`, `1.25`, `1.5`, `2`... Le bureau est
 *   compose en pixels logiques puis agrandi par sortie.
 * - **Rotation** (`display_rotation`) : `normal`, `right`, `inverted`, `left`.
 */

#include <cstddef>
#include <cstdint>

#include "config/settings.hpp"
#include "gfx/geometry.hpp"
#include "gfx/output.hpp"

namespace aura::service::display {

    inline constexpr std::size_t MAX_MONITORS = aura::kernel::gfx::MAX_OUTPUTS;

    /// Un ecran tel que le bureau le voit : un rectangle de l'espace logique.
    struct Monitor {
        gfx::Rect<std::int32_t> bounds{};
        std::uint8_t output = 0;
        std::uint16_t scale = 100;  ///< En pourcents.
        char name[16]{};
    };

    struct Plan {
        bool valid = false;
        aura::kernel::gfx::DisplayConfiguration configuration{};
        std::int32_t canvas_width = 0;
        std::int32_t canvas_height = 0;
        Monitor monitors[MAX_MONITORS]{};
        std::size_t monitor_count = 0;
        std::size_t primary = 0;  ///< Indice dans `monitors`.
    };

    /**
     * @brief Calcule la configuration a appliquer.
     * @param capacity Pixels logiques au plus (tampon de composition) : au-dela,
     *                 l'echelle est augmentee pour tout faire tenir.
     */
    [[nodiscard]] Plan BuildPlan(const aura::kernel::gfx::OutputInfo* outputs, std::size_t count,
                                 const config::SystemSettings& settings, std::size_t capacity);

    /// Plan de repli : la seule sortie principale, a son mode prefere.
    [[nodiscard]] Plan PrimaryOnly(const aura::kernel::gfx::OutputInfo* outputs, std::size_t count,
                                   std::size_t capacity);

    /// `1920x1080@60` -> mode (frequence en centiemes de hertz, 0 si absente).
    [[nodiscard]] bool ParseMode(aura::kernel::lib::StringView text, aura::kernel::gfx::VideoMode& mode);
    /// `1.25` -> 125 ; `auto` -> 0.
    [[nodiscard]] std::uint16_t ParseScale(aura::kernel::lib::StringView text);
    [[nodiscard]] aura::kernel::gfx::Rotation ParseRotation(aura::kernel::lib::StringView text);
    /// Mode prefere d'une sortie (EDID, sinon mode courant).
    [[nodiscard]] aura::kernel::gfx::VideoMode PreferredMode(const aura::kernel::gfx::OutputInfo& output);
    /// Libelle d'un mode : `1920x1080@60`.
    void FormatMode(const aura::kernel::gfx::VideoMode& mode, aura::kernel::lib::BasicText<24>& text);

} /* namespace aura::service::display */
