#pragma once

/**
 * @file tab_bar.hpp
 * @brief Widget `TabBar`.
 */

#include "ui/widgets/base.hpp"

namespace aura::ui {

    class TabBar : public Widget {
    public:
        static constexpr std::size_t MAX_TABS = 12;
        using CloseCallback = void (*)(void* context, std::int32_t index);
        TabBar() { m_focusable = true; }
        std::int32_t AddTab(aura::kernel::lib::StringView text);
        void Clear();
        [[nodiscard]] std::int32_t Selected() const { return m_selected; }
        void SetSelected(std::int32_t index);
        void SetText(std::int32_t index, aura::kernel::lib::StringView text);
        void SetModified(std::int32_t index, bool modified);
        void SetClosable(bool closable, CloseCallback callback = nullptr,
                         void* context = nullptr);
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;

        AURA_DEFAULT_WIDGET_BUILDER(TabBar);
    private:
        struct Tab {
            aura::kernel::lib::BasicText<64> text{};
            bool modified = false;
        };
        Tab m_tabs[MAX_TABS]{};
        std::size_t m_count = 0;
        std::int32_t m_selected = 0;
        bool m_closable = false;
        CloseCallback m_close = nullptr;
        void* m_close_context = nullptr;
    };

} /* namespace aura::ui */
