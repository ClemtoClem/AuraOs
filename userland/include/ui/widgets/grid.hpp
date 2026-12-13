#pragma once

/**
 * @file grid.hpp
 * @brief Widget `Grid`.
 */

#include "ui/widgets/base.hpp"
#include "ui/widgets/container.hpp"

namespace aura::ui {

    class Grid : public Container {
    public:
        Grid() : Container(Direction::Vertical) {}
        void SetColumns(std::int32_t min_width, std::int32_t max_columns);
        [[nodiscard]] std::int32_t ColumnCount() const { return m_columns; }
        void Arrange(gfx::Rect<std::int32_t> bounds) override;
        class Builder : public ::aura::ui::Builder {
        public:
            Builder(Grid& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme), m_self(widget) {}
            Builder& Columns(std::int32_t min_width, std::int32_t max_columns) {
                m_self.SetColumns(min_width, max_columns);
                return *this;
            }
            Builder& Add(Widget& child) {
                (void)m_self.Add(child);
                return *this;
            }
        private:
            Grid& m_self;
        };
    private:
        std::int32_t m_min_column_width = 120;
        std::int32_t m_max_columns = 4;
        std::int32_t m_columns = 1;
    };

} /* namespace aura::ui */
