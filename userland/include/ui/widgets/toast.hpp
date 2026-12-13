#pragma once

/**
 * @file toast.hpp
 * @brief Widget `Toast`.
 */

#include "ui/widgets/base.hpp"

namespace aura::ui {

    class Toast : public Widget {
    public:
        void Show(aura::kernel::lib::StringView text) {
            m_text.Assign(text);
            m_visible_toast = true;
        }
        void Hide() { m_visible_toast = false; }
        [[nodiscard]] bool IsVisibleToast() const { return m_visible_toast; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;

        AURA_DEFAULT_WIDGET_BUILDER(Toast);
    private:
        aura::kernel::lib::BasicText<192> m_text{};
        bool m_visible_toast = false;
    };

} /* namespace aura::ui */
