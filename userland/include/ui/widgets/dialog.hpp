#pragma once

/**
 * @file dialog.hpp
 * @brief Widget `Dialog`.
 */

#include "ui/widgets/base.hpp"

namespace aura::ui {

    class Dialog : public Widget {
    public:
        using CloseCallback = void (*)(void* context, std::int32_t button);
        void Show(aura::kernel::lib::StringView title, aura::kernel::lib::StringView message);
        void Close();
        [[nodiscard]] bool IsOpen() const { return m_open; }
        void SetButtons(const aura::kernel::lib::StringView* labels, std::size_t count);
        void SetCloseCallback(CloseCallback callback, void* context) {
            m_callback = callback;
            m_close_context = context;
        }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;

        AURA_DEFAULT_WIDGET_BUILDER(Dialog);
    private:
        aura::kernel::lib::BasicText<96> m_title{};
        aura::kernel::lib::BasicText<256> m_message{};
        aura::kernel::lib::BasicText<32> m_buttons[4]{};
        std::size_t m_button_count = 0;
        bool m_open = false;
        CloseCallback m_callback = nullptr;
        void* m_close_context = nullptr;
    };

} /* namespace aura::ui */
