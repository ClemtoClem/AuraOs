#pragma once

/**
 * @file scroll_view.hpp
 * @brief Widget `ScrollView`.
 */

#include "ui/widgets/base.hpp"
#include "ui/widgets/container.hpp"

namespace aura::ui {

    class ScrollView : public Container {
    public:
        ScrollView() : Container(Direction::Vertical) { m_focusable = true; }
        void SetScroll(std::int32_t offset) { m_scroll = offset; }
        [[nodiscard]] std::int32_t Scroll() const { return m_scroll; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        class Builder : public ::aura::ui::Builder {
        public:
            Builder(ScrollView& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme), m_self(widget) {}
            Builder& Add(Widget& child) {
                (void)m_self.Add(child);
                return *this;
            }
            Builder& Scroll(std::int32_t offset) {
                m_self.SetScroll(offset);
                return *this;
            }
        private:
            ScrollView& m_self;
        };
    private:
        std::int32_t m_scroll = 0;
    };

} /* namespace aura::ui */
