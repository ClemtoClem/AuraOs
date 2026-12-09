#include "ui/desktop.hpp"

namespace aura::ui {

// ============================================================================
// FENETRE
// ============================================================================

Window::Window() {
    m_focusable = true;
}

Window::Window(core::StringView title) : Window() {
    m_title.Assign(title);
}

gfx::Rect<std::int32_t> Window::TitleBounds() const {
    return gfx::Rect<std::int32_t>{m_bounds.x, m_bounds.y, m_bounds.width, 32};
}

gfx::Rect<std::int32_t> Window::CloseBounds() const {
    return gfx::Rect<std::int32_t>{m_bounds.Right() - CLOSE_SIZE - 8, m_bounds.y + 7, CLOSE_SIZE,
                     CLOSE_SIZE};
}

gfx::Rect<std::int32_t> Window::ContentBounds() const {
    return gfx::Rect<std::int32_t>{m_bounds.x + 1, m_bounds.y + 33, m_bounds.width - 2,
                     m_bounds.height - 34};
}

void Window::SetFocus(bool focused) {
    Widget::SetFocus(focused);
    if (m_content != nullptr) {
        m_content->SetFocus(focused);
    }
}

void Window::MoveTo(gfx::Point<std::int32_t> position) {
    Arrange(gfx::Rect<std::int32_t>{position.x, position.y, m_bounds.width, m_bounds.height});
}

void Window::Arrange(gfx::Rect<std::int32_t> bounds) {
    Widget::Arrange(bounds);
    if (m_content != nullptr) {
        m_content->Arrange(ContentBounds());
    }
}

void Window::Draw(gfx::Canvas& canvas, const Theme& theme) {
    if (!m_visible) {
        return;
    }

    canvas.FillRectBlend(gfx::Rect<std::int32_t>{m_bounds.x + 6, m_bounds.y + 8, m_bounds.width,
                                   m_bounds.height},
                         theme.palette.shadow);
    canvas.FillRoundedRect(m_bounds, 6, m_active ? theme.palette.accent_active
                                                : theme.palette.border);
    canvas.FillRect(ContentBounds(), theme.palette.surface);
    canvas.FillRect(gfx::Rect<std::int32_t>{m_bounds.x + 1, m_bounds.y + 1, m_bounds.width - 2, 31},
                    m_active ? theme.palette.surface_alt : theme.palette.surface);

    // Bouton de fermeture.
    const gfx::Rect<std::int32_t> close = CloseBounds();
    const gfx::Color close_color =
        m_pressed_close ? theme.palette.danger
                        : (m_hover_close ? theme.palette.danger
                                         : theme.palette.surface_hover);
    canvas.FillRoundedRect(close, 4, close_color);
    canvas.DrawLine(gfx::Point<std::int32_t>{close.x + 5, close.y + 5},
                    gfx::Point<std::int32_t>{close.Right() - 6, close.Bottom() - 6},
                    theme.palette.text);
    canvas.DrawLine(gfx::Point<std::int32_t>{close.Right() - 6, close.y + 5},
                    gfx::Point<std::int32_t>{close.x + 5, close.Bottom() - 6},
                    theme.palette.text);

    if (!m_title.Empty()) {
        canvas.DrawTextClipped(TitleBounds().Inset(8), m_bounds.x + 12,
                               m_bounds.y + 8, m_title.View(), theme.palette.text);
    }

    if (m_content != nullptr) {
        canvas.PushClip(ContentBounds());
        m_content->Draw(canvas, theme);
        canvas.PopClip();
    }
}

bool Window::OnEvent(const Event& event) {
    if (!m_visible) {
        return false;
    }

    if (event.type == EventType::MouseDown) {
        if (m_bounds.Contains(event.position)) {
            if (m_close_callback != nullptr && CloseBounds().Contains(event.position)) {
                m_pressed_close = true;
                return true;
            }
            if (TitleBounds().Contains(event.position)) {
                m_dragging = true;
                m_drag_offset = gfx::Point<std::int32_t>{event.position.x - m_bounds.x,
                                           event.position.y - m_bounds.y};
                return true;
            }
            if (m_content != nullptr && ContentBounds().Contains(event.position)) {
                return m_content->OnEvent(event);
            }
            return true;
        }
        return false;
    }

    if (event.type == EventType::MouseMove) {
        m_hover_close = CloseBounds().Contains(event.position);
        if (m_dragging) {
            MoveTo(gfx::Point<std::int32_t>{event.position.x - m_drag_offset.x,
                              event.position.y - m_drag_offset.y});
            return true;
        }
        if (m_content != nullptr && ContentBounds().Contains(event.position)) {
            return m_content->OnEvent(event);
        }
        return m_hover_close;
    }

    if (event.type == EventType::MouseUp) {
        if (m_pressed_close) {
            m_pressed_close = false;
            if (CloseBounds().Contains(event.position) && m_close_callback != nullptr) {
                m_close_callback(m_close_context, *this);
            }
            return true;
        }
        if (m_dragging) {
            m_dragging = false;
            return true;
        }
        if (m_content != nullptr && ContentBounds().Contains(event.position)) {
            return m_content->OnEvent(event);
        }
        return false;
    }

    if (event.type == EventType::KeyDown || event.type == EventType::KeyUp ||
        event.type == EventType::Text || event.type == EventType::Wheel) {
        return m_content != nullptr && m_content->OnEvent(event);
    }

    return false;
}

// ============================================================================
// BUREAU
// ============================================================================

void Desktop::Initialise(gfx::Canvas& canvas) {
    m_canvas = &canvas;
    m_cursor = gfx::Point<std::int32_t>{canvas.Width() / 2, canvas.Height() / 2};
    DrawBackground();
}

Window* Desktop::AddWindow(Window& window) {
    if (m_count >= MAX_WINDOWS) {
        return nullptr;
    }
    for (std::size_t index = 0; index < m_count; ++index) {
        if (m_windows[index] == &window) {
            Focus(window);
            return &window;
        }
    }
    m_windows[m_count++] = &window;
    Focus(window);
    return &window;
}

void Desktop::CloseWindow(Window& window) {
    std::size_t index = 0;
    for (; index < m_count; ++index) {
        if (m_windows[index] == &window) {
            break;
        }
    }
    if (index == m_count) {
        return;
    }
    for (std::size_t move = index + 1; move < m_count; ++move) {
        m_windows[move - 1] = m_windows[move];
    }
    --m_count;
    if (m_launcher == &window) {
        m_launcher = nullptr;
    }
    if (m_focused == &window) {
        m_focused = m_count != 0 ? m_windows[m_count - 1] : nullptr;
        if (m_focused != nullptr) {
            m_focused->SetFocusedWindow(true);
        }
    }
    window.SetVisible(false);
}

void Desktop::Focus(Window& window) {
    for (std::size_t index = 0; index < m_count; ++index) {
        if (m_windows[index] != nullptr) {
            m_windows[index]->SetFocusedWindow(m_windows[index] == &window);
        }
    }
    m_focused = &window;
    window.SetFocus(true);
}

void Desktop::Raise(std::size_t index) {
    if (index >= m_count) {
        return;
    }
    Window* window = m_windows[index];
    for (std::size_t move = index + 1; move < m_count; ++move) {
        m_windows[move - 1] = m_windows[move];
    }
    m_windows[m_count - 1] = window;
    Focus(*window);
}

Window* Desktop::WindowAt(gfx::Point<std::int32_t> point) const {
    for (std::size_t index = m_count; index != 0; --index) {
        Window* window = m_windows[index - 1];
        if (window != nullptr && window->Visible() &&
            window->Bounds().Contains(point)) {
            return window;
        }
    }
    return nullptr;
}

bool Desktop::Handle(const Event& event) {
    if (event.type == EventType::MouseMove || event.type == EventType::MouseDown ||
        event.type == EventType::MouseUp) {
        m_cursor = event.position;
        if (m_canvas != nullptr) {
            if (m_cursor.x < 0) m_cursor.x = 0;
            if (m_cursor.y < 0) m_cursor.y = 0;
            if (m_cursor.x >= m_canvas->Width()) m_cursor.x = m_canvas->Width() - 1;
            if (m_cursor.y >= m_canvas->Height()) m_cursor.y = m_canvas->Height() - 1;
        }
    }

    if (event.type == EventType::MouseDown && m_canvas != nullptr &&
        event.position.y >= m_canvas->Height() - m_theme.taskbar_height) {
        const gfx::Rect<std::int32_t> launcher{12, m_canvas->Height() - m_theme.taskbar_height + 8,
                                 40, 28};
        if (launcher.Contains(event.position) && m_launcher != nullptr) {
            m_launcher->SetVisible(true);
            Focus(*m_launcher);
            return true;
        }
        const std::size_t visible = TaskbarVisibleCount();
        std::size_t slot = 0;
        for (std::size_t index = 0; index < m_count; ++index) {
            Window* window = m_windows[index];
            if (window == nullptr || !window->Visible()) {
                continue;
            }
            const gfx::Rect<std::int32_t> tile =
                TaskbarTileRect(slot++, visible);
            if (tile.Contains(event.position)) {
                Focus(*window);
                return true;
            }
        }
    }

    if (event.type == EventType::MouseDown) {
        Window* target = WindowAt(event.position);
        if (target == nullptr) {
            m_notification.Clear();
            return false;
        }
        std::size_t index = 0;
        while (index < m_count && m_windows[index] != target) {
            ++index;
        }
        Raise(index);
        return target->OnEvent(event);
    }

    if (event.type == EventType::MouseMove) {
        if (m_focused != nullptr) {
            const bool was_dragging = m_focused->OnEvent(event);
            if (was_dragging) {
                return true;
            }
        }
        Window* target = WindowAt(event.position);
        return target != nullptr && target->OnEvent(event);
    }

    if (m_focused != nullptr &&
        (event.type == EventType::KeyDown || event.type == EventType::KeyUp ||
         event.type == EventType::Text || event.type == EventType::Wheel ||
         event.type == EventType::MouseUp)) {
        return m_focused->OnEvent(event);
    }
    return false;
}

void Desktop::DrawBackground() {
    if (m_canvas == nullptr) {
        return;
    }
    const gfx::Color top = m_theme.palette.background;
    const gfx::Color bottom = m_theme.palette.background_alt;
    for (std::int32_t y = 0; y < m_canvas->Height(); ++y) {
        const auto amount = static_cast<std::uint8_t>(
            (static_cast<std::uint32_t>(y) * 255u) /
            static_cast<std::uint32_t>(m_canvas->Height()));
        m_canvas->FillRect(gfx::Rect<std::int32_t>{0, y, m_canvas->Width(), 1},
                           top.Mix(bottom, amount));
    }

    // Grille discrete : donne une echelle au bureau sans distraire.
    for (std::int32_t x = 0; x < m_canvas->Width(); x += 48) {
        m_canvas->FillRect(gfx::Rect<std::int32_t>{x, 0, 1, m_canvas->Height()},
                           m_theme.palette.background_alt);
    }
    for (std::int32_t y = 0; y < m_canvas->Height(); y += 48) {
        m_canvas->FillRect(gfx::Rect<std::int32_t>{0, y, m_canvas->Width(), 1},
                           m_theme.palette.background_alt);
    }
}

void Desktop::DrawStatus() {
    if (m_canvas == nullptr) {
        return;
    }
    const std::int32_t width = 230;
    const gfx::Rect<std::int32_t> panel{m_canvas->Width() - width - 20,
                          m_theme.topbar_height + 18, width, 174};
    m_canvas->FillRectBlend(gfx::Rect<std::int32_t>{panel.x + 4, panel.y + 6, panel.width,
                                       panel.height},
                            m_theme.palette.shadow);
    m_canvas->FillRoundedRect(panel, 10, m_theme.palette.surface);
    m_canvas->DrawRoundedRect(panel, 10, m_theme.palette.border);

    m_canvas->DrawText(panel.x + 14, panel.y + 12, "SYSTEME", m_theme.palette.accent);
    m_canvas->FillRect(gfx::Rect<std::int32_t>{panel.x + 14, panel.y + 32, panel.width - 28, 1},
                       m_theme.palette.border);
    m_canvas->DrawText(panel.x + 14, panel.y + 42, m_uptime.View(),
                       m_theme.palette.text_dim);
    m_canvas->DrawText(panel.x + 14, panel.y + 62, m_memory.View(),
                       m_theme.palette.text_dim);

    core::SmallText processes;
    processes.Append("taches : ");
    processes.AppendUnsigned(m_processes);
    m_canvas->DrawText(panel.x + 14, panel.y + 82, processes.View(),
                       m_theme.palette.text_dim);
    core::SmallText devices;
    devices.Append("periph. : ");
    devices.AppendUnsigned(m_devices);
    m_canvas->DrawText(panel.x + 14, panel.y + 100, devices.View(),
                       m_theme.palette.text_dim);

    m_canvas->DrawText(panel.x + 14, panel.y + 124, "charge du tas", m_theme.palette.text_dim);
    gfx::Rect<std::int32_t> bar{panel.x + 14, panel.y + 144, panel.width - 28, 8};
    m_canvas->FillRoundedRect(bar, 4, m_theme.palette.surface_alt);
    m_canvas->FillRoundedRect(
        gfx::Rect<std::int32_t>{bar.x, bar.y, (bar.width * 37) / 100, bar.height}, 4,
        m_theme.palette.success);

    if (!m_notification.Empty()) {
        const gfx::Rect<std::int32_t> notice{panel.x, panel.Bottom() + 10, panel.width, 34};
        m_canvas->FillRoundedRect(notice, 8, m_theme.palette.selection);
        m_canvas->DrawTextClipped(notice.Inset(8), notice.x + 10, notice.y + 9,
                                  m_notification.View(), m_theme.palette.text);
    }
}

void Desktop::DrawTopBar() {
    if (m_canvas == nullptr) {
        return;
    }
    const gfx::Rect<std::int32_t> bar{0, 0, m_canvas->Width(), m_theme.topbar_height};
    m_canvas->FillRect(bar, m_theme.palette.surface);
    m_canvas->FillRect(gfx::Rect<std::int32_t>{0, bar.Bottom() - 2, bar.width, 2},
                       m_theme.palette.accent);

    m_canvas->FillRoundedRect(gfx::Rect<std::int32_t>{12, 8, 20, 20}, 6, m_theme.palette.accent);
    m_canvas->DrawText(18, 11, "A", m_theme.palette.text);
    m_canvas->DrawText(42, 10, "AuraOS", m_theme.palette.text);
    m_canvas->DrawText(112, 11, "bare-metal desktop", m_theme.palette.text_dim);

    // Indicateur d'etat.
    m_canvas->FillRect(gfx::Rect<std::int32_t>{bar.width - 188, 15, 8, 8},
                       m_theme.palette.success);
    m_canvas->DrawText(bar.width - 172, 10, "services", m_theme.palette.text_dim);
    m_canvas->DrawText(bar.width - 76, 10, m_clock.View(), m_theme.palette.text);
}

std::size_t Desktop::TaskbarVisibleCount() const {
    std::size_t count = 0;
    for (std::size_t index = 0; index < m_count; ++index) {
        if (m_windows[index] != nullptr && m_windows[index]->Visible()) {
            ++count;
        }
    }
    return count;
}

gfx::Rect<std::int32_t> Desktop::TaskbarTileRect(std::size_t slot,
                                                 std::size_t count) const {
    if (m_canvas == nullptr || count == 0 || slot >= count) {
        return {};
    }
    const std::int32_t bar_y = m_canvas->Height() - m_theme.taskbar_height;
    const std::int32_t start = 12 + 40 + 12;  // Apres le bouton lanceur.
    const std::int32_t right_margin = 12;
    const std::int32_t gap = 6;
    const std::int32_t available =
        m_canvas->Width() - start - right_margin;
    std::int32_t width =
        (available - gap * (static_cast<std::int32_t>(count) - 1)) /
        static_cast<std::int32_t>(count);
    if (width > 170) width = 170;
    if (width < 32) width = 32;
    const std::int32_t x =
        start + static_cast<std::int32_t>(slot) * (width + gap);
    return gfx::Rect<std::int32_t>{x, bar_y + 6, width, 32};
}

void Desktop::DrawTaskbar() {
    if (m_canvas == nullptr) {
        return;
    }
    const gfx::Rect<std::int32_t> bar{0, m_canvas->Height() - m_theme.taskbar_height,
                        m_canvas->Width(), m_theme.taskbar_height};
    m_canvas->FillRect(bar, m_theme.palette.surface);
    m_canvas->FillRect(gfx::Rect<std::int32_t>{0, bar.y, bar.width, 1}, m_theme.palette.border);

    // Bouton lanceur, dessine comme une petite tuile.
    const gfx::Rect<std::int32_t> launcher{12, bar.y + 8, 40, 28};
    m_canvas->FillRoundedRect(launcher, 6, m_theme.palette.accent);
    m_canvas->DrawText(launcher.x + 10, launcher.y + 7, ">_", m_theme.palette.text);

    const std::size_t visible = TaskbarVisibleCount();
    std::size_t slot = 0;
    for (std::size_t index = 0; index < m_count; ++index) {
        Window* window = m_windows[index];
        if (window == nullptr || !window->Visible()) {
            continue;
        }
        const gfx::Rect<std::int32_t> tile = TaskbarTileRect(slot++, visible);
        const bool active = window == m_focused;
        m_canvas->FillRoundedRect(tile, 6, active ? m_theme.palette.selection
                                                  : m_theme.palette.surface_alt);
        if (active) {
            m_canvas->FillRoundedRect(gfx::Rect<std::int32_t>{tile.x, tile.y + 4, 3, 24}, 2,
                                      m_theme.palette.accent);
        }
        // La zone de clip doit laisser passer la hauteur d'un glyphe (16 px) :
        // un inset de 10 sur une tuile de 32 px ne laissait que 12 px et
        // aucune lettre n'etait dessinee.
        const gfx::Rect<std::int32_t> text_clip{tile.x + 8, tile.y + 4, tile.width - 16,
                                  tile.height - 8};
        m_canvas->DrawTextClipped(text_clip, tile.x + 12, tile.y + 8,
                                  window->Title(), m_theme.palette.text);
    }

    // Le rappel clavier ne s'affiche que s'il reste de la place a droite des
    // tuiles ; avec plusieurs fenetres, elles doivent passer avant lui.
    const std::int32_t right = m_canvas->Width() - 12;
    const std::int32_t hint_left = right - 82;
    if (visible == 0 ||
        TaskbarTileRect(visible - 1, visible).Right() + 8 < hint_left) {
        m_canvas->DrawText(hint_left, bar.y + 14, "Ctrl+Alt+T",
                           m_theme.palette.text_dim);
    }
}

void Desktop::DrawCursor() {
    if (m_canvas == nullptr || !m_cursor_visible) {
        return;
    }
    const gfx::Point<std::int32_t> p = m_cursor;
    for (std::int32_t row = 0; row < 14; ++row) {
        const std::int32_t width = row < 10 ? row / 2 + 1 : 14 - row;
        m_canvas->FillRect(gfx::Rect<std::int32_t>{p.x, p.y + row, width, 1},
                           gfx::Color::Rgb(0xFFFFFFFF));
        m_canvas->FillRect(gfx::Rect<std::int32_t>{p.x - 1, p.y + row, 1, 1},
                           gfx::Color::Rgb(0x101010));
    }
}

void Desktop::Draw() {
    if (m_canvas == nullptr) {
        return;
    }
    DrawBackground();
    DrawStatus();
    for (std::size_t index = 0; index < m_count; ++index) {
        if (m_windows[index] != nullptr && m_windows[index]->Visible()) {
            m_windows[index]->Draw(*m_canvas, m_theme);
        }
    }
    DrawTopBar();
    DrawTaskbar();
    DrawCursor();
}

} /* namespace aura::ui */
