#pragma once

/**
 * @file item_view.hpp
 * @brief Widget `ItemView`.
 */

#include "ui/widgets/base.hpp"

namespace aura::ui {

    class ItemView : public Widget {
    public:
        using InfoFn = void (*)(void* context, std::size_t index, aura::kernel::lib::BasicText<96>& title,
                                aura::kernel::lib::BasicText<64>& subtitle);
        ItemView() { m_focusable = true; }
        void SetMode(ItemViewMode mode) { m_mode = mode; }
        void SetCount(std::size_t count) { m_count = count; }
        void SetSource(InfoFn source, void* context) {
            m_source = source;
            m_source_context = context;
        }
        void SetSelected(std::size_t index, bool selected);
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;

        AURA_DEFAULT_WIDGET_BUILDER(ItemView);
    private:
        InfoFn m_source = nullptr;
        void* m_source_context = nullptr;
        ItemViewMode m_mode = ItemViewMode::List;
        std::size_t m_count = 0;
        std::size_t m_selected = 0;
        std::int32_t m_scroll = 0;
    };

} /* namespace aura::ui */
