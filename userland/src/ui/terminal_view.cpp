#include "ui/terminal_view.hpp"

namespace aura::ui {

namespace {

    constexpr std::int32_t TEXT_INSET = 8;
    constexpr std::int32_t MIN_THUMB = 16;

    [[nodiscard]] std::uint32_t RowsFor(std::size_t length, std::int32_t columns) {
        if (columns < 1) columns = 1;
        const std::uint32_t width = static_cast<std::uint32_t>(columns);
        const std::uint32_t size = static_cast<std::uint32_t>(length);
        return size == 0 ? 1u : (size + width - 1u) / width;
    }

} /* namespace */

TerminalView::TerminalView() {
    m_focusable = true;
    m_prompt.Assign("aura> ");
    Clear();
}

void TerminalView::NewLine() {
    const std::size_t index = (m_head + m_count) % MAX_LINES;
    for (std::size_t column = 0; column <= MAX_COLUMNS; ++column) {
        m_lines[index][column] = '\0';
    }
    m_lengths[index] = 0;
    if (m_count == MAX_LINES) {
        m_head = (m_head + 1) % MAX_LINES;
    } else {
        ++m_count;
    }
}

void TerminalView::EnsureLine() {
    if (m_count == 0) {
        NewLine();
    }
}

char* TerminalView::CurrentLine() {
    EnsureLine();
    return m_lines[(m_head + m_count - 1) % MAX_LINES];
}

void TerminalView::SetCurrentLength(std::size_t length) {
    EnsureLine();
    const std::size_t index = (m_head + m_count - 1) % MAX_LINES;
    if (length > MAX_COLUMNS) {
        length = MAX_COLUMNS;
    }
    m_lengths[index] = static_cast<std::uint16_t>(length);
    m_lines[index][length] = '\0';
}

void TerminalView::Write(core::StringView text) {
    for (std::size_t index = 0; index < text.Size(); ++index) {
        const char character = text[index];
        if (character == '\r') {
            continue;
        }
        if (character == '\n') {
            NewLine();
            continue;
        }
        if (character == '\b') {
            const std::size_t index_line = (m_head + m_count - 1) % MAX_LINES;
            if (m_count != 0 && m_lengths[index_line] > 0) {
                SetCurrentLength(m_lengths[index_line] - 1);
            }
            continue;
        }
        const std::size_t index_line = (m_head + m_count - 1) % MAX_LINES;
        if (m_count != 0 && m_lengths[index_line] >= MAX_COLUMNS) {
            NewLine();
        }
        EnsureLine();
        const std::size_t current = (m_head + m_count - 1) % MAX_LINES;
        if (m_lengths[current] < MAX_COLUMNS) {
            const std::size_t length = m_lengths[current];
            m_lines[current][length] = character;
            m_lengths[current] = static_cast<std::uint16_t>(length + 1);
            m_lines[current][length + 1] = '\0';
        }
    }
    ClampScroll();
}

void TerminalView::WriteLine(core::StringView text) {
    Write(text);
    Write(core::StringView{"\n", 1});
}

void TerminalView::Clear() {
    for (auto& line : m_lines) {
        line[0] = '\0';
    }
    for (auto& length : m_lengths) {
        length = 0;
    }
    m_head = 0;
    m_count = 0;
    m_scroll = 0;
    m_scroll_x = 0;
    NewLine();
}

void TerminalView::SetWrap(bool wrap) {
    if (m_wrap == wrap) {
        return;
    }
    m_wrap = wrap;
    m_scroll = 0;
    m_scroll_x = 0;
    ClampScroll();
}

void TerminalView::AppendInput(core::StringView text) {
    for (std::size_t index = 0; index < text.Size(); ++index) {
        const char character = text[index];
        if (character >= 0x20 && character < 0x7F) {
            if (m_input.Size() >= MAX_INPUT - 1) break;
            m_input.Append(character);
        } else if (character == '\n' && m_input.Size() < MAX_INPUT - 1) {
            m_input.Append(' ');
        }
    }
}

void TerminalView::EchoCurrentInput() {
    Write(m_prompt.View());
    Write(m_input.View());
    Write(core::StringView{"\n", 1});
}

void TerminalView::Submit() {
    const core::BasicText<MAX_INPUT> answer = m_input;
    EchoCurrentInput();

    if (!answer.Empty()) {
        if (m_history_count < MAX_HISTORY) {
            m_history[m_history_count++] = answer;
        } else {
            for (std::size_t index = 1; index < MAX_HISTORY; ++index) {
                m_history[index - 1] = m_history[index];
            }
            m_history[MAX_HISTORY - 1] = answer;
        }
    }
    m_history_cursor = m_history_count;
    m_input.Clear();
    m_scroll = 0;
    m_scroll_x = 0;

    if (m_callback != nullptr) {
        m_callback(m_context, answer.View());
    }
}

std::uint32_t TerminalView::TotalRows(std::int32_t columns) const {
    if (!m_wrap) {
        return static_cast<std::uint32_t>(m_count == 0 ? 1 : m_count);
    }
    std::uint32_t rows = 0;
    for (std::size_t index = 0; index < m_count; ++index) {
        const std::size_t line = (m_head + index) % MAX_LINES;
        rows += RowsFor(m_lengths[line], columns);
    }
    return rows == 0 ? 1u : rows;
}

void TerminalView::ClampScroll() {
    const std::uint32_t total = TotalRows(m_visible_columns);
    const std::uint32_t maximum =
        total > m_visible_rows ? total - m_visible_rows : 0;
    if (m_scroll > maximum) {
        m_scroll = maximum;
    }
    const std::int32_t maximum_x =
        m_max_columns > m_visible_columns
            ? (m_max_columns - m_visible_columns) * CELL_WIDTH
            : 0;
    if (m_scroll_x > maximum_x) {
        m_scroll_x = maximum_x;
    }
    if (m_scroll_x < 0) {
        m_scroll_x = 0;
    }
}

void TerminalView::ScrollBy(std::int32_t lines) {
    if (lines > 0) {
        m_scroll += static_cast<std::uint32_t>(lines);
    } else if (lines < 0) {
        const auto amount = static_cast<std::uint32_t>(-lines);
        m_scroll = m_scroll > amount ? m_scroll - amount : 0;
    }
    ClampScroll();
}

void TerminalView::ScrollColumnsBy(std::int32_t columns) {
    if (m_wrap) {
        return;
    }
    m_scroll_x += columns * CELL_WIDTH;
    ClampScroll();
}

void TerminalView::ScrollToBottom() {
    m_scroll = 0;
    m_scroll_x = 0;
}

void TerminalView::UpdateScrollFromVertical(gfx::Point<std::int32_t> point) {
    const std::int32_t travel = m_vertical_track.height - MIN_THUMB;
    if (travel <= 0 || m_total_rows <= m_visible_rows) {
        m_scroll = 0;
        return;
    }
    std::int32_t offset = point.y - m_vertical_track.y - MIN_THUMB / 2;
    if (offset < 0) offset = 0;
    if (offset > travel) offset = travel;
    const std::uint32_t maximum = m_total_rows - m_visible_rows;
    const auto position = static_cast<std::uint32_t>(
        (static_cast<std::uint64_t>(offset) * maximum) /
        static_cast<std::uint64_t>(travel));
    m_scroll = maximum - position;
}

void TerminalView::UpdateScrollFromHorizontal(gfx::Point<std::int32_t> point) {
    if (m_wrap || m_max_columns <= m_visible_columns) {
        m_scroll_x = 0;
        return;
    }
    const std::int32_t travel = m_horizontal_track.width - MIN_THUMB;
    if (travel <= 0) {
        m_scroll_x = 0;
        return;
    }
    std::int32_t offset = point.x - m_horizontal_track.x - MIN_THUMB / 2;
    if (offset < 0) offset = 0;
    if (offset > travel) offset = travel;
    const std::int32_t maximum =
        (m_max_columns - m_visible_columns) * CELL_WIDTH;
    m_scroll_x = static_cast<std::int32_t>(
        (static_cast<std::int64_t>(offset) * maximum) /
        static_cast<std::int64_t>(travel));
}

bool TerminalView::OnEvent(const Event& event) {
    if (!m_visible || !m_enabled) {
        return false;
    }

    if (event.type == EventType::MouseDown) {
        if (!m_bounds.Contains(event.position)) {
            return false;
        }
        SetFocus(true);
        if (m_vertical_track.Contains(event.position)) {
            m_drag_vertical = true;
            UpdateScrollFromVertical(event.position);
            return true;
        }
        if (m_horizontal_track.Contains(event.position)) {
            m_drag_horizontal = true;
            UpdateScrollFromHorizontal(event.position);
            return true;
        }
        return true;
    }

    if (event.type == EventType::MouseMove) {
        if (m_drag_vertical) {
            UpdateScrollFromVertical(event.position);
            return true;
        }
        if (m_drag_horizontal) {
            UpdateScrollFromHorizontal(event.position);
            return true;
        }
        return false;
    }

    if (event.type == EventType::MouseUp) {
        const bool was_dragging = m_drag_vertical || m_drag_horizontal;
        m_drag_vertical = false;
        m_drag_horizontal = false;
        if (was_dragging) {
            return true;
        }
        return false;
    }

    if (event.type == EventType::Wheel && m_bounds.Contains(event.position)) {
        const std::int32_t amount = event.wheel * 3;
        if (event.shift) {
            ScrollColumnsBy(amount);
        } else {
            ScrollBy(amount);
        }
        return true;
    }

    if (!m_focused || event.type != EventType::KeyDown) {
        return false;
    }

    if (event.key == static_cast<std::uint16_t>(Key::Enter)) {
        Submit();
        return true;
    }
    if (event.key == static_cast<std::uint16_t>(Key::Backspace)) {
        if (!m_input.Empty()) {
            m_input.Truncate(m_input.Size() - 1);
        }
        return true;
    }
    if (event.key == static_cast<std::uint16_t>(Key::PageUp)) {
        ScrollBy(static_cast<std::int32_t>(m_visible_rows));
        return true;
    }
    if (event.key == static_cast<std::uint16_t>(Key::PageDown)) {
        ScrollBy(-static_cast<std::int32_t>(m_visible_rows));
        return true;
    }
    if (event.key == static_cast<std::uint16_t>(Key::Up)) {
        if (m_history_cursor > 0) {
            --m_history_cursor;
            m_input.Assign(m_history[m_history_cursor].View());
        }
        return true;
    }
    if (event.key == static_cast<std::uint16_t>(Key::Down)) {
        if (m_history_cursor + 1 < m_history_count) {
            ++m_history_cursor;
            m_input.Assign(m_history[m_history_cursor].View());
        } else {
            m_history_cursor = m_history_count;
            m_input.Clear();
        }
        return true;
    }
    if (event.key == static_cast<std::uint16_t>(Key::Escape)) {
        m_input.Clear();
        return true;
    }
    if (!event.control && !event.alt && event.codepoint >= 0x20 &&
        event.codepoint < 0x7F && m_input.Size() < MAX_INPUT - 1) {
        m_input.Append(static_cast<char>(event.codepoint));
        return true;
    }
    return false;
}

void TerminalView::DrawScrollbars(gfx::Canvas& canvas, const Theme& theme,
                                  gfx::Rect<std::int32_t> content, gfx::Rect<std::int32_t> text_area,
                                  std::uint32_t total_rows,
                                  std::int32_t max_columns) {
    const bool vertical = total_rows > m_visible_rows;
    if (vertical) {
        m_vertical_track = gfx::Rect<std::int32_t>{content.Right() - SCROLLBAR, text_area.y,
                                     SCROLLBAR, text_area.height};
        canvas.FillRoundedRect(m_vertical_track, SCROLLBAR / 2,
                               theme.palette.surface_alt);
        const std::int32_t track_height = m_vertical_track.height;
        std::int32_t thumb = static_cast<std::int32_t>(
            (static_cast<std::uint64_t>(track_height) * m_visible_rows) /
            total_rows);
        if (thumb < MIN_THUMB) thumb = MIN_THUMB;
        if (thumb > track_height) thumb = track_height;
        const std::int32_t travel = track_height - thumb;
        const std::uint32_t maximum = total_rows - m_visible_rows;
        const std::int32_t offset =
            maximum == 0
                ? 0
                : static_cast<std::int32_t>(
                      (static_cast<std::uint64_t>(maximum - m_scroll) * static_cast<std::uint64_t>(travel)) /
                      maximum);
        canvas.FillRoundedRect(
            gfx::Rect<std::int32_t>{m_vertical_track.x, m_vertical_track.y + offset, SCROLLBAR,
                      thumb},
            SCROLLBAR / 2, theme.palette.text_dim);
    } else {
        m_vertical_track = gfx::Rect<std::int32_t>{};
    }

    const bool horizontal = !m_wrap && max_columns > m_visible_columns;
    if (horizontal) {
        m_horizontal_track = gfx::Rect<std::int32_t>{text_area.x,
                                       content.Bottom() - SCROLLBAR,
                                       text_area.width, SCROLLBAR};
        canvas.FillRoundedRect(m_horizontal_track, SCROLLBAR / 2,
                               theme.palette.surface_alt);
        std::int32_t thumb = static_cast<std::int32_t>(
            (static_cast<std::uint64_t>(m_horizontal_track.width) *
             static_cast<std::uint32_t>(m_visible_columns)) /
            static_cast<std::uint32_t>(max_columns));
        if (thumb < MIN_THUMB) thumb = MIN_THUMB;
        if (thumb > m_horizontal_track.width) thumb = m_horizontal_track.width;
        const std::int32_t travel = m_horizontal_track.width - thumb;
        const std::int32_t maximum =
            (max_columns - m_visible_columns) * CELL_WIDTH;
        const std::int32_t offset =
            maximum == 0
                ? 0
                : static_cast<std::int32_t>(
                      (static_cast<std::int64_t>(m_scroll_x) * travel) / maximum);
        canvas.FillRoundedRect(
            gfx::Rect<std::int32_t>{m_horizontal_track.x + offset, m_horizontal_track.y, thumb,
                      SCROLLBAR},
            SCROLLBAR / 2, theme.palette.text_dim);
    } else {
        m_horizontal_track = gfx::Rect<std::int32_t>{};
    }
}

void TerminalView::Draw(gfx::Canvas& canvas, const Theme& theme) {
    if (!m_visible) {
        return;
    }

    canvas.FillRoundedRect(m_bounds, 4, theme.palette.background);
    const gfx::Rect<std::int32_t> content = m_bounds.Inset(TEXT_INSET);
    const std::int32_t input_height = 18;

    // Le calcul des barres se fait avant le texte : la zone utile depend de
    // leur presence, comme dans un terminal graphique classique.
    std::int32_t max_columns = 1;
    for (std::size_t index = 0; index < m_count; ++index) {
        const std::size_t line = (m_head + index) % MAX_LINES;
        const std::int32_t length = static_cast<std::int32_t>(m_lengths[line]);
        if (length > max_columns) max_columns = length;
    }
    const std::int32_t provisional_columns =
        content.width > 0 ? content.width / CELL_WIDTH : 1;
    const std::uint32_t provisional_total = TotalRows(provisional_columns);
    const bool needs_vertical =
        provisional_total > static_cast<std::uint32_t>(
                                 (content.height - input_height) / CELL_HEIGHT);
    const bool needs_horizontal = !m_wrap && max_columns > provisional_columns;

    gfx::Rect<std::int32_t> text_area = content;
    text_area.height -= input_height;
    if (needs_vertical) text_area.width -= SCROLLBAR + 4;
    if (needs_horizontal) text_area.height -= SCROLLBAR + 4;
    if (text_area.width < CELL_WIDTH) text_area.width = CELL_WIDTH;
    if (text_area.height < CELL_HEIGHT) text_area.height = CELL_HEIGHT;

    m_visible_columns = text_area.width / CELL_WIDTH;
    m_visible_rows = static_cast<std::uint32_t>(text_area.height / CELL_HEIGHT);
    if (m_visible_rows == 0) m_visible_rows = 1;
    m_total_rows = TotalRows(m_visible_columns);
    m_max_columns = max_columns;

    const std::uint32_t maximum =
        m_total_rows > m_visible_rows ? m_total_rows - m_visible_rows : 0;
    if (m_scroll > maximum) m_scroll = maximum;
    const std::int32_t maximum_x =
        max_columns > m_visible_columns
            ? (max_columns - m_visible_columns) * CELL_WIDTH
            : 0;
    if (m_scroll_x > maximum_x) m_scroll_x = maximum_x;
    if (m_scroll_x < 0) m_scroll_x = 0;

    const std::uint32_t start = maximum - m_scroll;
    const std::uint32_t rows = m_visible_rows;

    if (m_wrap) {
        std::uint32_t row = 0;
        std::uint32_t drawn = 0;
        for (std::size_t index = 0; index < m_count && drawn < rows; ++index) {
            const std::size_t line = (m_head + index) % MAX_LINES;
            const std::size_t length = m_lengths[line];
            const std::uint32_t segments = RowsFor(length, m_visible_columns);
            for (std::uint32_t segment = 0; segment < segments; ++segment) {
                if (row >= start && drawn < rows) {
                    const std::size_t offset =
                        static_cast<std::size_t>(segment) *
                        static_cast<std::size_t>(m_visible_columns);
                    const std::size_t available =
                        offset < length ? length - offset : 0;
                    const std::size_t keep =
                        available < static_cast<std::size_t>(m_visible_columns)
                            ? available
                            : static_cast<std::size_t>(m_visible_columns);
                    const gfx::Rect<std::int32_t> area{
                        text_area.x,
                        text_area.y + static_cast<std::int32_t>(drawn) * CELL_HEIGHT,
                        text_area.width, CELL_HEIGHT};
                    canvas.DrawTextClipped(
                        area, area.x, area.y,
                        core::StringView{m_lines[line] + offset, keep},
                        theme.palette.text);
                    ++drawn;
                }
                ++row;
                if (row >= start + rows) break;
            }
        }
    } else {
        for (std::uint32_t visible = 0; visible < rows; ++visible) {
            const std::uint32_t index = start + visible;
            if (index >= m_count) break;
            const std::size_t line = (m_head + index) % MAX_LINES;
            const gfx::Rect<std::int32_t> area{text_area.x,
                                 text_area.y +
                                     static_cast<std::int32_t>(visible) * CELL_HEIGHT,
                                 text_area.width, CELL_HEIGHT};
            canvas.DrawTextClipped(
                area, area.x - m_scroll_x, area.y,
                core::StringView{m_lines[line], m_lengths[line]},
                theme.palette.text);
        }
    }

    const std::int32_t input_y = content.Bottom() - input_height +
                                 (input_height - CELL_HEIGHT) / 2;
    const gfx::Rect<std::int32_t> input_area{content.x, input_y, content.width, CELL_HEIGHT};
    canvas.DrawTextClipped(input_area, input_area.x, input_y, m_prompt.View(),
                           theme.palette.success);
    const std::int32_t prompt_width = gfx::Canvas::TextWidth(m_prompt.View());
    canvas.DrawTextClipped(input_area, input_area.x + prompt_width, input_y,
                           m_input.View(), theme.palette.text);

    if (m_focused) {
        const std::int32_t cursor = content.x + prompt_width +
                                    static_cast<std::int32_t>(m_input.Size()) *
                                        CELL_WIDTH;
        if (cursor < content.Right()) {
            canvas.FillRect(gfx::Rect<std::int32_t>{cursor, input_y, CELL_WIDTH, CELL_HEIGHT},
                            m_busy ? theme.palette.warning : theme.palette.accent);
        }
    }

    DrawScrollbars(canvas, theme, content, text_area, m_total_rows, max_columns);
}

gfx::Size<std::int32_t> TerminalView::Measure(gfx::Size<std::int32_t> available) const {
    return gfx::Size<std::int32_t>{available.width, available.height};
}

void TerminalView::SetFocus(bool focused) {
    Widget::SetFocus(focused);
}

core::StringView TerminalView::Line(std::size_t index) const {
    if (index >= m_count) {
        return core::StringView{};
    }
    const std::size_t line = (m_head + index) % MAX_LINES;
    return core::StringView{m_lines[line], m_lengths[line]};
}

void TerminalView::CopyText(core::Text& destination) const {
    for (std::size_t index = 0; index < m_count; ++index) {
        destination.Append(Line(index));
        destination.Append('\n');
    }
}

} /* namespace aura::ui */
