#pragma once

/**
 * @file expander.hpp
 * @brief Widget `Expander`.
 */

#include "ui/widgets/base.hpp"
#include "ui/widgets/container.hpp"

namespace aura::ui {

    class Expander : public Container {
    public:
        Expander() : Container(Direction::Vertical) {}
        void SetTitle(aura::kernel::lib::StringView title) { m_title.Assign(title); }
        [[nodiscard]] aura::kernel::lib::StringView Title() const { return m_title.View(); }
        void SetExpanded(bool expanded) { m_expanded = expanded; }
        [[nodiscard]] bool Expanded() const { return m_expanded; }
        void Toggle() { m_expanded = !m_expanded; }
        void Arrange(gfx::Rect<std::int32_t> bounds) override;
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        class Builder : public ::aura::ui::Builder {
        public:
            Builder(Expander& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme), m_self(widget) {}
            Builder& Title(aura::kernel::lib::StringView title) {
                m_self.SetTitle(title);
                return *this;
            }
            Builder& Expanded(bool expanded = true) {
                m_self.SetExpanded(expanded);
                return *this;
            }
            Builder& Add(Widget& child) {
                (void)m_self.Add(child);
                return *this;
            }
        private:
            Expander& m_self;
        };
    private:
        aura::kernel::lib::BasicText<96> m_title{};
        bool m_expanded = true;
    };

} /* namespace aura::ui */
