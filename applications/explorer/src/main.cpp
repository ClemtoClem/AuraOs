/**
 * @file main.cpp
 * @brief Explorateur de fichiers : navigation, operations et archives TAR.
 */

#include "app/widget_application.hpp"

#include "config/flat_json.hpp"
#include "config/settings.hpp"
#include "lib/text.hpp"
#include "sys/abi.hpp"

namespace {

    namespace app = aura::app;
    namespace config = aura::config;
    namespace gfx = aura::gfx;
    namespace ui = aura::ui;

    constexpr std::size_t MAX_ENTRIES = 96;
    constexpr std::size_t MAX_CANDIDATES = 8;
    constexpr std::size_t MAX_COPY = 60u * 1024u;
    constexpr std::int32_t HEADER = 28;
    constexpr std::size_t PLACE_COUNT = 4;
    constexpr const char* PLACES[PLACE_COUNT] = {"/", "/tmp", "/etc", "/dev"};
    constexpr const char* PLACE_NAMES[PLACE_COUNT] = {"Racine", "Temporaire", "Configuration", "Peripheriques"};

    struct Entry {
        char name[64]{};
        std::uint32_t kind = 0;
        std::uint64_t size = 0;
    };

    void AppendSize(aura::kernel::lib::BasicText<32>& text, std::uint64_t size) {
        if (size >= 1024u * 1024u) {
            text.AppendUnsigned(size / (1024u * 1024u));
            text.Append(" Mio");
        } else if (size >= 1024u) {
            text.AppendUnsigned(size / 1024u);
            text.Append(" Kio");
        } else {
            text.AppendUnsigned(size);
            text.Append(" o");
        }
    }

    class ExplorerApplication final : public app::WidgetApp<32 * 1024> {
    public:
        explicit ExplorerApplication(app::Context& context);

        bool OnEvent(const ui::Event& event) override;

    protected:
        void Build(ui::NodeBuilder& root) override;
        bool OnShortcut(const ui::Event& event) override;
        void DrawOverlay(gfx::Canvas& canvas) override;
        bool HandleOverlay(const ui::Event& event) override;

    private:
        struct PlaceBinding {
            ExplorerApplication* self = nullptr;
            std::size_t index = 0;
        };

        void Refresh();
        void Open(aura::kernel::lib::StringView path);
        void GoParent();
        static void OnPlace(void* context, ui::Widget&);
        static void OnWallpaper(void* context, ui::Widget&);
        [[nodiscard]] std::int32_t RowHeight() const { return Compact() ? 40 : 30; }
        [[nodiscard]] gfx::Rect<std::int32_t> ModalPanel() const;
        static void DrawBody(void* context, gfx::Canvas& canvas,
                             gfx::Rect<std::int32_t> bounds, const ui::Theme& theme);
        static bool HandleBody(void* context, const ui::Event& event);
        static void OnParent(void* context, ui::Widget&);
        static void OnOpen(void* context, ui::Widget&);
        static void OnNew(void* context, ui::Widget&);
        static void OnDelete(void* context, ui::Widget&);
        static void OnCopy(void* context, ui::Widget&);
        static void OnPaste(void* context, ui::Widget&);
        static void OnArchive(void* context, ui::Widget&);
        static void OnExtract(void* context, ui::Widget&);
        void OpenSelected();
        void CreateFolder();
        void DeleteSelected();
        void CopySelected();
        void Paste();
        void ArchiveSelected();
        void ExtractSelected();
        void Select(std::size_t index, bool double_click);
        void SetStatus(aura::kernel::lib::StringView text);
        [[nodiscard]] gfx::Rect<std::int32_t> ListArea() const;
        [[nodiscard]] std::int32_t VisibleRows() const;
        [[nodiscard]] std::uint64_t Now() const;
        void RefreshCandidates();
        void LaunchCandidate(std::size_t index);

        bool RemovePath(aura::kernel::lib::StringView path, std::size_t depth);
        bool CopyPath(aura::kernel::lib::StringView source, aura::kernel::lib::StringView destination,
                      std::size_t depth);
        bool CreateArchive(aura::kernel::lib::StringView source, aura::kernel::lib::StringView archive);
        bool ExtractArchive(aura::kernel::lib::StringView archive, aura::kernel::lib::StringView destination);
        bool WriteAt(aura::kernel::lib::StringView path, std::uint64_t offset,
                     const void* data, std::size_t size, bool create);

        aura::kernel::lib::BasicText<256> m_path{"/"};
        aura::kernel::lib::BasicText<256> m_status{};
        aura::kernel::lib::BasicText<256> m_clipboard{};
        Entry m_entries[MAX_ENTRIES]{};
        std::size_t m_count = 0;
        std::size_t m_selection = 0;
        std::size_t m_scroll = 0;
        std::uint64_t m_last_click = 0;
        std::size_t m_last_click_index = MAX_ENTRIES;
        const app::Descriptor* m_candidates[MAX_CANDIDATES]{};
        std::size_t m_candidate_count = 0;
        bool m_modal = false;
        char m_copy_buffer[MAX_COPY]{};
        PlaceBinding m_places[PLACE_COUNT]{};
        ui::Widget* m_status_widget = nullptr;
        gfx::Rect<std::int32_t> m_body_bounds{};
        gfx::Rect<std::int32_t> m_list_bounds{};
    };

    [[nodiscard]] bool IsDirectoryKind(std::uint32_t kind) {
        return kind == 1;
    }

    [[nodiscard]] aura::kernel::lib::StringView ExtensionOf(aura::kernel::lib::StringView path) {
        std::size_t dot = path.Size();
        for (std::size_t index = path.Size(); index != 0; --index) {
            if (path[index - 1] == '.') {
                dot = index - 1;
                break;
            }
        }
        return dot < path.Size() ? path.Sub(dot + 1, path.Size() - dot - 1)
                                 : aura::kernel::lib::StringView{};
    }

    [[nodiscard]] aura::kernel::lib::StringView BaseName(aura::kernel::lib::StringView path) {
        std::size_t slash = 0;
        for (std::size_t index = 0; index < path.Size(); ++index) {
            if (path[index] == '/') slash = index + 1;
        }
        return path.Sub(slash, path.Size() - slash);
    }

