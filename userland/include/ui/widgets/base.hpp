#pragma once

/**
 * @file base.hpp
 * @brief Socle commun des widgets : inclusions, enumerations partagees et
 *        macro de builder par defaut. Chaque widget a son propre en-tete dans
 *        ce repertoire ; `ui/widgets.hpp` les rassemble tous.
 */

#include <cstddef>
#include <cstdint>

#include "lib/text.hpp"
#include "gfx/canvas.hpp"
#include "ui/builder.hpp"
#include "ui/theme.hpp"
#include "ui/icons.hpp"
#include "ui/widget.hpp"

namespace aura::ui {


    enum class Role : std::uint8_t { Normal, Dim, Accent, Success, Danger, Warning };
    enum class ImageFit : std::uint8_t { Contain, Cover, Fill, Center };
    enum class ItemViewMode : std::uint8_t { List, Grid };
    enum class Ellipsis : std::uint8_t { None, End, Middle };

#define AURA_DEFAULT_WIDGET_BUILDER(WidgetClass)                                      \
    class Builder : public ::aura::ui::Builder {                                      \
    public:                                                                           \
        Builder(WidgetClass& widget, const Theme& theme)                              \
            : ::aura::ui::Builder(widget, theme) {}                                   \
    }

} /* namespace aura::ui */
