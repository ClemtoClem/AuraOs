#pragma once

/**
 * @file toggle.hpp
 * @brief Widget `Toggle`.
 */

#include "ui/widgets/base.hpp"

namespace aura::ui {

    class Toggle : public Widget {
    public:
        Toggle() { m_focusable = true; }
        void SetStates(const aura::kernel::lib::StringView* labels, std::size_t count);
        void SetIndex(std::int32_t index);
        [[nodiscard]] std::int32_t Index() const { return m_index; }
        [[nodiscard]] std::size_t Count() const { return m_count; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;
        class Builder : public ::aura::ui::Builder {
        public:
            Builder(Toggle& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme), m_self(widget) {}
            Builder& Index(std::int32_t index) {
                m_self.SetIndex(index);
                return *this;
            }
        private:
            Toggle& m_self;
        };
    private:
        aura::kernel::lib::BasicText<32> m_states[4]{};
        std::size_t m_count = 0;
        std::int32_t m_index = 0;
    };

} /* namespace aura::ui */
