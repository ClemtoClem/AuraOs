#pragma once

/**
 * @file scroll_bar.hpp
 * @brief Widget `ScrollBar`.
 */

#include "ui/widgets/base.hpp"

namespace aura::ui {

    class ScrollBar : public Widget {
    public:
        void SetValue(std::int32_t value) { m_value = value; }
        [[nodiscard]] std::int32_t Value() const { return m_value; }
        void SetPageRatio(std::int32_t ratio) { m_page_ratio = ratio; }
        void SetOrientation(Orientation orientation) { m_orientation = orientation; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;

        AURA_DEFAULT_WIDGET_BUILDER(ScrollBar);
    private:
        std::int32_t m_value = 0;
        std::int32_t m_page_ratio = 300;
        Orientation m_orientation = Orientation::Vertical;
    };

} /* namespace aura::ui */
