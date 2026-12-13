#pragma once

/**
 * @file switch.hpp
 * @brief Widget `Switch`.
 */

#include "ui/widgets/base.hpp"

namespace aura::ui {

    class Switch : public Widget {
    public:
        Switch() { m_focusable = true; }
        void SetLabel(aura::kernel::lib::StringView label) { m_label.Assign(label); }
        void SetOn(bool on) { m_on = on; }
        [[nodiscard]] bool IsOn() const { return m_on; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;
        class Builder : public ::aura::ui::Builder {
        public:
            Builder(Switch& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme), m_self(widget) {}
            Builder& Label(aura::kernel::lib::StringView label) {
                m_self.SetLabel(label);
                return *this;
            }
            Builder& On(bool on = true) {
                m_self.SetOn(on);
                return *this;
            }
        private:
            Switch& m_self;
        };
    private:
        aura::kernel::lib::BasicText<96> m_label{};
        bool m_on = false;
    };

} /* namespace aura::ui */
