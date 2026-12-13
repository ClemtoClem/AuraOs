#pragma once

/**
 * @file md_view.hpp
 * @brief Widget `MdView`.
 */

#include "ui/widgets/base.hpp"
#include "ui/widgets/text_view.hpp"

namespace aura::ui {

    class MdView : public TextView {
    public:
        void SetMarkdown(aura::kernel::lib::StringView source) { m_text.Assign(source); }
        [[nodiscard]] std::size_t HeadingCount() const { return m_headings; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;

        AURA_DEFAULT_WIDGET_BUILDER(MdView);
    private:
        std::size_t m_headings = 0;
    };

} /* namespace aura::ui */
