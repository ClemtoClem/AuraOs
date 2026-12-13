#pragma once

/**
 * @file surface_view.hpp
 * @brief Widget `SurfaceView`.
 */

#include "ui/widgets/base.hpp"

namespace aura::ui {

    /// Vue d'une surface applicative XRGB8888, avec routage des evenements.
    class SurfaceView : public Widget {
    public:
        using EventFn = bool (*)(void* context, const Event& event);

        void SetSurface(const std::uint32_t* pixels, std::int32_t width,
                        std::int32_t height) {
            m_pixels = pixels;
            m_surface_width = width;
            m_surface_height = height;
        }
        void SetDrawSequence(const std::uint32_t* sequence) {
            m_sequence = sequence;
        }
        void SetEventCallback(EventFn callback, void* context) {
            m_event = callback;
            m_event_context = context;
        }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override {
            return m_event != nullptr ? m_event(m_event_context, event) : false;
        }
    private:
        const std::uint32_t* m_pixels = nullptr;
        std::int32_t m_surface_width = 0;
        std::int32_t m_surface_height = 0;
        const std::uint32_t* m_sequence = nullptr;
        EventFn m_event = nullptr;
        void* m_event_context = nullptr;
        AURA_DEFAULT_WIDGET_BUILDER(SurfaceView);
    };

} /* namespace aura::ui */
