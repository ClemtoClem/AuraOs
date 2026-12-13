#include "editor/file_tree.hpp"

#include "sys/abi.hpp"
#include "ui/icons.hpp"

namespace aura::editor {

    using aura::kernel::lib::Vector;

    namespace {

        constexpr std::int32_t HEADER_HEIGHT = 26;
        constexpr std::int32_t INDENT = 14;
        constexpr std::uint64_t DOUBLE_CLICK_MS = 400;
        constexpr std::size_t NONE = static_cast<std::size_t>(-1);

        [[nodiscard]] char Lower(char character) {
            return character >= 'A' && character <= 'Z' ? static_cast<char>(character - 'A' + 'a') : character;
        }

        /// Ordre de la liste : repertoires d'abord, puis nom sans casse.
        template <typename Node>
        [[nodiscard]] bool Less(const Node& left, const Node& right) {
            if (left.directory != right.directory) return left.directory;
            const StringView a = BaseName(left.path.View());
            const StringView b = BaseName(right.path.View());
            const std::size_t size = a.Size() < b.Size() ? a.Size() : b.Size();
            for (std::size_t index = 0; index < size; ++index) {
                const char x = Lower(a[index]);
                const char y = Lower(b[index]);
                if (x != y) return x < y;
            }
            return a.Size() < b.Size();
        }

        [[nodiscard]] bool Hidden(StringView name) {
            // Fichiers temporaires de l'editeur.
            return name.Size() > 5 && name.Sub(name.Size() - 5, 5) == StringView{".~enr"};
        }

    } /* namespace */

    void FileTree::ListChildren(StringView directory, std::uint16_t depth, Vector<Node>& out) const {
        const std::size_t first = out.GetSize();
        PathText name;
        bool is_directory = false;
        for (std::size_t index = 0; index < MAX_NODES; ++index) {
            if (!ListEntry(directory, index, name, is_directory)) break;
            if (name.View() == StringView{"."} || name.View() == StringView{".."} || Hidden(name.View())) continue;
            Node node;
            JoinPath(directory, name.View(), node.path);
            if (node.path.IsTruncated()) continue;
            node.depth = depth;
            node.directory = is_directory;
            out.PushBack(node);
        }
        // Tri par insertion : quelques centaines d'entrees au plus.
        for (std::size_t index = first + 1; index < out.GetSize(); ++index) {
            Node current = out[index];
            std::size_t position = index;
            while (position > first && Less(current, out[position - 1])) {
                out[position] = out[position - 1];
                --position;
            }
            out[position] = current;
        }
    }

    void FileTree::SetRoot(StringView path) {
        m_root.Assign(path.Empty() ? StringView{"/"} : path);
        m_nodes.Clear();
        m_selected = NONE;
        m_top = 0;
        ListChildren(m_root.View(), 0, m_nodes);
    }

    void FileTree::Refresh() {
        // Les repertoires deplies sont relus dans le meme ordre.
        Vector<PathText> expanded;
        for (const Node& node : m_nodes) {
            if (node.directory && node.expanded) expanded.PushBack(node.path);
        }
        PathText selected;
        if (m_selected < m_nodes.GetSize()) selected = m_nodes[m_selected].path;
        Vector<Node> fresh;
        ListChildren(m_root.View(), 0, fresh);
        Vector<Node> result;
        // Parcours en profondeur avec une pile explicite de listes.
        struct Pending {
            Vector<Node> nodes{};
            std::size_t next = 0;
        };
        Vector<Pending> stack;
        stack.EmplaceBack();
        stack.back().nodes = static_cast<Vector<Node>&&>(fresh);
        while (!stack.IsEmpty() && result.GetSize() < MAX_NODES) {
            Pending& top = stack.back();
            if (top.next >= top.nodes.GetSize()) {
                stack.PopBack();
                continue;
            }
            Node node = top.nodes[top.next++];
            bool open = false;
            if (node.directory) {
                for (const PathText& path : expanded) {
                    if (path.View() == node.path.View()) {
                        open = true;
                        break;
                    }
                }
            }
            node.expanded = open;
            result.PushBack(node);
            if (open && stack.GetSize() < 32) {
                Vector<Node> children;
                ListChildren(node.path.View(), static_cast<std::uint16_t>(node.depth + 1), children);
                stack.EmplaceBack();
                stack.back().nodes = static_cast<Vector<Node>&&>(children);
            }
        }
        m_nodes = static_cast<Vector<Node>&&>(result);
        m_selected = NONE;
        for (std::size_t index = 0; index < m_nodes.GetSize(); ++index) {
            if (m_nodes[index].path.View() == selected.View()) m_selected = index;
        }
        if (m_top >= m_nodes.GetSize()) m_top = 0;
    }

