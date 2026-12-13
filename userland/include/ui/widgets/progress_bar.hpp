#pragma once

/**
 * @file progress_bar.hpp
 * @brief Widget `ProgressBar`.
 */

#include "ui/widgets/base.hpp"

namespace aura::ui {

    class ProgressBar : public Widget {
    public:
        void SetValue(std::uint32_t value) { m_value = value > 100 ? 100 : value; }
        [[nodiscard]] std::uint32_t Value() const { return m_value; }
        void SetOrientation(Orientation orientation) { m_orientation = orientation; }
        void SetShowText(bool show) { m_show_text = show; }
        void SetIndeterminate(bool indeterminate) { m_indeterminate = indeterminate; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;
        class Builder : public ::aura::ui::Builder {
        public:
            Builder(ProgressBar& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme), m_self(widget) {}
            Builder& Value(std::uint32_t value) {
                m_self.SetValue(value);
                return *this;
            }
            Builder& ShowText(bool show = true) {
                m_self.SetShowText(show);
                return *this;
            }
        private:
            ProgressBar& m_self;
        };
    private:
        std::uint32_t m_value = 0;
        Orientation m_orientation = Orientation::Horizontal;
        bool m_show_text = false;
        bool m_indeterminate = false;
    };

} /* namespace aura::ui */
