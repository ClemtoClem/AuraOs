#pragma once

/**
 * @file popup_menu.hpp
 * @brief Widget `PopupMenu`.
 */

#include "ui/widgets/base.hpp"

namespace aura::ui {

    class PopupMenu : public Widget {
    public:
        struct Item {
            aura::kernel::lib::BasicText<64> text{};
            bool separator = false;
        };
        static constexpr std::size_t MAX_ITEMS = 12;
        void Add(aura::kernel::lib::StringView text);
        void AddSeparator();
        void Clear() { m_count = 0; }
        void Show(gfx::Point<std::int32_t> position) {
            m_position = position;
            m_open = true;
        }
        void Close() { m_open = false; }
        [[nodiscard]] bool IsOpen() const { return m_open; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;

        AURA_DEFAULT_WIDGET_BUILDER(PopupMenu);
    private:
        Item m_items[MAX_ITEMS]{};
        std::size_t m_count = 0;
        gfx::Point<std::int32_t> m_position{};
        bool m_open = false;
    };

} /* namespace aura::ui */