    template <std::size_t Capacity>
    void Join(aura::kernel::lib::StringView directory, aura::kernel::lib::StringView name,
              aura::kernel::lib::BasicText<Capacity>& output) {
        output.Assign(directory.Empty() ? aura::kernel::lib::StringView{"/"} : directory);
        if (output[output.Size() - 1] != '/') output.Append('/');
        output.Append(name);
    }

    [[nodiscard]] bool LessText(aura::kernel::lib::StringView left, aura::kernel::lib::StringView right) {
        const std::size_t limit = left.Size() < right.Size() ? left.Size()
                                                              : right.Size();
        for (std::size_t index = 0; index < limit; ++index) {
            if (left[index] != right[index]) return left[index] < right[index];
        }
        return left.Size() < right.Size();
    }

    [[nodiscard]] bool StatPath(aura::kernel::lib::StringView path, aura::kernel::sys::FileStat& stat) {
        return aura::kernel::sys::Invoke(
                   aura::kernel::sys::Number::FileStat,
                   aura::kernel::sys::Args::Of(
                       reinterpret_cast<std::uintptr_t>(path.Data()), path.Size(),
                       reinterpret_cast<std::uintptr_t>(&stat)))
            .IsOk();
    }

    [[nodiscard]] std::uint64_t ParseOctal(const char* text, std::size_t length) {
        std::uint64_t value = 0;
        for (std::size_t index = 0; index < length; ++index) {
            const char character = text[index];
            if (character < '0' || character > '7') break;
            value = value * 8 + static_cast<std::uint64_t>(character - '0');
        }
        return value;
    }

    void TarHeader(std::uint8_t* header, const char* name, std::uint64_t size,
                   char type) {
        for (std::size_t index = 0; index < 512; ++index) header[index] = 0;
        std::size_t index = 0;
        while (name[index] != '\0' && index < 100) {
            header[index] = static_cast<std::uint8_t>(name[index]);
            ++index;
        }
        const char* mode = "0000644";
        for (index = 0; index < 7; ++index) header[100 + index] = static_cast<std::uint8_t>(mode[index]);
        const char* uid = "0000000";
        for (index = 0; index < 7; ++index) header[108 + index] = static_cast<std::uint8_t>(uid[index]);
        for (index = 0; index < 7; ++index) header[116 + index] = static_cast<std::uint8_t>(uid[index]);
        char size_text[12] = "00000000000";
        std::uint64_t value = size;
        for (std::size_t digit = 0; digit < 11 && value != 0; ++digit) {
            size_text[10 - digit] = static_cast<char>('0' + value % 8);
            value /= 8;
        }
        for (index = 0; index < 12; ++index) header[124 + index] = static_cast<std::uint8_t>(size_text[index]);
        const char* mtime = "00000000000";
        for (index = 0; index < 11; ++index) header[136 + index] = static_cast<std::uint8_t>(mtime[index]);
        for (index = 0; index < 8; ++index) header[148 + index] = ' ';
        header[156] = static_cast<std::uint8_t>(type);
        const char* magic = "ustar";
        for (index = 0; index < 5; ++index) header[257 + index] = static_cast<std::uint8_t>(magic[index]);
        header[263] = '0';
        header[264] = '0';
        std::uint64_t checksum = 0;
        for (index = 0; index < 512; ++index) checksum += header[index];
        char sum[8] = "0000000";
        for (std::size_t digit = 0; digit < 7; ++digit) {
            sum[6 - digit] = static_cast<char>('0' + checksum % 8);
            checksum /= 8;
        }
        for (index = 0; index < 8; ++index) {
            header[148 + index] = static_cast<std::uint8_t>(index < 7 ? sum[index] : ' ');
        }
    }

} /* namespace */

ExplorerApplication::ExplorerApplication(app::Context& context) : WidgetApp(context) {
    const aura::kernel::lib::StringView argument = context.Argument();
    if (!argument.Empty()) {
        aura::kernel::sys::FileStat stat;
        if (StatPath(argument, stat) && IsDirectoryKind(stat.kind)) {
            m_path.Assign(argument);
        } else {
            m_path.Assign("/");
        }
    }
    Refresh();
}

std::uint64_t ExplorerApplication::Now() const {
    return static_cast<std::uint64_t>(aura::kernel::sys::UptimeMs().value);
}

void ExplorerApplication::Build(ui::NodeBuilder& root) {
    const bool image = m_selection < m_count &&
                       ExtensionOf(aura::kernel::lib::StringView{m_entries[m_selection].name}) ==
                           aura::kernel::lib::StringView{"bmp"};
    ui::NodeBuilder tools = Toolbar().Children({
        Tool(ui::Glyph::Up, "Parent", &ExplorerApplication::OnParent, this),
        Tool(ui::Glyph::Folder, "Ouvrir", &ExplorerApplication::OnOpen, this),
        Tool(ui::Glyph::Plus, "Dossier", &ExplorerApplication::OnNew, this),
        Tool(ui::Glyph::Copy, "Copier", &ExplorerApplication::OnCopy, this),
        Tool(ui::Glyph::Paste, "Coller", &ExplorerApplication::OnPaste, this),
        Tool(ui::Glyph::Archive, "Archiver", &ExplorerApplication::OnArchive, this),
        Tool(ui::Glyph::Down, "Extraire", &ExplorerApplication::OnExtract, this),
        Tool(ui::Glyph::Trash, "Supprimer", &ExplorerApplication::OnDelete, this),
    });
    if (image) tools.Add(Tool(ui::Glyph::Image, "Fond d'ecran", &ExplorerApplication::OnWallpaper, this));
    root.Add(tools);

    ui::NodeBuilder list = ui::factory::Canvas(&ExplorerApplication::DrawBody,
                                               &ExplorerApplication::HandleBody, this)
                               .Grow(1);
    if (Compact()) {
        root.Add(list);
    } else {
        ui::NodeBuilder sidebar = ui::Column().Gap(2).Padding(8).Width(190).Background(
            m_theme.palette.surface);
        sidebar.Add(Caption("Emplacements").Margin(6));
        for (std::size_t index = 0; index < PLACE_COUNT; ++index) {
            m_places[index] = PlaceBinding{this, index};
            ui::NodeBuilder place = ui::factory::Button(PLACE_NAMES[index],
                                                        &ExplorerApplication::OnPlace,
                                                        &m_places[index])
                                        .Icon(ui::Glyph::Folder);
            if (m_path.View() == aura::kernel::lib::StringView{PLACES[index]}) {
                place.Primary();
            } else {
                place.Flat();
            }
            sidebar.Add(place);
        }
        sidebar.Add(Fill());
        root.Add(ui::Row().Grow(1).Children({sidebar, list}));
    }
    root.Add(Caption(m_status.View()).Margin(6).Ref(m_status_widget));
}

