#pragma once

/**
 * @file ring.hpp
 * @brief Widget `Ring`.
 */

#include "ui/widgets/base.hpp"

namespace aura::ui {

    class Ring : public Widget {
    public:
        void SetValue(std::int32_t value) { m_value = value < 0 ? 0 : (value > 1000 ? 1000 : value); }
        [[nodiscard]] std::int32_t Value() const { return m_value; }
        void SetText(aura::kernel::lib::StringView title, aura::kernel::lib::StringView subtitle);
        void SetThickness(std::int32_t thickness) { m_thickness = thickness; }
        void SetColor(gfx::Color color) { m_color = color; m_has_color = true; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;

        AURA_DEFAULT_WIDGET_BUILDER(Ring);
    private:
        std::int32_t m_value = 0;
        std::int32_t m_thickness = 6;
        gfx::Color m_color{};
        bool m_has_color = false;
        aura::kernel::lib::BasicText<32> m_title{};
        aura::kernel::lib::BasicText<48> m_subtitle{};
    };

} /* namespace aura::ui */
