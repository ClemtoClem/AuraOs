#pragma once

/**
 * @file window_header.hpp
 * @brief Widget `WindowHeader`.
 */

#include "ui/widgets/base.hpp"

namespace aura::ui {

    class WindowHeader : public Widget {
    public:
        void SetTitle(aura::kernel::lib::StringView title) { m_title.Assign(title); }
        [[nodiscard]] aura::kernel::lib::StringView Title() const { return m_title.View(); }
        void SetIcon(aura::kernel::lib::StringView icon) { m_icon.Assign(icon); }
        void SetTitleAlign(Alignment align) { m_title_align = align; }
        void SetSystemButtons(bool visible) { m_system_buttons = visible; }
        void SetCloseCallback(Widget::Action callback, void* context) {
            m_close = callback;
            m_close_context = context;
        }
        void SetMinimizeCallback(Widget::Action callback, void* context) {
            m_minimize = callback;
            m_minimize_context = context;
        }
        void SetMaximizeCallback(Widget::Action callback, void* context) {
            m_maximize = callback;
            m_maximize_context = context;
        }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;

        AURA_DEFAULT_WIDGET_BUILDER(WindowHeader);
    private:
        aura::kernel::lib::BasicText<96> m_title{};
        aura::kernel::lib::BasicText<32> m_icon{};
        Alignment m_title_align = Alignment::Start;
        bool m_system_buttons = true;
        Widget::Action m_close = nullptr;
        void* m_close_context = nullptr;
        Widget::Action m_minimize = nullptr;
        void* m_minimize_context = nullptr;
        Widget::Action m_maximize = nullptr;
        void* m_maximize_context = nullptr;
    };

} /* namespace aura::ui */
