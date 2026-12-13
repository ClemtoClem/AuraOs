#pragma once

/**
 * @file checkbox.hpp
 * @brief Widget `Checkbox`.
 */

#include "ui/widgets/base.hpp"

namespace aura::ui {

    class Checkbox : public Widget {
    public:
        Checkbox() { m_focusable = true; }
        void SetLabel(aura::kernel::lib::StringView label) { m_label.Assign(label); }
        void SetChecked(bool checked) { m_checked = checked; }
        [[nodiscard]] bool Checked() const { return m_checked; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;
        class Builder : public ::aura::ui::Builder {
        public:
            Builder(Checkbox& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme), m_self(widget) {}
            Builder& Label(aura::kernel::lib::StringView label) {
                m_self.SetLabel(label);
                return *this;
            }
            Builder& Checked(bool checked = true) {
                m_self.SetChecked(checked);
                return *this;
            }
        private:
            Checkbox& m_self;
        };
    private:
        aura::kernel::lib::BasicText<96> m_label{};
        bool m_checked = false;
    };

} /* namespace aura::ui */
