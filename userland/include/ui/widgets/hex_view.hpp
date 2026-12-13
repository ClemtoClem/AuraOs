#pragma once

/**
 * @file hex_view.hpp
 * @brief Widget `HexView`.
 */

#include "ui/widgets/base.hpp"

namespace aura::ui {

    class HexView : public Widget {
    public:
        static constexpr std::size_t MAX_BYTES = 512;
        void SetData(const void* data, std::size_t length);
        void SetBase(std::uint64_t base) { m_base = base; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;

        AURA_DEFAULT_WIDGET_BUILDER(HexView);
    private:
        std::uint8_t m_data[MAX_BYTES]{};
        std::size_t m_length = 0;
        std::uint64_t m_base = 0;
        std::size_t m_cursor = 0;
    };

} /* namespace aura::ui */