    void FileTree::Reveal(StringView path) {
        for (std::size_t index = 0; index < m_nodes.GetSize(); ++index) {
            if (m_nodes[index].path.View() == path) {
                m_selected = index;
                EnsureVisible();
                return;
            }
        }
    }

    StringView FileTree::PathAt(std::size_t index) const {
        return index < m_nodes.GetSize() ? m_nodes[index].path.View() : StringView{};
    }

    bool FileTree::IsDirectoryAt(std::size_t index) const {
        return index < m_nodes.GetSize() && m_nodes[index].directory;
    }

    bool FileTree::ExpandedAt(std::size_t index) const {
        return index < m_nodes.GetSize() && m_nodes[index].expanded;
    }

    StringView FileTree::SelectedDirectory() const {
        if (m_selected >= m_nodes.GetSize()) return m_root.View();
        const Node& node = m_nodes[m_selected];
        if (node.directory) return node.path.View();
        return DirName(node.path.View());
    }

    void FileTree::Toggle(std::size_t index) {
        if (index >= m_nodes.GetSize() || !m_nodes[index].directory) return;
        Vector<Node> result;
        result.Reserve(m_nodes.GetSize());
        for (std::size_t position = 0; position <= index; ++position) result.PushBack(m_nodes[position]);
        Node& node = result.back();
        const std::uint16_t depth = node.depth;
        std::size_t rest = index + 1;
        if (node.expanded) {
            node.expanded = false;
            while (rest < m_nodes.GetSize() && m_nodes[rest].depth > depth) ++rest;
        } else {
            node.expanded = true;
            Vector<Node> children;
            ListChildren(node.path.View(), static_cast<std::uint16_t>(depth + 1), children);
            for (const Node& child : children) {
                if (result.GetSize() + (m_nodes.GetSize() - rest) >= MAX_NODES) break;
                result.PushBack(child);
            }
        }
        for (; rest < m_nodes.GetSize(); ++rest) result.PushBack(m_nodes[rest]);
        m_nodes = static_cast<Vector<Node>&&>(result);
    }

    void FileTree::Activate(std::size_t index) {
        if (index >= m_nodes.GetSize()) return;
        m_selected = index;
        if (m_nodes[index].directory) {
            Toggle(index);
        } else if (m_open != nullptr) {
            // Le chemin est copie : le rappel peut rafraichir la liste.
            const PathText path = m_nodes[index].path;
            m_open(m_context, path.View());
        }
    }

    std::int32_t FileTree::VisibleRows() const {
        const std::int32_t rows = (m_bounds.height - HEADER_HEIGHT) / ROW_HEIGHT;
        return rows > 1 ? rows : 1;
    }

    void FileTree::EnsureVisible() {
        if (m_selected >= m_nodes.GetSize()) return;
        const auto rows = static_cast<std::size_t>(VisibleRows());
        if (m_selected < m_top) m_top = m_selected;
        if (m_selected >= m_top + rows) m_top = m_selected + 1 - rows;
    }

    gfx::Size<std::int32_t> FileTree::Measure(gfx::Size<std::int32_t> available) const {
        return gfx::Size<std::int32_t>{220, available.height};
    }

