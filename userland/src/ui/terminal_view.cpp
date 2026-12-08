#include "ui/terminal_view.hpp"

namespace aura::ui {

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
    NewLine();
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

    if (m_callback != nullptr) {
        m_callback(m_context, answer.View());
    }
}

bool TerminalView::OnEvent(const Event& event) {
    if (!m_visible || !m_enabled) {
        return false;
    }
    if (event.type == EventType::MouseDown) {
        if (m_bounds.Contains(event.position)) {
            SetFocus(true);
            return true;
        }
        return false;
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
    if (event.codepoint >= 0x20 && event.codepoint < 0x7F) {
        m_input.Append(static_cast<char>(event.codepoint));
        return true;
    }
    return false;
}

void TerminalView::Draw(gfx::Canvas& canvas, const Theme& theme) {
    if (!m_visible) {
        return;
    }

    canvas.FillRoundedRect(m_bounds, 4, theme.palette.background);
    const gfx::Rect content = m_bounds.Inset(8);
    const std::int32_t input_height = 18;
    const std::int32_t rows = (content.height - input_height) / 16;
    const std::size_t visible = rows > 0 ? static_cast<std::size_t>(rows) : 1;

    const std::size_t start = m_count > visible ? m_count - visible : 0;
    for (std::size_t row = 0; row < visible; ++row) {
        const std::size_t index = start + row;
        if (index >= m_count) {
            break;
        }
        const std::size_t line = (m_head + index) % MAX_LINES;
        const gfx::Rect area{content.x, content.y + static_cast<std::int32_t>(row) * 16,
                             content.width, 16};
        canvas.DrawTextClipped(area, area.x, area.y,
                               core::StringView{m_lines[line], m_lengths[line]},
                               theme.palette.text);
    }

    const std::int32_t input_y = content.Bottom() - input_height +
                                 (input_height - 16) / 2;
    canvas.DrawTextClipped(content, content.x, input_y, m_prompt.View(),
                           theme.palette.success);
    const std::int32_t prompt_width = gfx::Canvas::TextWidth(m_prompt.View());
    canvas.DrawTextClipped(content, content.x + prompt_width, input_y, m_input.View(),
                           theme.palette.text);

    if (m_focused) {
        const std::int32_t cursor = content.x + prompt_width +
                                    static_cast<std::int32_t>(m_input.Size()) * 8;
        canvas.FillRect(gfx::Rect{cursor, input_y, 8, 16},
                        m_busy ? theme.palette.warning : theme.palette.accent);
    }
}

gfx::Size TerminalView::Measure(gfx::Size available) const {
    return gfx::Size{available.width, available.height};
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
