#pragma once

/**
 * @file widget.hpp
 * @brief Le contrat commun des composants d'interface.
 *
 * ## Composite, pas usine a gaz
 * Un widget sait se mesurer, se placer, se dessiner et consommer un evenement.
 * Les conteneurs detiennent des enfants par pointeur : l'arbre est construit au
 * demarrage et ne change plus, ce qui rend le rendu deterministe et evite toute
 * allocation dans la boucle d'affichage.
 *
 * ## Ce que le contrat n'offre pas
 * Pas de `dynamic_cast`, pas de RTTI : le noyau est compile sans, et le
 * userland suit la meme contrainte. Un conteneur qui a besoin de connaitre le
 * type de son enfant passe par un champ explicite, pas par une introspection de
 * type.
 */

#include <cstdint>

#include "gfx/canvas.hpp"
#include "gfx/geometry.hpp"
#include "ui/event.hpp"
#include "ui/theme.hpp"

namespace aura::ui {

    class Widget {
    public:
        Widget() = default;
        Widget(const Widget&) = delete;
        Widget& operator=(const Widget&) = delete;
        virtual ~Widget() = default;

        [[nodiscard]] const gfx::Rect& Bounds() const { return m_bounds; }
        virtual void Arrange(gfx::Rect bounds) { m_bounds = bounds; }

        virtual void Draw(gfx::Canvas& canvas, const Theme& theme) = 0;
        virtual bool OnEvent(const Event& event) {
            (void)event;
            return false;
        }

        /// Taille preferee dans l'espace disponible.
        [[nodiscard]] virtual gfx::Size Measure(gfx::Size available) const {
            return gfx::Size{available.width, available.height};
        }

        [[nodiscard]] bool Visible() const { return m_visible; }
        void SetVisible(bool visible) { m_visible = visible; }
        [[nodiscard]] bool Enabled() const { return m_enabled; }
        void SetEnabled(bool enabled) { m_enabled = enabled; }
        [[nodiscard]] bool Focusable() const { return m_focusable; }
        void SetFocusable(bool focusable) { m_focusable = focusable; }

        [[nodiscard]] bool HasFocus() const { return m_focused; }
        virtual void SetFocus(bool focused) { m_focused = focused; }

        void SetIdentifier(std::uint32_t identifier) { m_identifier = identifier; }
        [[nodiscard]] std::uint32_t Identifier() const { return m_identifier; }

    protected:
        gfx::Rect m_bounds{};
        bool m_visible = true;
        bool m_enabled = true;
        bool m_focusable = false;
        bool m_focused = false;
        std::uint32_t m_identifier = 0;
    };

} /* namespace aura::ui */