    void FileTree::Draw(gfx::Canvas& canvas, const ui::Theme& theme) {
        if (!m_visible) return;
        const gfx::Palette& palette = theme.palette;
        canvas.PushClip(m_bounds);
        canvas.FillRect(m_bounds, palette.surface);
        canvas.FillRect(gfx::Rect<std::int32_t>{m_bounds.x, m_bounds.y, 1, m_bounds.height}, palette.border);
        // En-tete : nom du projet.
        const gfx::Rect<std::int32_t> header{m_bounds.x + 1, m_bounds.y, m_bounds.width - 1, HEADER_HEIGHT};
        canvas.FillRect(header, palette.surface_alt);
        const std::int32_t text_height = gfx::Canvas::LineHeight();
        ui::icons::Draw(canvas, ui::Glyph::Folder, gfx::Rect<std::int32_t>{header.x + 6, header.y + 5, 16, 16},
                        palette.accent);
        StringView title = BaseName(m_root.View());
        canvas.DrawTextClipped(gfx::Rect<std::int32_t>{header.x + 26, header.y, header.width - 30, header.height},
                               header.x + 26, header.y + (HEADER_HEIGHT - text_height) / 2, title, palette.text);

        const auto rows = static_cast<std::size_t>(VisibleRows());
        if (m_top > 0 && m_top + rows > m_nodes.GetSize()) {
            m_top = m_nodes.GetSize() > rows ? m_nodes.GetSize() - rows : 0;
        }
        std::int32_t y = m_bounds.y + HEADER_HEIGHT;
        for (std::size_t index = m_top; index < m_nodes.GetSize() && index < m_top + rows + 1; ++index) {
            const Node& node = m_nodes[index];
            const gfx::Rect<std::int32_t> row{m_bounds.x + 1, y, m_bounds.width - 1, ROW_HEIGHT};
            if (index == m_selected) {
                canvas.FillRect(row, m_focused ? palette.selection : palette.surface_hover);
            } else if (index == m_hover) {
                canvas.FillRect(row, palette.surface_hover.WithAlpha(140));
            }
            std::int32_t x = row.x + 6 + static_cast<std::int32_t>(node.depth) * INDENT;
            if (node.directory) {
                ui::icons::Draw(canvas, node.expanded ? ui::Glyph::Down : ui::Glyph::Right,
                                gfx::Rect<std::int32_t>{x, y + 5, 12, 12}, palette.text_dim);
            }
            x += 14;
            ui::icons::Draw(canvas, node.directory ? ui::Glyph::Folder : ui::Glyph::File,
                            gfx::Rect<std::int32_t>{x, y + 3, 16, 16}, node.directory ? palette.warning : palette.text_dim);
            x += 20;
            canvas.DrawTextClipped(gfx::Rect<std::int32_t>{x, y, row.x + row.width - x - 4, ROW_HEIGHT}, x,
                                   y + (ROW_HEIGHT - text_height) / 2, BaseName(node.path.View()), palette.text);
            y += ROW_HEIGHT;
        }
        if (m_nodes.IsEmpty()) {
            canvas.DrawText(m_bounds.x + 12, m_bounds.y + HEADER_HEIGHT + 8, "(vide)", palette.text_dim);
        }
        // Barre de defilement.
        if (m_nodes.GetSize() > rows) {
            const std::int32_t track = m_bounds.height - HEADER_HEIGHT - 4;
            const auto total = static_cast<std::int64_t>(m_nodes.GetSize());
            std::int32_t thumb = static_cast<std::int32_t>(track * static_cast<std::int64_t>(rows) / total);
            if (thumb < 20) thumb = 20;
            const std::int32_t position = static_cast<std::int32_t>(
                (track - thumb) * static_cast<std::int64_t>(m_top) / (total - static_cast<std::int64_t>(rows)));
            canvas.FillRect(gfx::Rect<std::int32_t>{m_bounds.x + m_bounds.width - 6,
                                                    m_bounds.y + HEADER_HEIGHT + 2 + position, 4, thumb},
                            palette.text_dim.WithAlpha(140));
        }
        canvas.PopClip();
    }