void ExplorerApplication::OnPlace(void* context, ui::Widget&) {
    auto* binding = static_cast<PlaceBinding*>(context);
    binding->self->Open(aura::kernel::lib::StringView{PLACES[binding->index]});
    binding->self->RequestRebuild();
}

void ExplorerApplication::OnWallpaper(void* context, ui::Widget&) {
    auto* self = static_cast<ExplorerApplication*>(context);
    if (self->m_selection >= self->m_count) return;
    aura::kernel::lib::BasicText<256> full;
    Join(self->m_path.View(), aura::kernel::lib::StringView{self->m_entries[self->m_selection].name}, full);
    config::SystemSettings settings = config::Current();
    config::Assign(settings.wallpaper, full.View());
    (void)config::Apply(settings);
    self->SetStatus("fond d'ecran applique");
}

void ExplorerApplication::DrawBody(void* context, gfx::Canvas& canvas,
                                   gfx::Rect<std::int32_t> bounds, const ui::Theme& theme) {
    auto* self = static_cast<ExplorerApplication*>(context);
    self->m_body_bounds = bounds;
    canvas.FillRect(bounds, theme.palette.background);
    const bool wide = !self->Compact();
    const std::int32_t row_height = self->RowHeight();

    // Fil d'Ariane du dossier courant et nombre d'elements.
    const gfx::Rect<std::int32_t> pathbar{bounds.x + 8, bounds.y + 8, bounds.width - 16, 32};
    canvas.FillRoundedRect(pathbar, 8, theme.palette.surface);
    ui::icons::Draw(canvas, ui::Glyph::Folder, gfx::Rect<std::int32_t>{pathbar.x + 10, pathbar.y + 8, 16, 16},
                    gfx::Color::Rgb(0xFFC857));
    aura::kernel::lib::BasicText<48> count;
    count.AppendUnsigned(self->m_count);
    count.Append(" elements");
    const std::int32_t count_width = gfx::Canvas::TextWidth(count.View());
    canvas.DrawTextClipped(gfx::Rect<std::int32_t>{pathbar.x + 34, pathbar.y, pathbar.width - count_width - 60, 32},
                           pathbar.x + 34, pathbar.y + 8, self->m_path.View(), theme.palette.text);
    canvas.DrawText(pathbar.Right() - count_width - 12, pathbar.y + 8, count.View(),
                    theme.palette.text_dim);

    const gfx::Rect<std::int32_t> list{bounds.x + 8, pathbar.Bottom() + 8, bounds.width - 16,
                                       bounds.Bottom() - pathbar.Bottom() - 16};
    canvas.FillRoundedRect(list, 10, theme.palette.surface);
    std::int32_t top = list.y + 6;
    const std::int32_t size_x = list.Right() - 110;
    const std::int32_t type_x = list.Right() - 220;
    if (wide) {
        canvas.DrawText(list.x + 44, top + 6, "Nom", theme.palette.text_dim);
        canvas.DrawText(type_x, top + 6, "Type", theme.palette.text_dim);
        canvas.DrawText(size_x, top + 6, "Taille", theme.palette.text_dim);
        top += HEADER;
        canvas.FillRect(gfx::Rect<std::int32_t>{list.x + 8, top - 2, list.width - 16, 1}, theme.palette.border);
    }
    self->m_list_bounds = gfx::Rect<std::int32_t>{list.x + 4, top, list.width - 8, list.Bottom() - top - 4};

    if (self->m_count == 0) {
        const aura::kernel::lib::StringView empty = "Ce dossier est vide";
        canvas.DrawText(list.x + (list.width - gfx::Canvas::TextWidth(empty)) / 2, top + 30, empty,
                        theme.palette.text_dim);
    }
    const std::int32_t rows = self->VisibleRows();
    for (std::int32_t row = 0; row < rows; ++row) {
        const std::size_t index = self->m_scroll + static_cast<std::size_t>(row);
        if (index >= self->m_count) break;
        const Entry& entry = self->m_entries[index];
        const gfx::Rect<std::int32_t> line{self->m_list_bounds.x, self->m_list_bounds.y + row * row_height,
                                           self->m_list_bounds.width, row_height - 2};
        if (index == self->m_selection) {
            canvas.FillRoundedRect(line, 6, theme.palette.selection);
            canvas.FillRoundedRect(gfx::Rect<std::int32_t>{line.x, line.y + 6, 3, line.height - 12}, 1,
                                   theme.palette.accent);
        }
        const bool directory = IsDirectoryKind(entry.kind);
        const aura::kernel::lib::StringView name{entry.name};
        const aura::kernel::lib::StringView extension = ExtensionOf(name);
        const std::int32_t icon = wide ? 18 : 24;
        const gfx::Color tint = directory                       ? gfx::Color::Rgb(0xFFC857)
            : extension == aura::kernel::lib::StringView{"bmp"} ? gfx::Color::Rgb(0xC98BFF)
            : extension == aura::kernel::lib::StringView{"tar"} ? gfx::Color::Rgb(0xFF9E6B)
            : theme.palette.text_dim;
        ui::icons::Draw(canvas,
            directory ? ui::Glyph::Folder
                : (extension == aura::kernel::lib::StringView{"bmp"} ? ui::Glyph::Image
                : extension == aura::kernel::lib::StringView{"wav"}  ? ui::Glyph::Music
                : extension == aura::kernel::lib::StringView{"tar"}  ? ui::Glyph::Archive
                : ui::Glyph::File),
            gfx::Rect<std::int32_t>{line.x + 12, line.y + (line.height - icon) / 2, icon, icon},
            tint);
        const std::int32_t text_y = line.y + (line.height - 16) / 2;
        const std::int32_t name_right = wide ? type_x - 12 : line.Right() - 90;
        canvas.DrawTextClipped(gfx::Rect<std::int32_t>{line.x + 44, line.y, name_right - line.x - 44, line.height},
                               line.x + 44, text_y, name, theme.palette.text);
        if (wide) {
            aura::kernel::lib::BasicText<32> type;
            if (directory) {
                type.Append("Dossier");
            } else if (extension.Empty()) {
                type.Append("Fichier");
            } else {
                type.Append("Fichier ");
                type.Append(extension);
            }
            canvas.DrawTextClipped(gfx::Rect<std::int32_t>{type_x, line.y, size_x - type_x - 8, line.height},
                                   type_x, text_y, type.View(), theme.palette.text_dim);
        }
        if (!directory) {
            aura::kernel::lib::BasicText<32> size;
            AppendSize(size, entry.size);
            const std::int32_t x = wide ? size_x : line.Right() - 10 - gfx::Canvas::TextWidth(size.View());
            canvas.DrawText(x, text_y, size.View(), theme.palette.text_dim);
        }
    }
}

