#pragma once

/**
 * @file navigator.hpp
 * @brief Widget `Navigator`.
 */

#include "ui/widgets/base.hpp"
#include "ui/widgets/page.hpp"

namespace aura::ui {

    class Navigator : public Widget {
    public:
        static constexpr std::size_t MAX_PAGES = 8;
        Navigator() { m_focusable = true; }
        bool Push(Page& page);
        bool Pop();
        void PopToRoot() { m_depth = m_depth == 0 ? 0 : 1; }
        [[nodiscard]] std::size_t Depth() const { return m_depth; }
        [[nodiscard]] Page* Current() const {
            return m_depth == 0 ? nullptr : m_pages[m_depth - 1];
        }
        void Arrange(gfx::Rect<std::int32_t> bounds) override;
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;

        AURA_DEFAULT_WIDGET_BUILDER(Navigator);
    private:
        Page* m_pages[MAX_PAGES]{};
        std::size_t m_depth = 0;
    };

} /* namespace aura::ui */
