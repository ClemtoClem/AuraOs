#pragma once

/**
 * @file remote_view.hpp
 * @brief Widget `RemoteView`.
 */

#include "ui/widgets/base.hpp"

namespace aura::ui {

    class RemoteView : public Widget {
    public:
        enum class Status : std::uint8_t { Empty, Connecting, Connected, Error };
        void SetStatus(Status status) { m_status = status; }
        void SetStatusText(aura::kernel::lib::StringView text) { m_text.Assign(text); }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;

        AURA_DEFAULT_WIDGET_BUILDER(RemoteView);
    private:
        Status m_status = Status::Empty;
        aura::kernel::lib::BasicText<96> m_text{};
    };

} /* namespace aura::ui */
