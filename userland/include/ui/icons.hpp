#pragma once

/**
 * @file icons.hpp
 * @brief Pictogrammes vectoriels partages par les widgets, le bureau et les
 *        applications.
 *
 * Toutes les icones sont dessinees avec les primitives du canevas : elles
 * restent nettes a toute taille et ne coutent aucun octet d'image. Un seul
 * jeu existe dans le systeme ; ajouter un pictogramme ici le rend disponible
 * a la fois au dock, aux barres d'outils et aux `IconButton`.
 */

#include <cstdint>

#include "lib/text.hpp"
#include "gfx/canvas.hpp"
#include "gfx/color.hpp"
#include "gfx/geometry.hpp"

namespace aura::ui {

    struct Theme;

    enum class Glyph : std::uint8_t {
        None, Back, Close, Menu, More, Plus, Minus, Play, Pause,
        Refresh, Trash, Check, Star, Theme, Home, Trophy, Language,
        // Ajouts du bureau et des applications.
        Search, Power, Restart, Folder, File, Gear, Terminal, Calculator,
        Chart, Image, Music, Edit, Code, Copy, Paste, Archive, Save, Info,
        Up, Down, Left, Right, Apps, Stop, Next, Previous, Wrap, Monitor,
        // Comptes et session.
        User, Lock, Users, Clock,
    };

    namespace icons {

        /// Dessine un pictogramme centre dans `box`.
        void Draw(gfx::Canvas& canvas, Glyph glyph, gfx::Rect<std::int32_t> box,
                  gfx::Color color);

        /// Icone d'application : tuile arrondie en degrade et pictogramme blanc.
        /// Un identifiant inconnu donne une tuile d'accent avec son initiale.
        void DrawApp(gfx::Canvas& canvas, gfx::Rect<std::int32_t> box,
                     aura::kernel::lib::StringView app_id, const Theme& theme);

        /// Couleur dominante d'une application (indicateurs, accents).
        [[nodiscard]] gfx::Color AppColor(aura::kernel::lib::StringView app_id, const Theme& theme);

        /// Logo du systeme (bouton Demarrer).
        void DrawLogo(gfx::Canvas& canvas, gfx::Rect<std::int32_t> box, const Theme& theme);

    } /* namespace icons */

} /* namespace aura::ui */
