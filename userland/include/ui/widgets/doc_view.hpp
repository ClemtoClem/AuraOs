#pragma once

/**
 * @file doc_view.hpp
 * @brief Widget `DocView`.
 */

#include "ui/widgets/base.hpp"

namespace aura::ui {

    class DocView : public Widget {
    public:
        void SetPages(std::int32_t count) { m_pages = count < 0 ? 0 : count; }
        [[nodiscard]] std::int32_t PageCount() const { return m_pages; }
        void SetZoom(std::int32_t zoom) { m_zoom = zoom < 50 ? 50 : zoom; }
        [[nodiscard]] std::int32_t Zoom() const { return m_zoom; }
        void GoTo(std::int32_t page) {
            m_current = page < 0 ? 0 : (page >= m_pages ? m_pages - 1 : page);
        }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;

        AURA_DEFAULT_WIDGET_BUILDER(DocView);
    private:
        std::int32_t m_pages = 0;
        std::int32_t m_current = 0;
        std::int32_t m_zoom = 100;
    };

} /* namespace aura::ui */
