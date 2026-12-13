#pragma once

/**
 * @file mini_player.hpp
 * @brief Widget `MiniPlayer`.
 */

#include "ui/widgets/base.hpp"

namespace aura::ui {

    class MiniPlayer : public Widget {
    public:
        void SetMedia(aura::kernel::lib::StringView title, aura::kernel::lib::StringView subtitle, bool playing);
        void SetProgress(std::int32_t progress) { m_progress = progress; }
        void ShowPlayer(bool visible = true) { m_visible_player = visible; }
        [[nodiscard]] bool IsPlayerVisible() const { return m_visible_player; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;

        AURA_DEFAULT_WIDGET_BUILDER(MiniPlayer);
    private:
        aura::kernel::lib::BasicText<64> m_title{};
        aura::kernel::lib::BasicText<64> m_subtitle{};
        std::int32_t m_progress = 0;
        bool m_playing = false;
        bool m_visible_player = false;
    };

} /* namespace aura::ui */
