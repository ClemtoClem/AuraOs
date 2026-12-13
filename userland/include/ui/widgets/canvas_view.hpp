#pragma once

/**
 * @file canvas_view.hpp
 * @brief Widget `CanvasView`.
 */

#include "ui/widgets/base.hpp"

namespace aura::ui {

    /// Vue de contenu dessine par un callback applicatif, avec clip au widget.
    /// Permet d'inserer un rendu personnalise dans un arbre de builders sans
    /// renoncer aux mesures et a la disposition dynamique.
    class CanvasView : public Widget {
    public:
        using DrawFn = void (*)(void* context, gfx::Canvas& canvas,
                                gfx::Rect<std::int32_t> bounds, const Theme& theme);
        using EventFn = bool (*)(void* context, const Event& event);

        void SetDrawCallback(DrawFn callback, void* context) {
            m_draw = callback;
            m_draw_context = context;
        }
        void SetEventCallback(EventFn callback, void* context) {
            m_event = callback;
            m_event_context = context;
        }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override {
            return m_event != nullptr ? m_event(m_event_context, event) : false;
        }
        [[nodiscard]] gfx::Size<std::int32_t> Measure(
            gfx::Size<std::int32_t> available) const override {
            (void)available;
            return gfx::Size<std::int32_t>{0, 0};
        }

        class Builder : public ::aura::ui::Builder {
        public:
            Builder(CanvasView& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme), m_self(widget) {}
            Builder& Draw(CanvasView::DrawFn callback, void* context) {
                m_self.SetDrawCallback(callback, context);
                return *this;
            }
            Builder& Event(CanvasView::EventFn callback, void* context) {
                m_self.SetEventCallback(callback, context);
                return *this;
            }
        private:
            CanvasView& m_self;
        };

    private:
        DrawFn m_draw = nullptr;
        void* m_draw_context = nullptr;
        EventFn m_event = nullptr;
        void* m_event_context = nullptr;
    };

} /* namespace aura::ui */