bool ExplorerApplication::HandleBody(void* context, const ui::Event& event) {
    auto* application = static_cast<ExplorerApplication*>(context);
    if (!application->m_list_bounds.Contains(event.position)) return false;
    if (event.type == ui::EventType::MouseDown) {
        const std::size_t row = static_cast<std::size_t>(
            (event.position.y - application->m_list_bounds.y) / application->RowHeight());
        const std::size_t index = application->m_scroll + row;
        if (index < application->m_count) application->Select(index, false);
        return true;
    }
    return false;
}

void ExplorerApplication::OnParent(void* context, ui::Widget&) {
    static_cast<ExplorerApplication*>(context)->GoParent();
}

void ExplorerApplication::OnOpen(void* context, ui::Widget&) {
    auto* application = static_cast<ExplorerApplication*>(context);
    application->OpenSelected();
    application->Damage();
}

void ExplorerApplication::OnNew(void* context, ui::Widget&) {
    static_cast<ExplorerApplication*>(context)->CreateFolder();
}

void ExplorerApplication::OnDelete(void* context, ui::Widget&) {
    static_cast<ExplorerApplication*>(context)->DeleteSelected();
}

void ExplorerApplication::OnCopy(void* context, ui::Widget&) {
    static_cast<ExplorerApplication*>(context)->CopySelected();
}

void ExplorerApplication::OnPaste(void* context, ui::Widget&) {
    static_cast<ExplorerApplication*>(context)->Paste();
}

void ExplorerApplication::OnArchive(void* context, ui::Widget&) {
    static_cast<ExplorerApplication*>(context)->ArchiveSelected();
}

void ExplorerApplication::OnExtract(void* context, ui::Widget&) {
    static_cast<ExplorerApplication*>(context)->ExtractSelected();
}

void ExplorerApplication::SetStatus(aura::kernel::lib::StringView text) {
    m_status.Assign(text);
    SetLabel(m_status_widget, m_status.View());
    Damage();
}

gfx::Rect<std::int32_t> ExplorerApplication::ListArea() const {
    return m_list_bounds;
}

std::int32_t ExplorerApplication::VisibleRows() const {
    const std::int32_t rows = ListArea().height / RowHeight();
    return rows > 0 ? rows : 1;
}

void ExplorerApplication::Refresh() {
    m_count = 0;
    const aura::kernel::lib::StringView path = m_path.View();
    for (std::size_t index = 0; index < MAX_ENTRIES; ++index) {
        aura::kernel::sys::DirectoryRecord record;
        const auto listed = aura::kernel::sys::Invoke(
            aura::kernel::sys::Number::DirectoryList,
            aura::kernel::sys::Args::Of(
                reinterpret_cast<std::uintptr_t>(path.Data()), path.Size(), index,
                reinterpret_cast<std::uintptr_t>(&record)));
        if (!listed.IsOk() || listed.value == 0) break;
        const aura::kernel::lib::StringView name{record.name};
        if (name == aura::kernel::lib::StringView{"."} || name == aura::kernel::lib::StringView{".."}) {
            continue;
        }
        Entry& entry = m_entries[m_count];
        entry.kind = record.kind;
        entry.size = 0;
        std::size_t length = name.Size() < sizeof(entry.name) - 1 ? name.Size()
                                                                  : sizeof(entry.name) - 1;
        for (std::size_t part = 0; part < length; ++part) entry.name[part] = name[part];
        entry.name[length] = '\0';
        if (!IsDirectoryKind(record.kind)) {
            aura::kernel::lib::BasicText<256> full;
            Join(path, name, full);
            aura::kernel::sys::FileStat stat;
            if (StatPath(full.View(), stat)) entry.size = stat.size;
        }
        ++m_count;
    }
    // Repertoires d'abord, puis ordre alphabetique simple.
    for (std::size_t index = 0; index < m_count; ++index) {
        for (std::size_t other = index + 1; other < m_count; ++other) {
            const bool dir_a = IsDirectoryKind(m_entries[index].kind);
            const bool dir_b = IsDirectoryKind(m_entries[other].kind);
            bool swap = false;
            if (dir_a != dir_b) {
                swap = dir_b;
            } else {
                const aura::kernel::lib::StringView a{m_entries[index].name};
                const aura::kernel::lib::StringView b{m_entries[other].name};
                swap = LessText(b, a);
            }
            if (swap) {
                const Entry temporary = m_entries[index];
                m_entries[index] = m_entries[other];
                m_entries[other] = temporary;
            }
        }
    }
    if (m_selection >= m_count) m_selection = m_count == 0 ? 0 : m_count - 1;
    if (m_scroll > m_selection) m_scroll = m_selection;
    if (m_selection >= m_scroll + static_cast<std::size_t>(VisibleRows())) {
        m_scroll = m_selection - static_cast<std::size_t>(VisibleRows()) + 1;
    }
    m_modal = false;
    RequestRebuild();
}

