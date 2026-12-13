#pragma once

/**
 * @file slider.hpp
 * @brief Widget `Slider`.
 */

#include "ui/widgets/base.hpp"

namespace aura::ui {

    class Slider : public Widget {
    public:
        Slider() { m_focusable = true; }
        void SetRange(std::int32_t minimum, std::int32_t maximum);
        void SetValue(std::int32_t value);
        [[nodiscard]] std::int32_t Value() const { return m_value; }
        void SetStep(std::int32_t step) { m_step = step; }
        void SetOrientation(Orientation orientation) { m_orientation = orientation; }
        void SetCallback(void (*callback)(void*, std::int32_t), void* context) {
            m_callback = callback;
            m_context = context;
        }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;
        class Builder : public ::aura::ui::Builder {
        public:
            Builder(Slider& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme), m_self(widget) {}
            Builder& Range(std::int32_t minimum, std::int32_t maximum) {
                m_self.SetRange(minimum, maximum);
                return *this;
            }
            Builder& Value(std::int32_t value) {
                m_self.SetValue(value);
                return *this;
            }
            Builder& Step(std::int32_t step) {
                m_self.SetStep(step);
                return *this;
            }
        private:
            Slider& m_self;
        };
    private:
        std::int32_t m_minimum = 0;
        std::int32_t m_maximum = 100;
        std::int32_t m_value = 0;
        std::int32_t m_step = 1;
        Orientation m_orientation = Orientation::Horizontal;
        void (*m_callback)(void*, std::int32_t) = nullptr;
        void* m_context = nullptr;
        bool m_dragging = false;
    };

} /* namespace aura::ui */
