#pragma once

/**
 * @file canvas_widget.hpp
 * @brief Widget `CanvasWidget`.
 */

#include "ui/widgets/base.hpp"

namespace aura::ui {

    class CanvasWidget : public Widget {
    public:
        using DrawFn = void (*)(gfx::Canvas& canvas, gfx::Rect<std::int32_t> bounds,
                                const Theme& theme, void* context);
        using EventFn = bool (*)(const Event& event, void* context);
        void SetCallbacks(DrawFn draw, EventFn event, void* context) {
            m_draw = draw;
            m_event = event;
            m_context = context;
        }
        void SetLogicalSize(std::int32_t width, std::int32_t height) {
            m_logical_width = width;
            m_logical_height = height;
        }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;

        AURA_DEFAULT_WIDGET_BUILDER(CanvasWidget);
    private:
        DrawFn m_draw = nullptr;
        EventFn m_event = nullptr;
        void* m_context = nullptr;
        std::int32_t m_logical_width = 0;
        std::int32_t m_logical_height = 0;
    };

} /* namespace aura::ui */
