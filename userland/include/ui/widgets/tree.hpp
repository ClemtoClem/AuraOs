#pragma once

/**
 * @file tree.hpp
 * @brief Widget `Tree`.
 */

#include "ui/widgets/base.hpp"

namespace aura::ui {

    // ========================================================================
    // WIDGETS AVANCES
    // ========================================================================

    class Tree : public Widget {
    public:
        static constexpr std::size_t MAX_ITEMS = 32;
        Tree() { m_focusable = true; }
        std::uint32_t AddItem(std::uint32_t parent, aura::kernel::lib::StringView text);
        void Clear();
        [[nodiscard]] std::size_t Count() const { return m_count; }
        [[nodiscard]] aura::kernel::lib::StringView TextAt(std::size_t index) const;
        void SetExpanded(std::size_t index, bool expanded);
        [[nodiscard]] bool Expanded(std::size_t index) const;
        void SetSelected(std::size_t index) { m_selected = index; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;

        AURA_DEFAULT_WIDGET_BUILDER(Tree);
    private:
        struct Item {
            aura::kernel::lib::BasicText<72> text{};
            std::uint16_t parent = 0xFFFF;
            std::uint8_t depth = 0;
            bool expanded = true;
        };
        Item m_items[MAX_ITEMS]{};
        std::size_t m_count = 0;
        std::size_t m_selected = 0;
        std::int32_t m_scroll = 0;
    };

} /* namespace aura::ui */
