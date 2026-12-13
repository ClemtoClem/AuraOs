#pragma once

/**
 * @file page.hpp
 * @brief Widget `Page`.
 */

#include "ui/widgets/base.hpp"
#include "ui/widgets/container.hpp"

namespace aura::ui {

    class Page : public Container {
    public:
        Page() : Container(Direction::Vertical) {}
    public:

        AURA_DEFAULT_WIDGET_BUILDER(Page);

    };

} /* namespace aura::ui */