    bool FileTree::OnEvent(const ui::Event& event) {
        if (!m_visible || !m_enabled) return false;
        const auto rows = static_cast<std::size_t>(VisibleRows());
        switch (event.type) {
        case ui::EventType::Wheel: {
            if (!m_bounds.Contains(event.position)) return false;
            const std::size_t count = m_nodes.GetSize();
            if (event.wheel > 0) {
                const auto step = static_cast<std::size_t>(event.wheel) * 3;
                m_top = m_top > step ? m_top - step : 0;
            } else {
                m_top += static_cast<std::size_t>(-event.wheel) * 3;
                const std::size_t maximum = count > rows ? count - rows : 0;
                if (m_top > maximum) m_top = maximum;
            }
            return true;
        }
        case ui::EventType::MouseMove: {
            if (!m_bounds.Contains(event.position) || event.position.y < m_bounds.y + HEADER_HEIGHT) {
                if (m_hover != NONE) {
                    m_hover = NONE;
                    return false;
                }
                return false;
            }
            m_hover = m_top + static_cast<std::size_t>((event.position.y - m_bounds.y - HEADER_HEIGHT) / ROW_HEIGHT);
            return false;
        }
        case ui::EventType::MouseDown: {
            if ((event.buttons & ui::LEFT) == 0 || !m_bounds.Contains(event.position)) return false;
            SetFocus(true);
            if (event.position.y < m_bounds.y + HEADER_HEIGHT) return true;
            const std::size_t index =
                m_top + static_cast<std::size_t>((event.position.y - m_bounds.y - HEADER_HEIGHT) / ROW_HEIGHT);
            if (index >= m_nodes.GetSize()) return true;
            const auto now = static_cast<std::uint64_t>(aura::kernel::sys::UptimeMs().value);
            const bool twice = index == m_last_click_index && now - m_last_click_ms < DOUBLE_CLICK_MS;
            m_last_click_ms = now;
            m_last_click_index = index;
            m_selected = index;
            // Un clic deplie un repertoire ; un fichier s'ouvre d'un clic
            // (le double clic ne le rouvre pas).
            if (m_nodes[index].directory) {
                Toggle(index);
            } else if (!twice) {
                Activate(index);
            }
            return true;
        }
        case ui::EventType::KeyDown: {
            if (!m_focused || m_nodes.IsEmpty()) return false;
            if (m_selected >= m_nodes.GetSize()) {
                // Rien de selectionne : la premiere touche de navigation
                // choisit la premiere ligne.
                switch (static_cast<ui::Key>(event.key)) {
                case ui::Key::Up:
                case ui::Key::Down:
                case ui::Key::Home:
                case ui::Key::End:
                case ui::Key::Left:
                case ui::Key::Right:
                case ui::Key::Enter:
                case ui::Key::KP_Enter:
                    m_selected = 0;
                    EnsureVisible();
                    return true;
                default: return false;
                }
            }
            switch (static_cast<ui::Key>(event.key)) {
            case ui::Key::Up:
                if (m_selected > 0) --m_selected;
                EnsureVisible();
                return true;
            case ui::Key::Down:
                if (m_selected + 1 < m_nodes.GetSize()) ++m_selected;
                EnsureVisible();
                return true;
            case ui::Key::Home:
                m_selected = 0;
                EnsureVisible();
                return true;
            case ui::Key::End:
                m_selected = m_nodes.GetSize() - 1;
                EnsureVisible();
                return true;
            case ui::Key::Right:
                if (m_nodes[m_selected].directory && !m_nodes[m_selected].expanded) Toggle(m_selected);
                return true;
            case ui::Key::Left:
                if (m_nodes[m_selected].directory && m_nodes[m_selected].expanded) {
                    Toggle(m_selected);
                } else {
                    // Remonte au repertoire parent.
                    const std::uint16_t depth = m_nodes[m_selected].depth;
                    while (m_selected > 0 && m_nodes[m_selected].depth >= depth && depth > 0) --m_selected;
                    EnsureVisible();
                }
                return true;
            case ui::Key::Enter:
            case ui::Key::KP_Enter:
                Activate(m_selected);
                return true;
            default: return false;
            }
        }
        default: return false;
        }
    }

} /* namespace aura::editor */
