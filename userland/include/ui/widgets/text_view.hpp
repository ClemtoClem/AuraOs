#pragma once

/**
 * @file text_view.hpp
 * @brief Widget `TextView`.
 */

#include "ui/widgets/base.hpp"

namespace aura::ui {

    class TextView : public Widget {
    public:
        TextView() { m_focusable = true; }
        void SetText(aura::kernel::lib::StringView text) { m_text.Assign(text); }
        [[nodiscard]] aura::kernel::lib::StringView Text() const { return m_text.View(); }
        void SetLineNumbers(bool on) { m_line_numbers = on; }
        void SetWrap(bool wrap) { m_wrap = wrap; }
        void SetZoom(std::int32_t zoom) { m_zoom = zoom < 50 ? 50 : zoom; }
        void GotoLine(std::size_t line);
        [[nodiscard]] std::size_t TopLine() const { return m_top_line; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;
    protected:
        aura::kernel::lib::BasicText<4096> m_text{};
        std::size_t m_top_line = 0;
        bool m_line_numbers = true;
        bool m_wrap = false;
        std::int32_t m_zoom = 100;
    public:

        AURA_DEFAULT_WIDGET_BUILDER(TextView);

    };

} /* namespace aura::ui */
