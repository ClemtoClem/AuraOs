#pragma once

/**
 * @file panel.hpp
 * @brief Widget `Panel`.
 */

#include "ui/widgets/base.hpp"
#include "ui/widgets/container.hpp"

namespace aura::ui {

    class Panel : public Container {
    public:
        Panel() : Container(Direction::Vertical) {}
        class Builder : public ::aura::ui::Builder {
        public:
            Builder(Panel& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme), m_self(widget) {}
            Builder& Add(Widget& child) {
                (void)m_self.Add(child);
                return *this;
            }
        private:
            Panel& m_self;
        };
    };

} /* namespace aura::ui */
