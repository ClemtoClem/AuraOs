#pragma once

/**
 * @file card.hpp
 * @brief Widget `Card`.
 */

#include "ui/widgets/base.hpp"
#include "ui/widgets/container.hpp"

namespace aura::ui {

    class Card : public Container {
    public:
        Card() : Container(Direction::Vertical) { m_style.radius = 8; }
        void SetElevation(std::int32_t elevation) { m_elevation = elevation; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        class Builder : public ::aura::ui::Builder {
        public:
            Builder(Card& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme), m_self(widget) {}
            Builder& Elevation(std::int32_t value) {
                m_self.SetElevation(value);
                return *this;
            }
            Builder& Add(Widget& child) {
                (void)m_self.Add(child);
                return *this;
            }
        private:
            Card& m_self;
        };
    private:
        std::int32_t m_elevation = 1;
        bool m_hovered = false;
    };

} /* namespace aura::ui */