void ExplorerApplication::Open(aura::kernel::lib::StringView path) {
    aura::kernel::sys::FileStat stat;
    if (!StatPath(path, stat)) {
        SetStatus("chemin introuvable");
        return;
    }
    if (IsDirectoryKind(stat.kind)) {
        m_path.Assign(path);
        m_selection = 0;
        m_scroll = 0;
        Refresh();
        return;
    }
    RefreshCandidates();
    if (m_candidate_count == 0) {
        SetStatus("aucune application associee");
        return;
    }
    if (m_candidate_count == 1) {
        LaunchCandidate(0);
        return;
    }
    m_modal = true;
}

void ExplorerApplication::GoParent() {
    const aura::kernel::lib::StringView path = m_path.View();
    if (path == aura::kernel::lib::StringView{"/"} || path.Empty()) return;
    std::size_t slash = path.Size();
    while (slash > 0 && path[slash - 1] != '/') --slash;
    if (slash == 0) {
        m_path.Assign("/");
    } else {
        m_path.Assign(path.Sub(0, slash - 1));
        if (m_path.Empty()) m_path.Assign("/");
    }
    m_selection = 0;
    m_scroll = 0;
    Refresh();
}

void ExplorerApplication::RefreshCandidates() {
    m_candidate_count = 0;
    if (m_selection >= m_count) return;
    aura::kernel::lib::BasicText<256> full;
    Join(m_path.View(), aura::kernel::lib::StringView{m_entries[m_selection].name}, full);
    const aura::kernel::lib::StringView extension = ExtensionOf(full.View());
    for (std::size_t index = 0; index < app::Count(); ++index) {
        const app::Descriptor* descriptor = app::At(index);
        if (descriptor == nullptr) continue;
        if (config::ListContains(aura::kernel::lib::StringView{descriptor->extensions}, extension)) {
            m_candidates[m_candidate_count++] = descriptor;
            if (m_candidate_count >= MAX_CANDIDATES) break;
        }
    }
}

void ExplorerApplication::LaunchCandidate(std::size_t index) {
    if (index >= m_candidate_count) return;
    aura::kernel::lib::BasicText<256> full;
    Join(m_path.View(), aura::kernel::lib::StringView{m_entries[m_selection].name}, full);
    aura::kernel::proc::Pid pid{};
    aura::kernel::lib::Text error;
    if (app::Launch(aura::kernel::lib::StringView{m_candidates[index]->id}, full.View(), pid,
                    error)) {
        SetStatus("application lancee");
        m_modal = false;
    } else {
        SetStatus(error.View());
    }
}

void ExplorerApplication::OpenSelected() {
    if (m_selection >= m_count) return;
    aura::kernel::lib::BasicText<256> full;
    Join(m_path.View(), aura::kernel::lib::StringView{m_entries[m_selection].name}, full);
    if (IsDirectoryKind(m_entries[m_selection].kind)) {
        Open(full.View());
        return;
    }
    const aura::kernel::lib::StringView extension = ExtensionOf(full.View());
    if (extension == aura::kernel::lib::StringView{"tar"}) {
        if (ExtractArchive(full.View(), m_path.View())) {
            SetStatus("archive extraite");
        } else {
            SetStatus("extraction impossible");
        }
        Refresh();
        return;
    }
    Open(full.View());
}

void ExplorerApplication::CreateFolder() {
    for (std::size_t attempt = 0; attempt < 64; ++attempt) {
        aura::kernel::lib::BasicText<64> name;
        name.Append("nouveau");
        if (attempt != 0) {
            name.Append('-');
            name.AppendUnsigned(attempt);
        }
        aura::kernel::lib::BasicText<256> full;
        Join(m_path.View(), name.View(), full);
        aura::kernel::sys::FileStat stat;
        if (StatPath(full.View(), stat)) continue;
        const auto created = aura::kernel::sys::Invoke(
            aura::kernel::sys::Number::DirectoryCreate,
            aura::kernel::sys::Args::Of(
                reinterpret_cast<std::uintptr_t>(full.View().Data()),
                full.View().Size()));
        if (!created.IsOk()) {
            SetStatus("creation impossible");
            return;
        }
        SetStatus("dossier cree");
        Refresh();
        return;
    }
    SetStatus("nom de dossier epuise");
}

void ExplorerApplication::DeleteSelected() {
    if (m_selection >= m_count) return;
    aura::kernel::lib::BasicText<256> full;
    Join(m_path.View(), aura::kernel::lib::StringView{m_entries[m_selection].name}, full);
    if (RemovePath(full.View(), 0)) {
        SetStatus("element supprime");
    } else {
        SetStatus("suppression impossible");
    }
    Refresh();
}

void ExplorerApplication::CopySelected() {
    if (m_selection >= m_count) return;
    aura::kernel::lib::BasicText<256> full;
    Join(m_path.View(), aura::kernel::lib::StringView{m_entries[m_selection].name}, full);
    m_clipboard.Assign(full.View());
    SetStatus("copie memorisee");
}

void ExplorerApplication::Paste() {
    if (m_clipboard.Empty()) {
        SetStatus("presse-papiers vide");
        return;
    }
    aura::kernel::lib::BasicText<64> name;
    name.Assign(BaseName(m_clipboard.View()));
    name.Append("-copie");
    aura::kernel::lib::BasicText<256> destination;
    Join(m_path.View(), name.View(), destination);
    if (CopyPath(m_clipboard.View(), destination.View(), 0)) {
        SetStatus("copie terminee");
    } else {
        SetStatus("copie impossible");
    }
    Refresh();
}

void ExplorerApplication::ArchiveSelected() {
    if (m_selection >= m_count) return;
    aura::kernel::lib::BasicText<64> name;
    name.Assign(m_entries[m_selection].name);
    name.Append(".tar");
    aura::kernel::lib::BasicText<256> archive;
    Join(m_path.View(), name.View(), archive);
    aura::kernel::lib::BasicText<256> source;
    Join(m_path.View(), aura::kernel::lib::StringView{m_entries[m_selection].name}, source);
    if (CreateArchive(source.View(), archive.View())) {
        SetStatus("archive creee");
    } else {
        SetStatus("archivage impossible");
    }
    Refresh();
}

