#pragma once

/**
 * @file radio_button.hpp
 * @brief Widget `RadioButton`.
 */

#include "ui/widgets/base.hpp"
#include "ui/widgets/checkbox.hpp"

namespace aura::ui {

    class RadioButton : public Checkbox {
    public:
        void SetGroup(aura::kernel::lib::StringView group) { m_group.Assign(group); }
        [[nodiscard]] aura::kernel::lib::StringView Group() const { return m_group.View(); }
        class Builder : public ::aura::ui::Builder {
        public:
            Builder(RadioButton& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme), m_self(widget) {}
            Builder& Label(aura::kernel::lib::StringView label) {
                m_self.SetLabel(label);
                return *this;
            }
            Builder& Group(aura::kernel::lib::StringView group) {
                m_self.SetGroup(group);
                return *this;
            }
            Builder& Checked(bool checked = true) {
                m_self.SetChecked(checked);
                return *this;
            }
        private:
            RadioButton& m_self;
        };
    private:
        aura::kernel::lib::BasicText<48> m_group{};
    };

} /* namespace aura::ui */
