#pragma once

/**
 * @file app_bar.hpp
 * @brief Widget `AppBar`.
 */

#include "ui/widgets/base.hpp"

namespace aura::ui {

    class AppBar : public Widget {
    public:
        enum class BackMode : std::uint8_t { Auto, Always, Never };
        void SetTitle(aura::kernel::lib::StringView title) { m_title.Assign(title); }
        void SetBackMode(BackMode mode) { m_back = mode; }
        void SetOnBack(Widget::Action callback, void* context) {
            m_on_back = callback;
            m_back_context = context;
        }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;

        AURA_DEFAULT_WIDGET_BUILDER(AppBar);
    private:
        aura::kernel::lib::BasicText<96> m_title{};
        BackMode m_back = BackMode::Auto;
        Widget::Action m_on_back = nullptr;
        void* m_back_context = nullptr;
    };

} /* namespace aura::ui */