void ExplorerApplication::ExtractSelected() {
    if (m_selection >= m_count) return;
    aura::kernel::lib::BasicText<256> full;
    Join(m_path.View(), aura::kernel::lib::StringView{m_entries[m_selection].name}, full);
    if (ExtensionOf(full.View()) != aura::kernel::lib::StringView{"tar"}) {
        SetStatus("selectionnez une archive .tar");
        return;
    }
    if (ExtractArchive(full.View(), m_path.View())) {
        SetStatus("archive extraite");
    } else {
        SetStatus("extraction impossible");
    }
    Refresh();
}

void ExplorerApplication::Select(std::size_t index, bool double_click) {
    if (index >= m_count) return;
    const std::uint64_t now = Now();
    const bool same = m_last_click_index == index && now - m_last_click < 450;
    m_selection = index;
    m_last_click_index = index;
    m_last_click = now;
    if (double_click || same) {
        OpenSelected();
    } else {
        RequestRebuild();
    }
}

// ============================================================================
// OPERATIONS FICHIER
// ============================================================================

bool ExplorerApplication::WriteAt(aura::kernel::lib::StringView path, std::uint64_t offset,
                                  const void* data, std::size_t size, bool create) {
    return aura::kernel::sys::Invoke(
               aura::kernel::sys::Number::FileWrite,
               aura::kernel::sys::Args::Of(
                   reinterpret_cast<std::uintptr_t>(path.Data()), path.Size(),
                   offset, reinterpret_cast<std::uintptr_t>(data), size,
                   create ? 1 : 0))
        .IsOk();
}

bool ExplorerApplication::RemovePath(aura::kernel::lib::StringView path, std::size_t depth) {
    if (depth > 16) return false;
    aura::kernel::sys::FileStat stat;
    if (!StatPath(path, stat)) return false;
    if (IsDirectoryKind(stat.kind)) {
        for (std::size_t index = 0; index < MAX_ENTRIES; ++index) {
            aura::kernel::sys::DirectoryRecord record;
            const auto listed = aura::kernel::sys::Invoke(
                aura::kernel::sys::Number::DirectoryList,
                aura::kernel::sys::Args::Of(
                    reinterpret_cast<std::uintptr_t>(path.Data()), path.Size(), index,
                    reinterpret_cast<std::uintptr_t>(&record)));
            if (!listed.IsOk() || listed.value == 0) break;
            const aura::kernel::lib::StringView name{record.name};
            if (name == aura::kernel::lib::StringView{"."} || name == aura::kernel::lib::StringView{".."}) {
                continue;
            }
            aura::kernel::lib::BasicText<256> child;
            Join(path, name, child);
            if (!RemovePath(child.View(), depth + 1)) return false;
        }
    }
    return aura::kernel::sys::Invoke(
               aura::kernel::sys::Number::FileRemove,
               aura::kernel::sys::Args::Of(
                   reinterpret_cast<std::uintptr_t>(path.Data()), path.Size()))
        .IsOk();
}

bool ExplorerApplication::CopyPath(aura::kernel::lib::StringView source,
                                   aura::kernel::lib::StringView destination,
                                   std::size_t depth) {
    if (depth > 16) return false;
    aura::kernel::sys::FileStat stat;
    if (!StatPath(source, stat)) return false;
    if (IsDirectoryKind(stat.kind)) {
        const auto created = aura::kernel::sys::Invoke(
            aura::kernel::sys::Number::DirectoryCreate,
            aura::kernel::sys::Args::Of(
                reinterpret_cast<std::uintptr_t>(destination.Data()),
                destination.Size()));
        if (!created.IsOk()) return false;
        for (std::size_t index = 0; index < MAX_ENTRIES; ++index) {
            aura::kernel::sys::DirectoryRecord record;
            const auto listed = aura::kernel::sys::Invoke(
                aura::kernel::sys::Number::DirectoryList,
                aura::kernel::sys::Args::Of(
                    reinterpret_cast<std::uintptr_t>(source.Data()), source.Size(),
                    index, reinterpret_cast<std::uintptr_t>(&record)));
            if (!listed.IsOk() || listed.value == 0) break;
            const aura::kernel::lib::StringView name{record.name};
            if (name == aura::kernel::lib::StringView{"."} || name == aura::kernel::lib::StringView{".."}) {
                continue;
            }
            aura::kernel::lib::BasicText<256> child_source;
            aura::kernel::lib::BasicText<256> child_destination;
            Join(source, name, child_source);
            Join(destination, name, child_destination);
            if (!CopyPath(child_source.View(), child_destination.View(), depth + 1)) {
                return false;
            }
        }
        return true;
    }

    const auto removed = aura::kernel::sys::Invoke(
        aura::kernel::sys::Number::FileRemove,
        aura::kernel::sys::Args::Of(
            reinterpret_cast<std::uintptr_t>(destination.Data()),
            destination.Size()));
    (void)removed;
    std::uint64_t offset = 0;
    while (offset < stat.size) {
        const std::uint64_t remaining = stat.size - offset;
        const std::uint64_t chunk = remaining < MAX_COPY ? remaining : MAX_COPY;
        const auto read = aura::kernel::sys::Invoke(
            aura::kernel::sys::Number::FileRead,
            aura::kernel::sys::Args::Of(
                reinterpret_cast<std::uintptr_t>(source.Data()), source.Size(),
                offset, reinterpret_cast<std::uintptr_t>(m_copy_buffer), chunk));
        if (!read.IsOk() || read.value == 0) return false;
        if (!WriteAt(destination, offset, m_copy_buffer,
                     static_cast<std::size_t>(read.value), offset == 0)) {
            return false;
        }
        offset += static_cast<std::uint64_t>(read.value);
    }
    if (stat.size == 0) {
        return WriteAt(destination, 0, m_copy_buffer, 0, true);
    }
    return true;
}

