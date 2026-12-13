#include "ui/widgets/mini_player.hpp"

#include "ui/widgets.hpp"
#include "draw.hpp"

namespace aura::ui {

using namespace detail;

void MiniPlayer::SetMedia(aura::kernel::lib::StringView title, aura::kernel::lib::StringView subtitle,
                          bool playing) {
    m_title.Assign(title);
    m_subtitle.Assign(subtitle);
    m_playing = playing;
}

void MiniPlayer::Draw(gfx::Canvas& canvas, const Theme& theme) {
    if (!m_visible_player) return;
    const gfx::Rect<std::int32_t> box{canvas.Width() - 330, canvas.Height() - 126, 300, 76};
    canvas.FillRectBlend(gfx::Rect<std::int32_t>{box.x + 3, box.y + 4, box.width, box.height},
                         theme.palette.shadow);
    canvas.FillRoundedRect(box, 10, theme.palette.surface_alt);
    canvas.DrawRoundedRect(box, 10, theme.palette.border);
    Circle(canvas, {box.x + 34, box.y + 32}, 18, theme.palette.accent, true);
    DrawIcon(canvas, m_playing ? IconButton::Icon::Pause : IconButton::Icon::Play,
             gfx::Rect<std::int32_t>{box.x + 22, box.y + 20, 24, 24}, theme.palette.text);
    TextIn(canvas, gfx::Rect<std::int32_t>{box.x + 62, box.y + 8, box.width - 78, 24}, m_title.View(),
           theme.palette.text);
    TextIn(canvas, gfx::Rect<std::int32_t>{box.x + 62, box.y + 30, box.width - 78, 20},
           m_subtitle.View(), theme.palette.text_dim);
    canvas.FillRoundedRect(gfx::Rect<std::int32_t>{box.x + 62, box.y + 56, box.width - 78, 4}, 2,
                           theme.palette.track);
    canvas.FillRoundedRect(gfx::Rect<std::int32_t>{box.x + 62, box.y + 56,
                                     (box.width - 78) * m_progress / 1000,
                                     4}, 2, theme.palette.accent);
}

} /* namespace aura::ui */
