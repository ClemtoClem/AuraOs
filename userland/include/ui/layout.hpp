#pragma once

/**
 * @file layout.hpp
 * @brief Hote de disposition dynamique, inspire de SDL-UI.
 *
 * Le viewport ne declenche un nouveau parcours que lorsqu'il change ou qu'un
 * widget a ete invalide. Les applications peuvent ainsi conserver le meme
 * arbre statique tout en suivant un redimensionnement de fenetre.
 */

#include "ui/widget.hpp"

namespace aura::ui {

    /// Resout les tailles de police heritees dans tout l'arbre.
    void ResolveFonts(Widget& root, std::int32_t base_font);

    class LayoutHost {
    public:
        void SetRoot(Widget& root) {
            m_root = &root;
            m_dirty = true;
        }
        void SetViewport(gfx::Rect<std::int32_t> viewport) {
            if (viewport.x != m_viewport.x || viewport.y != m_viewport.y ||
                viewport.width != m_viewport.width ||
                viewport.height != m_viewport.height) {
                m_viewport = viewport;
                m_dirty = true;
            }
        }
        [[nodiscard]] gfx::Rect<std::int32_t> Viewport() const {
            return m_viewport;
        }
        void Invalidate() { m_dirty = true; }
        [[nodiscard]] bool Dirty() const { return m_dirty; }

        /// Re-arrange l'arbre si necessaire ; rend `true` si un layout a eu lieu.
        bool Update() {
            if (!m_dirty || m_root == nullptr || m_viewport.Empty()) return false;
            m_root->Arrange(m_viewport);
            m_dirty = false;
            return true;
        }

    private:
        Widget* m_root = nullptr;
        gfx::Rect<std::int32_t> m_viewport{0, 0, 0, 0};
        bool m_dirty = true;
    };

} /* namespace aura::ui */