bool ExplorerApplication::CreateArchive(aura::kernel::lib::StringView source,
                                        aura::kernel::lib::StringView archive) {
    (void)aura::kernel::sys::Invoke(
        aura::kernel::sys::Number::FileRemove,
        aura::kernel::sys::Args::Of(
            reinterpret_cast<std::uintptr_t>(archive.Data()), archive.Size()));
    std::uint64_t offset = 0;
    std::uint8_t header[512];
    bool ok = true;

    // Parcours iteratif simple : une pile de chemins et de noms relatifs.
    struct Item {
        aura::kernel::lib::BasicText<256> path;
        aura::kernel::lib::BasicText<128> name;
    };
    Item stack[64]{};
    std::size_t depth = 0;
    stack[depth].path.Assign(source);
    stack[depth].name.Assign(BaseName(source));
    ++depth;
    while (depth != 0 && ok) {
        --depth;
        const Item item = stack[depth];
        aura::kernel::sys::FileStat stat;
        if (!StatPath(item.path.View(), stat)) continue;
        if (IsDirectoryKind(stat.kind)) {
            aura::kernel::lib::BasicText<128> directory_name;
            directory_name.Assign(item.name.View());
            directory_name.Append('/');
            TarHeader(header, directory_name.CStr(), 0, '5');
            if (!WriteAt(archive, offset, header, 512, offset == 0)) {
                ok = false;
                break;
            }
            offset += 512;
            for (std::size_t index = 0; index < MAX_ENTRIES; ++index) {
                aura::kernel::sys::DirectoryRecord record;
                const auto listed = aura::kernel::sys::Invoke(
                    aura::kernel::sys::Number::DirectoryList,
                    aura::kernel::sys::Args::Of(
                        reinterpret_cast<std::uintptr_t>(item.path.View().Data()),
                        item.path.View().Size(), index,
                        reinterpret_cast<std::uintptr_t>(&record)));
                if (!listed.IsOk() || listed.value == 0) break;
                const aura::kernel::lib::StringView name{record.name};
                if (name == aura::kernel::lib::StringView{"."} || name == aura::kernel::lib::StringView{".."}) {
                    continue;
                }
                if (depth >= 64) break;
                Join(item.path.View(), name, stack[depth].path);
                stack[depth].name.Assign(item.name.View());
                stack[depth].name.Append('/');
                stack[depth].name.Append(name);
                ++depth;
            }
        } else {
            TarHeader(header, item.name.CStr(), stat.size, '0');
            if (!WriteAt(archive, offset, header, 512, offset == 0)) {
                ok = false;
                break;
            }
            offset += 512;
            std::uint64_t file_offset = 0;
            while (file_offset < stat.size) {
                const std::uint64_t remaining = stat.size - file_offset;
                const std::uint64_t chunk =
                    remaining < MAX_COPY ? remaining : MAX_COPY;
                const auto read = aura::kernel::sys::Invoke(
                    aura::kernel::sys::Number::FileRead,
                    aura::kernel::sys::Args::Of(
                        reinterpret_cast<std::uintptr_t>(item.path.View().Data()),
                        item.path.View().Size(), file_offset,
                        reinterpret_cast<std::uintptr_t>(m_copy_buffer), chunk));
                if (!read.IsOk() || read.value == 0) {
                    ok = false;
                    break;
                }
                if (!WriteAt(archive, offset, m_copy_buffer,
                             static_cast<std::size_t>(read.value), false)) {
                    ok = false;
                    break;
                }
                offset += static_cast<std::uint64_t>(read.value);
                file_offset += static_cast<std::uint64_t>(read.value);
            }
            if (!ok) break;
            const std::uint64_t padding = (512 - (stat.size % 512)) % 512;
            if (padding != 0) {
                for (std::size_t index = 0; index < 512; ++index) header[index] = 0;
                if (!WriteAt(archive, offset, header, static_cast<std::size_t>(padding),
                             false)) {
                    ok = false;
                    break;
                }
                offset += padding;
            }
        }
    }
    if (ok) {
        for (std::size_t index = 0; index < 1024; ++index) header[index % 512] = 0;
        ok = WriteAt(archive, offset, header, 512, false) &&
             WriteAt(archive, offset + 512, header, 512, false);
    }
    return ok;
}

bool ExplorerApplication::ExtractArchive(aura::kernel::lib::StringView archive,
                                         aura::kernel::lib::StringView destination) {
    std::uint64_t offset = 0;
    std::uint8_t header[512];
    for (;;) {
        const auto read = aura::kernel::sys::Invoke(
            aura::kernel::sys::Number::FileRead,
            aura::kernel::sys::Args::Of(
                reinterpret_cast<std::uintptr_t>(archive.Data()), archive.Size(),
                offset, reinterpret_cast<std::uintptr_t>(header), 512));
        if (!read.IsOk() || read.value < 512) return false;
        bool empty = true;
        for (std::size_t index = 0; index < 512; ++index) {
            if (header[index] != 0) {
                empty = false;
                break;
            }
        }
        if (empty) return true;
        char name[101]{};
        for (std::size_t index = 0; index < 100; ++index) name[index] = static_cast<char>(header[index]);
        if (name[0] == '/' || aura::kernel::lib::StringView{name}.StartsWith(aura::kernel::lib::StringView{"../"})) {
            return false;
        }
        const std::uint64_t size = ParseOctal(reinterpret_cast<const char*>(header + 124), 11);
        const char type = static_cast<char>(header[156]);
        aura::kernel::lib::BasicText<320> target;
        Join(destination, aura::kernel::lib::StringView{name}, target);
        offset += 512;
        if (type == '5') {
            if (!target.Empty() && target[target.Size() - 1] == '/') {
                target.Truncate(target.Size() - 1);
            }
            (void)aura::kernel::sys::Invoke(
                aura::kernel::sys::Number::DirectoryCreate,
                aura::kernel::sys::Args::Of(
                    reinterpret_cast<std::uintptr_t>(target.View().Data()),
                    target.View().Size()));
        } else {
            const std::size_t slash = [&] {
                for (std::size_t index = target.Size(); index != 0; --index) {
                    if (target[index - 1] == '/') return index - 1;
                }
                return target.Size();
            }();
            if (slash != target.Size() && slash > 0) {
                aura::kernel::lib::BasicText<320> parent;
                parent.Assign(target.View().Sub(0, slash));
                (void)aura::kernel::sys::Invoke(
                    aura::kernel::sys::Number::DirectoryCreate,
                    aura::kernel::sys::Args::Of(
                        reinterpret_cast<std::uintptr_t>(parent.CStr()),
                        parent.Size()));
            }
            (void)aura::kernel::sys::Invoke(
                aura::kernel::sys::Number::FileRemove,
                aura::kernel::sys::Args::Of(
                    reinterpret_cast<std::uintptr_t>(target.CStr()),
                    target.Size()));
            std::uint64_t written = 0;
            while (written < size) {
                const std::uint64_t chunk =
                    (size - written) < MAX_COPY ? (size - written) : MAX_COPY;
                const auto data = aura::kernel::sys::Invoke(
                    aura::kernel::sys::Number::FileRead,
                    aura::kernel::sys::Args::Of(
                        reinterpret_cast<std::uintptr_t>(archive.Data()),
                        archive.Size(), offset,
                        reinterpret_cast<std::uintptr_t>(m_copy_buffer), chunk));
                if (!data.IsOk() || data.value == 0) return false;
                if (!WriteAt(target.View(), written, m_copy_buffer,
                             static_cast<std::size_t>(data.value),
                             written == 0)) {
                    return false;
                }
                offset += static_cast<std::uint64_t>(data.value);
                written += static_cast<std::uint64_t>(data.value);
            }
        }
        const std::uint64_t padding = (512 - (size % 512)) % 512;
        offset += padding;
    }
}

