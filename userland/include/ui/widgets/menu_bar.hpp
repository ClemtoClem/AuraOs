#pragma once

/**
 * @file menu_bar.hpp
 * @brief Widget `MenuBar`.
 */

#include "ui/widgets/base.hpp"
#include "ui/widgets/button.hpp"

namespace aura::ui {

    class MenuBar : public Widget {
    public:
        static constexpr std::size_t MAX_MENUS = 6;
        static constexpr std::size_t MAX_ITEMS = 16;
        MenuBar() { m_focusable = true; }
        std::uint32_t AddMenu(aura::kernel::lib::StringView title);
        std::uint32_t AddItem(std::uint32_t menu, aura::kernel::lib::StringView text,
                              Button::Callback callback = nullptr,
                              void* context = nullptr);
        void Clear();
        [[nodiscard]] bool IsOpen() const { return m_open >= 0; }
        void Close() { m_open = -1; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;

        AURA_DEFAULT_WIDGET_BUILDER(MenuBar);
    private:
        struct Item {
            aura::kernel::lib::BasicText<48> text{};
            Button::Callback callback = nullptr;
            void* context = nullptr;
        };
        struct Menu {
            aura::kernel::lib::BasicText<32> title{};
            Item items[MAX_ITEMS]{};
            std::size_t count = 0;
        };
        Menu m_menus[MAX_MENUS]{};
        std::size_t m_count = 0;
        std::int32_t m_open = -1;
    };

} /* namespace aura::ui */
