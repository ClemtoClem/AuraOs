#pragma once

/**
 * @file chips.hpp
 * @brief Widget `Chips`.
 */

#include "ui/widgets/base.hpp"

namespace aura::ui {

    class Chips : public Widget {
    public:
        static constexpr std::size_t MAX_CHIPS = 12;
        std::int32_t Add(aura::kernel::lib::StringView text);
        void Clear();
        void SetMulti(bool multi) { m_multi = multi; }
        void SetSingleLine(bool single) { m_single_line = single; }
        void SetSelected(std::int32_t index, bool selected);
        [[nodiscard]] bool IsSelected(std::int32_t index) const;
        [[nodiscard]] std::int32_t SelectedIndex() const { return m_selected; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;

        AURA_DEFAULT_WIDGET_BUILDER(Chips);
    private:
        struct Chip {
            aura::kernel::lib::BasicText<40> text{};
            bool selected = false;
        };
        Chip m_chips[MAX_CHIPS]{};
        std::size_t m_count = 0;
        std::int32_t m_selected = -1;
        bool m_multi = false;
        bool m_single_line = false;
    };

} /* namespace aura::ui */