// ============================================================================
// RENDU ET EVENEMENTS
// ============================================================================

gfx::Rect<std::int32_t> ExplorerApplication::ModalPanel() const {
    const std::int32_t width = m_context.Width() < 380 ? m_context.Width() - 20 : 360;
    const auto height = static_cast<std::int32_t>(m_candidate_count) * 40 + 60;
    return gfx::Rect<std::int32_t>{(m_context.Width() - width) / 2, (m_context.Height() - height) / 2,
                                   width, height};
}

void ExplorerApplication::DrawOverlay(gfx::Canvas& canvas) {
    if (!m_modal) return;
    canvas.FillRect(gfx::Rect<std::int32_t>{0, 0, canvas.Width(), canvas.Height()},
                    gfx::Color::Rgba(0, 0, 0, 110));
    const gfx::Rect<std::int32_t> panel = ModalPanel();
    canvas.DrawShadow(panel, 12, 20, 6, gfx::Color::Rgba(0, 0, 0, 140));
    canvas.FillRoundedRect(panel, 12, m_theme.palette.surface);
    canvas.DrawRoundedRect(panel, 12, m_theme.palette.border);
    canvas.DrawText(panel.x + 18, panel.y + 16, "Ouvrir avec", m_theme.palette.text);
    canvas.DrawText(panel.x + 19, panel.y + 16, "Ouvrir avec", m_theme.palette.text);
    for (std::size_t index = 0; index < m_candidate_count; ++index) {
        const gfx::Rect<std::int32_t> row{panel.x + 12, panel.y + 46 + static_cast<std::int32_t>(index) * 40,
                                          panel.width - 24, 36};
        canvas.FillRoundedRect(row, 8, m_theme.palette.surface_alt);
        ui::icons::DrawApp(canvas, gfx::Rect<std::int32_t>{row.x + 8, row.y + 6, 24, 24},
                           aura::kernel::lib::StringView{m_candidates[index]->id}, m_theme);
        canvas.DrawText(row.x + 42, row.y + 10, m_candidates[index]->name, m_theme.palette.text);
    }
}

bool ExplorerApplication::HandleOverlay(const ui::Event& event) {
    if (!m_modal) return false;
    if (event.type == ui::EventType::KeyDown &&
        event.key == static_cast<std::uint32_t>(ui::Key::Escape)) {
        m_modal = false;
        return true;
    }
    if (event.type != ui::EventType::MouseDown) return true;
    const gfx::Rect<std::int32_t> panel = ModalPanel();
    if (!panel.Contains(event.position)) {
        m_modal = false;
        return true;
    }
    for (std::size_t index = 0; index < m_candidate_count; ++index) {
        const gfx::Rect<std::int32_t> row{panel.x + 12, panel.y + 46 + static_cast<std::int32_t>(index) * 40,
                                          panel.width - 24, 36};
        if (row.Contains(event.position)) {
            LaunchCandidate(index);
            return true;
        }
    }
    return true;
}

bool ExplorerApplication::OnEvent(const ui::Event& event) {
    if (event.type == ui::EventType::Wheel && m_count != 0 && !m_modal) {
        if (event.wheel > 0 && m_scroll > 0) {
            --m_scroll;
        } else if (event.wheel < 0 &&
                   m_scroll + static_cast<std::size_t>(VisibleRows()) < m_count) {
            ++m_scroll;
        }
        return true;
    }
    return WidgetApplication::OnEvent(event);
}

bool ExplorerApplication::OnShortcut(const ui::Event& event) {
    switch (static_cast<ui::Key>(event.key)) {
    case ui::Key::Up:
        if (m_selection > 0) {
            --m_selection;
            if (m_selection < m_scroll) m_scroll = m_selection;
            RequestRebuild();
        }
        return true;
    case ui::Key::Down:
        if (m_selection + 1 < m_count) {
            ++m_selection;
            if (m_selection >= m_scroll + static_cast<std::size_t>(VisibleRows())) ++m_scroll;
            RequestRebuild();
        }
        return true;
    case ui::Key::Enter:
        OpenSelected();
        return true;
    case ui::Key::Delete:
        DeleteSelected();
        return true;
    case ui::Key::Backspace:
        GoParent();
        return true;
    default:
        if (event.control && event.key == static_cast<std::uint32_t>('c')) {
            CopySelected();
            return true;
        }
        if (event.control && event.key == static_cast<std::uint32_t>('v')) {
            Paste();
            return true;
        }
        return false;
    }
}

AURA_APPLICATION(explorer, "Explorateur", "Fichiers, dossiers et archives TAR", "",
                 ExplorerApplication);
