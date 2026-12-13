#pragma once

/**
 * @file table.hpp
 * @brief Widget `Table`.
 */

#include "ui/widgets/base.hpp"

namespace aura::ui {

    class Table : public Widget {
    public:
        static constexpr std::size_t MAX_ROWS = 16;
        static constexpr std::size_t MAX_COLUMNS = 6;
        void SetColumns(const aura::kernel::lib::StringView* headers, std::size_t count);
        std::int32_t AddRow(const aura::kernel::lib::StringView* cells, std::size_t count);
        void Clear();
        void SetSelectable(bool selectable) { m_selectable = selectable; }
        void SetSelected(std::int32_t row) { m_selected = row; }
        [[nodiscard]] std::int32_t Selected() const { return m_selected; }
        [[nodiscard]] std::size_t RowCount() const { return m_row_count; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;

        AURA_DEFAULT_WIDGET_BUILDER(Table);
    private:
        aura::kernel::lib::BasicText<32> m_headers[MAX_COLUMNS]{};
        aura::kernel::lib::BasicText<64> m_cells[MAX_ROWS][MAX_COLUMNS]{};
        std::size_t m_columns = 0;
        std::size_t m_row_count = 0;
        bool m_selectable = false;
        std::int32_t m_selected = -1;
    };

} /* namespace aura::ui */
