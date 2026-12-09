#pragma once

/**
 * @file css.hpp
 * @brief Valeurs de style inspirees du moteur C de SDL-UI.
 *
 * Toutes les unites sont entieres : AuraOS compile le userland AArch64/RISC-V
 * avec `-mgeneral-regs-only`, donc aucun flottant ne doit entrer dans le
 * layout. Les pourcentages sont exprimes en points de pourcentage (50 = 50 %).
 */

#include <cstdint>

#include "core/text.hpp"
#include "gfx/color.hpp"
#include "gfx/geometry.hpp"

namespace aura::ui {

    enum class Unit : std::uint8_t {
        Auto = 0,
        Px,
        PercentParentWidth,
        PercentParentHeight,
        PercentRootWidth,
        PercentRootHeight,
        PercentViewportWidth,
        PercentViewportHeight,
        PercentParentFont,
    };

    struct Dimension {
        std::int32_t value = 0;
        Unit unit = Unit::Auto;

        [[nodiscard]] constexpr bool IsSet() const { return unit != Unit::Auto; }

        [[nodiscard]] static constexpr Dimension Auto() { return {}; }
        [[nodiscard]] static constexpr Dimension Px(std::int32_t value) {
            return {value, Unit::Px};
        }
        [[nodiscard]] static constexpr Dimension PctParentW(std::int32_t percent) {
            return {percent, Unit::PercentParentWidth};
        }
        [[nodiscard]] static constexpr Dimension PctParentH(std::int32_t percent) {
            return {percent, Unit::PercentParentHeight};
        }
        [[nodiscard]] static constexpr Dimension PctRootW(std::int32_t percent) {
            return {percent, Unit::PercentRootWidth};
        }
        [[nodiscard]] static constexpr Dimension PctRootH(std::int32_t percent) {
            return {percent, Unit::PercentRootHeight};
        }
        [[nodiscard]] static constexpr Dimension PctViewportW(std::int32_t percent) {
            return {percent, Unit::PercentViewportWidth};
        }
        [[nodiscard]] static constexpr Dimension PctViewportH(std::int32_t percent) {
            return {percent, Unit::PercentViewportHeight};
        }
        [[nodiscard]] static constexpr Dimension PctParentFont(std::int32_t percent) {
            return {percent, Unit::PercentParentFont};
        }
    };

    struct Edges {
        std::int32_t top = 0, right = 0, bottom = 0, left = 0;
    };

    namespace edges {
        [[nodiscard]] constexpr Edges Uniform(std::int32_t value) {
            return {value, value, value, value};
        }
        [[nodiscard]] constexpr Edges XY(std::int32_t horizontal,
                                          std::int32_t vertical) {
            return {vertical, horizontal, vertical, horizontal};
        }
        [[nodiscard]] constexpr Edges TRBL(std::int32_t top, std::int32_t right,
                                            std::int32_t bottom,
                                            std::int32_t left) {
            return {top, right, bottom, left};
        }
    } /* namespace edges */

    enum class FlowDirection : std::uint8_t { Row, Column };
    enum class Justify : std::uint8_t {
        Start, Center, End, SpaceBetween, SpaceAround
    };
    enum class Align : std::uint8_t { Start, Center, End, Stretch };
    enum class Overflow : std::uint8_t { Visible, Hidden, Scroll };


    struct Shadow {
        bool enabled = false;
        std::int32_t blur = 0;
        std::int32_t spread = 0;
        std::int32_t offset_x = 0;
        std::int32_t offset_y = 0;
        gfx::Color color = gfx::Color{0, 0, 0, 0};

        [[nodiscard]] static Shadow Make(std::int32_t blur, std::int32_t offset_x,
                                          std::int32_t offset_y,
                                          std::int32_t spread = 0) {
            Shadow shadow;
            shadow.enabled = true;
            shadow.blur = blur;
            shadow.offset_x = offset_x;
            shadow.offset_y = offset_y;
            shadow.spread = spread;
            return shadow;
        }
    };

    struct LayoutContext {
        std::int32_t parent_w = 0;
        std::int32_t parent_h = 0;
        std::int32_t root_w = 0;
        std::int32_t root_h = 0;
        std::int32_t viewport_w = 0;
        std::int32_t viewport_h = 0;
        std::int32_t parent_font = 16;
        std::int32_t root_font = 16;
    };

    [[nodiscard]] inline std::int32_t Resolve(Dimension dimension,
                                               const LayoutContext& context,
                                               std::int32_t fallback) {
        switch (dimension.unit) {
        case Unit::Auto: return fallback;
        case Unit::Px: return dimension.value;
        case Unit::PercentParentWidth:
            return (context.parent_w * dimension.value) / 100;
        case Unit::PercentParentHeight:
            return (context.parent_h * dimension.value) / 100;
        case Unit::PercentRootWidth:
            return (context.root_w * dimension.value) / 100;
        case Unit::PercentRootHeight:
            return (context.root_h * dimension.value) / 100;
        case Unit::PercentViewportWidth:
            return (context.viewport_w * dimension.value) / 100;
        case Unit::PercentViewportHeight:
            return (context.viewport_h * dimension.value) / 100;
        case Unit::PercentParentFont:
            return (context.parent_font * dimension.value) / 100;
        }
        return fallback;
    }

    [[nodiscard]] constexpr std::int32_t Clamp(std::int32_t value,
                                                std::int32_t minimum,
                                                std::int32_t maximum) {
        if (value < minimum) value = minimum;
        if (value > maximum) value = maximum;
        return value;
    }

} /* namespace aura::ui */
