/**
 * @file main.cpp
 * @brief Explorateur de fichiers : navigation, operations et archives TAR.
 */

#include "app/application.hpp"

#include <new>

#include "config/flat_json.hpp"
#include "config/settings.hpp"
#include "core/text.hpp"
#include "sys/abi.hpp"
#include "ui/theme.hpp"

namespace {

    namespace app = aura::app;
    namespace config = aura::config;
    namespace core = aura::core;
    namespace gfx = aura::gfx;
    namespace kernel = ::kernel;
    namespace ui = aura::ui;

    constexpr std::size_t MAX_ENTRIES = 96;
    constexpr std::size_t MAX_CANDIDATES = 8;
    constexpr std::size_t MAX_COPY = 60u * 1024u;
    constexpr std::int32_t TOOLBAR = 36;
    constexpr std::int32_t PATHBAR = 26;
    constexpr std::int32_t ROW_HEIGHT = 20;
    constexpr std::int32_t STATUS = 22;
    constexpr std::int32_t BUTTON_WIDTH = 80;

    struct Entry {
        char name[64]{};
        std::uint32_t kind = 0;
        std::uint64_t size = 0;
    };

    class ExplorerApplication final : public app::Application {
    public:
        explicit ExplorerApplication(app::Context& context);
        ~ExplorerApplication() override = default;

        void Draw(gfx::Canvas& canvas) override;
        bool OnEvent(const ui::Event& event) override;
        void OnMessage(const kernel::proc::Message& message) override;
        void OnTick(std::uint64_t uptime_ms) override;

    private:
        void Refresh();
        void Open(core::StringView path);
        void GoParent();
        void OpenSelected();
        void CreateFolder();
        void DeleteSelected();
        void CopySelected();
        void Paste();
        void ArchiveSelected();
        void ExtractSelected();
        void Select(std::size_t index, bool double_click);
        void SetStatus(core::StringView text);
        [[nodiscard]] gfx::Rect<std::int32_t> Button(std::size_t index) const;
        [[nodiscard]] gfx::Rect<std::int32_t> ListArea() const;
        [[nodiscard]] std::int32_t VisibleRows() const;
        [[nodiscard]] std::uint64_t Now() const;
        void RefreshCandidates();
        void LaunchCandidate(std::size_t index);

        bool RemovePath(core::StringView path, std::size_t depth);
        bool CopyPath(core::StringView source, core::StringView destination,
                      std::size_t depth);
        bool CreateArchive(core::StringView source, core::StringView archive);
        bool ExtractArchive(core::StringView archive, core::StringView destination);
        bool WriteAt(core::StringView path, std::uint64_t offset,
                     const void* data, std::size_t size, bool create);

        app::Context& m_context;
        core::BasicText<256> m_path{"/"};
        core::BasicText<256> m_status{};
        core::BasicText<256> m_clipboard{};
        Entry m_entries[MAX_ENTRIES]{};
        std::size_t m_count = 0;
        std::size_t m_selection = 0;
        std::size_t m_scroll = 0;
        std::uint64_t m_last_click = 0;
        std::size_t m_last_click_index = MAX_ENTRIES;
        const app::Descriptor* m_candidates[MAX_CANDIDATES]{};
        std::size_t m_candidate_count = 0;
        bool m_modal = false;
        ui::Theme m_theme = ui::Theme::Dark();
        std::uint64_t m_last_theme = 0;
        char m_copy_buffer[MAX_COPY]{};
    };

    [[nodiscard]] bool IsDirectoryKind(std::uint32_t kind) {
        return kind == 1;
    }

    [[nodiscard]] core::StringView ExtensionOf(core::StringView path) {
        std::size_t dot = path.Size();
        for (std::size_t index = path.Size(); index != 0; --index) {
            if (path[index - 1] == '.') {
                dot = index - 1;
                break;
            }
        }
        return dot < path.Size() ? path.Sub(dot + 1, path.Size() - dot - 1)
                                 : core::StringView{};
    }

    [[nodiscard]] core::StringView BaseName(core::StringView path) {
        std::size_t slash = 0;
        for (std::size_t index = 0; index < path.Size(); ++index) {
            if (path[index] == '/') slash = index + 1;
        }
        return path.Sub(slash, path.Size() - slash);
    }

    template <std::size_t Capacity>
    void Join(core::StringView directory, core::StringView name,
              core::BasicText<Capacity>& output) {
        output.Assign(directory.Empty() ? core::StringView{"/"} : directory);
        if (output[output.Size() - 1] != '/') output.Append('/');
        output.Append(name);
    }

    [[nodiscard]] bool LessText(core::StringView left, core::StringView right) {
        const std::size_t limit = left.Size() < right.Size() ? left.Size()
                                                              : right.Size();
        for (std::size_t index = 0; index < limit; ++index) {
            if (left[index] != right[index]) return left[index] < right[index];
        }
        return left.Size() < right.Size();
    }

    [[nodiscard]] bool StatPath(core::StringView path, kernel::sys::FileStat& stat) {
        return kernel::sys::Invoke(
                   kernel::sys::Number::FileStat,
                   kernel::sys::Args::Of(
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

ExplorerApplication::ExplorerApplication(app::Context& context) : m_context(context) {
    config::SystemSettings settings;
    (void)config::LoadSettings(settings);
    m_theme = ui::Theme::Named(core::StringView{settings.theme});
    const core::StringView argument = context.Argument();
    if (!argument.Empty()) {
        kernel::sys::FileStat stat;
        if (StatPath(argument, stat) && IsDirectoryKind(stat.kind)) {
            m_path.Assign(argument);
        } else {
            m_path.Assign("/");
        }
    }
    Refresh();
}

std::uint64_t ExplorerApplication::Now() const {
    return static_cast<std::uint64_t>(kernel::sys::UptimeMs().value);
}

void ExplorerApplication::SetStatus(core::StringView text) {
    m_status.Assign(text);
}

gfx::Rect<std::int32_t> ExplorerApplication::Button(std::size_t index) const {
    return gfx::Rect<std::int32_t>{8 + static_cast<std::int32_t>(index) * (BUTTON_WIDTH + 2), 6,
                     BUTTON_WIDTH, 24};
}

gfx::Rect<std::int32_t> ExplorerApplication::ListArea() const {
    return gfx::Rect<std::int32_t>{8, TOOLBAR + PATHBAR + 8, m_context.Width() - 16,
                     m_context.Height() - TOOLBAR - PATHBAR - 8 - STATUS - 6};
}

std::int32_t ExplorerApplication::VisibleRows() const {
    const std::int32_t rows = ListArea().height / ROW_HEIGHT;
    return rows > 0 ? rows : 1;
}

void ExplorerApplication::Refresh() {
    m_count = 0;
    const core::StringView path = m_path.View();
    for (std::size_t index = 0; index < MAX_ENTRIES; ++index) {
        kernel::sys::DirectoryRecord record;
        const auto listed = kernel::sys::Invoke(
            kernel::sys::Number::DirectoryList,
            kernel::sys::Args::Of(
                reinterpret_cast<std::uintptr_t>(path.Data()), path.Size(), index,
                reinterpret_cast<std::uintptr_t>(&record)));
        if (!listed.IsOk() || listed.value == 0) break;
        const core::StringView name{record.name};
        if (name == core::StringView{"."} || name == core::StringView{".."}) {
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
            core::BasicText<256> full;
            Join(path, name, full);
            kernel::sys::FileStat stat;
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
                const core::StringView a{m_entries[index].name};
                const core::StringView b{m_entries[other].name};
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
    m_context.Damage();
}

void ExplorerApplication::Open(core::StringView path) {
    kernel::sys::FileStat stat;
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
    const core::StringView path = m_path.View();
    if (path == core::StringView{"/"} || path.Empty()) return;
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
    core::BasicText<256> full;
    Join(m_path.View(), core::StringView{m_entries[m_selection].name}, full);
    const core::StringView extension = ExtensionOf(full.View());
    for (std::size_t index = 0; index < app::Count(); ++index) {
        const app::Descriptor* descriptor = app::At(index);
        if (descriptor == nullptr) continue;
        if (config::ListContains(core::StringView{descriptor->extensions}, extension)) {
            m_candidates[m_candidate_count++] = descriptor;
            if (m_candidate_count >= MAX_CANDIDATES) break;
        }
    }
}

void ExplorerApplication::LaunchCandidate(std::size_t index) {
    if (index >= m_candidate_count) return;
    core::BasicText<256> full;
    Join(m_path.View(), core::StringView{m_entries[m_selection].name}, full);
    kernel::proc::Pid pid{};
    core::Text error;
    if (app::Launch(core::StringView{m_candidates[index]->id}, full.View(), pid,
                    error)) {
        SetStatus("application lancee");
        m_modal = false;
    } else {
        SetStatus(error.View());
    }
}

void ExplorerApplication::OpenSelected() {
    if (m_selection >= m_count) return;
    core::BasicText<256> full;
    Join(m_path.View(), core::StringView{m_entries[m_selection].name}, full);
    if (IsDirectoryKind(m_entries[m_selection].kind)) {
        Open(full.View());
        return;
    }
    const core::StringView extension = ExtensionOf(full.View());
    if (extension == core::StringView{"tar"}) {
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
        core::BasicText<64> name;
        name.Append("nouveau");
        if (attempt != 0) {
            name.Append('-');
            name.AppendUnsigned(attempt);
        }
        core::BasicText<256> full;
        Join(m_path.View(), name.View(), full);
        kernel::sys::FileStat stat;
        if (StatPath(full.View(), stat)) continue;
        const auto created = kernel::sys::Invoke(
            kernel::sys::Number::DirectoryCreate,
            kernel::sys::Args::Of(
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
    core::BasicText<256> full;
    Join(m_path.View(), core::StringView{m_entries[m_selection].name}, full);
    if (RemovePath(full.View(), 0)) {
        SetStatus("element supprime");
    } else {
        SetStatus("suppression impossible");
    }
    Refresh();
}

void ExplorerApplication::CopySelected() {
    if (m_selection >= m_count) return;
    core::BasicText<256> full;
    Join(m_path.View(), core::StringView{m_entries[m_selection].name}, full);
    m_clipboard.Assign(full.View());
    SetStatus("copie memorisee");
}

void ExplorerApplication::Paste() {
    if (m_clipboard.Empty()) {
        SetStatus("presse-papiers vide");
        return;
    }
    core::BasicText<64> name;
    name.Assign(BaseName(m_clipboard.View()));
    name.Append("-copie");
    core::BasicText<256> destination;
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
    core::BasicText<64> name;
    name.Assign(m_entries[m_selection].name);
    name.Append(".tar");
    core::BasicText<256> archive;
    Join(m_path.View(), name.View(), archive);
    core::BasicText<256> source;
    Join(m_path.View(), core::StringView{m_entries[m_selection].name}, source);
    if (CreateArchive(source.View(), archive.View())) {
        SetStatus("archive creee");
    } else {
        SetStatus("archivage impossible");
    }
    Refresh();
}

void ExplorerApplication::ExtractSelected() {
    if (m_selection >= m_count) return;
    core::BasicText<256> full;
    Join(m_path.View(), core::StringView{m_entries[m_selection].name}, full);
    if (ExtensionOf(full.View()) != core::StringView{"tar"}) {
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
        m_context.Damage();
    }
}

// ============================================================================
// OPERATIONS FICHIER
// ============================================================================

bool ExplorerApplication::WriteAt(core::StringView path, std::uint64_t offset,
                                  const void* data, std::size_t size, bool create) {
    return kernel::sys::Invoke(
               kernel::sys::Number::FileWrite,
               kernel::sys::Args::Of(
                   reinterpret_cast<std::uintptr_t>(path.Data()), path.Size(),
                   offset, reinterpret_cast<std::uintptr_t>(data), size,
                   create ? 1 : 0))
        .IsOk();
}

bool ExplorerApplication::RemovePath(core::StringView path, std::size_t depth) {
    if (depth > 16) return false;
    kernel::sys::FileStat stat;
    if (!StatPath(path, stat)) return false;
    if (IsDirectoryKind(stat.kind)) {
        for (std::size_t index = 0; index < MAX_ENTRIES; ++index) {
            kernel::sys::DirectoryRecord record;
            const auto listed = kernel::sys::Invoke(
                kernel::sys::Number::DirectoryList,
                kernel::sys::Args::Of(
                    reinterpret_cast<std::uintptr_t>(path.Data()), path.Size(), index,
                    reinterpret_cast<std::uintptr_t>(&record)));
            if (!listed.IsOk() || listed.value == 0) break;
            const core::StringView name{record.name};
            if (name == core::StringView{"."} || name == core::StringView{".."}) {
                continue;
            }
            core::BasicText<256> child;
            Join(path, name, child);
            if (!RemovePath(child.View(), depth + 1)) return false;
        }
    }
    return kernel::sys::Invoke(
               kernel::sys::Number::FileRemove,
               kernel::sys::Args::Of(
                   reinterpret_cast<std::uintptr_t>(path.Data()), path.Size()))
        .IsOk();
}

bool ExplorerApplication::CopyPath(core::StringView source,
                                   core::StringView destination,
                                   std::size_t depth) {
    if (depth > 16) return false;
    kernel::sys::FileStat stat;
    if (!StatPath(source, stat)) return false;
    if (IsDirectoryKind(stat.kind)) {
        const auto created = kernel::sys::Invoke(
            kernel::sys::Number::DirectoryCreate,
            kernel::sys::Args::Of(
                reinterpret_cast<std::uintptr_t>(destination.Data()),
                destination.Size()));
        if (!created.IsOk()) return false;
        for (std::size_t index = 0; index < MAX_ENTRIES; ++index) {
            kernel::sys::DirectoryRecord record;
            const auto listed = kernel::sys::Invoke(
                kernel::sys::Number::DirectoryList,
                kernel::sys::Args::Of(
                    reinterpret_cast<std::uintptr_t>(source.Data()), source.Size(),
                    index, reinterpret_cast<std::uintptr_t>(&record)));
            if (!listed.IsOk() || listed.value == 0) break;
            const core::StringView name{record.name};
            if (name == core::StringView{"."} || name == core::StringView{".."}) {
                continue;
            }
            core::BasicText<256> child_source;
            core::BasicText<256> child_destination;
            Join(source, name, child_source);
            Join(destination, name, child_destination);
            if (!CopyPath(child_source.View(), child_destination.View(), depth + 1)) {
                return false;
            }
        }
        return true;
    }

    const auto removed = kernel::sys::Invoke(
        kernel::sys::Number::FileRemove,
        kernel::sys::Args::Of(
            reinterpret_cast<std::uintptr_t>(destination.Data()),
            destination.Size()));
    (void)removed;
    std::uint64_t offset = 0;
    while (offset < stat.size) {
        const std::uint64_t remaining = stat.size - offset;
        const std::uint64_t chunk = remaining < MAX_COPY ? remaining : MAX_COPY;
        const auto read = kernel::sys::Invoke(
            kernel::sys::Number::FileRead,
            kernel::sys::Args::Of(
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

bool ExplorerApplication::CreateArchive(core::StringView source,
                                        core::StringView archive) {
    (void)kernel::sys::Invoke(
        kernel::sys::Number::FileRemove,
        kernel::sys::Args::Of(
            reinterpret_cast<std::uintptr_t>(archive.Data()), archive.Size()));
    std::uint64_t offset = 0;
    std::uint8_t header[512];
    bool ok = true;

    // Parcours iteratif simple : une pile de chemins et de noms relatifs.
    struct Item {
        core::BasicText<256> path;
        core::BasicText<128> name;
    };
    Item stack[64]{};
    std::size_t depth = 0;
    stack[depth].path.Assign(source);
    stack[depth].name.Assign(BaseName(source));
    ++depth;
    while (depth != 0 && ok) {
        --depth;
        const Item item = stack[depth];
        kernel::sys::FileStat stat;
        if (!StatPath(item.path.View(), stat)) continue;
        if (IsDirectoryKind(stat.kind)) {
            core::BasicText<128> directory_name;
            directory_name.Assign(item.name.View());
            directory_name.Append('/');
            TarHeader(header, directory_name.CStr(), 0, '5');
            if (!WriteAt(archive, offset, header, 512, offset == 0)) {
                ok = false;
                break;
            }
            offset += 512;
            for (std::size_t index = 0; index < MAX_ENTRIES; ++index) {
                kernel::sys::DirectoryRecord record;
                const auto listed = kernel::sys::Invoke(
                    kernel::sys::Number::DirectoryList,
                    kernel::sys::Args::Of(
                        reinterpret_cast<std::uintptr_t>(item.path.View().Data()),
                        item.path.View().Size(), index,
                        reinterpret_cast<std::uintptr_t>(&record)));
                if (!listed.IsOk() || listed.value == 0) break;
                const core::StringView name{record.name};
                if (name == core::StringView{"."} || name == core::StringView{".."}) {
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
                const auto read = kernel::sys::Invoke(
                    kernel::sys::Number::FileRead,
                    kernel::sys::Args::Of(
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

bool ExplorerApplication::ExtractArchive(core::StringView archive,
                                         core::StringView destination) {
    std::uint64_t offset = 0;
    std::uint8_t header[512];
    for (;;) {
        const auto read = kernel::sys::Invoke(
            kernel::sys::Number::FileRead,
            kernel::sys::Args::Of(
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
        if (name[0] == '/' || core::StringView{name}.StartsWith(core::StringView{"../"})) {
            return false;
        }
        const std::uint64_t size = ParseOctal(reinterpret_cast<const char*>(header + 124), 11);
        const char type = static_cast<char>(header[156]);
        core::BasicText<320> target;
        Join(destination, core::StringView{name}, target);
        offset += 512;
        if (type == '5') {
            if (!target.Empty() && target[target.Size() - 1] == '/') {
                target.Truncate(target.Size() - 1);
            }
            (void)kernel::sys::Invoke(
                kernel::sys::Number::DirectoryCreate,
                kernel::sys::Args::Of(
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
                core::BasicText<320> parent;
                parent.Assign(target.View().Sub(0, slash));
                (void)kernel::sys::Invoke(
                    kernel::sys::Number::DirectoryCreate,
                    kernel::sys::Args::Of(
                        reinterpret_cast<std::uintptr_t>(parent.CStr()),
                        parent.Size()));
            }
            (void)kernel::sys::Invoke(
                kernel::sys::Number::FileRemove,
                kernel::sys::Args::Of(
                    reinterpret_cast<std::uintptr_t>(target.CStr()),
                    target.Size()));
            std::uint64_t written = 0;
            while (written < size) {
                const std::uint64_t chunk =
                    (size - written) < MAX_COPY ? (size - written) : MAX_COPY;
                const auto data = kernel::sys::Invoke(
                    kernel::sys::Number::FileRead,
                    kernel::sys::Args::Of(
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

void ExplorerApplication::Draw(gfx::Canvas& canvas) {
    const ui::Theme& theme = m_theme;
    const std::int32_t width = m_context.Width();
    const std::int32_t height = m_context.Height();
    canvas.Clear(theme.palette.background);

    canvas.FillRect(gfx::Rect<std::int32_t>{0, 0, width, TOOLBAR}, theme.palette.surface);
    canvas.FillRect(gfx::Rect<std::int32_t>{0, TOOLBAR - 1, width, 1}, theme.palette.border);
    const char* labels[] = {"Parent", "Ouvrir", "Nouveau", "Suppr",
                            "Copier", "Coller", "Archiver", "Extraire"};
    for (std::size_t index = 0; index < 8; ++index) {
        const gfx::Rect<std::int32_t> button = Button(index);
        const bool enabled =
            index == 0 || index == 2 || index == 5 || m_count != 0;
        canvas.FillRoundedRect(button, 5,
                               enabled ? theme.palette.surface_alt
                                       : theme.palette.surface);
        canvas.DrawText(button.x + 8, button.y + 5, labels[index],
                        enabled ? theme.palette.text : theme.palette.text_dim);
    }

    canvas.FillRect(gfx::Rect<std::int32_t>{0, TOOLBAR, width, PATHBAR}, theme.palette.surface_alt);
    canvas.DrawTextClipped(gfx::Rect<std::int32_t>{10, TOOLBAR + 6, width - 260, 16}, 10,
                           TOOLBAR + 6, m_path.View(), theme.palette.text);
    core::BasicText<48> count;
    count.AppendUnsigned(m_count);
    count.Append(" element(s)");
    canvas.DrawText(width - 150, TOOLBAR + 6, count.View(),
                    theme.palette.text_dim);

    const gfx::Rect<std::int32_t> area = ListArea();
    canvas.FillRect(area, theme.palette.surface);
    const std::int32_t rows = VisibleRows();
    for (std::int32_t row = 0; row < rows; ++row) {
        const std::size_t index = m_scroll + static_cast<std::size_t>(row);
        if (index >= m_count) break;
        const gfx::Rect<std::int32_t> line{area.x, area.y + row * ROW_HEIGHT, area.width,
                             ROW_HEIGHT};
        if (index == m_selection) {
            canvas.FillRect(line, theme.palette.selection);
        }
        const bool directory = IsDirectoryKind(m_entries[index].kind);
        canvas.DrawText(line.x + 10, line.y + 2,
                        directory ? "[D]" : "   ", theme.palette.accent);
        canvas.DrawTextClipped(gfx::Rect<std::int32_t>{line.x + 40, line.y + 2,
                                         line.width - 170, 16},
                               line.x + 40, line.y + 2,
                               core::StringView{m_entries[index].name},
                               theme.palette.text);
        if (!directory) {
            core::BasicText<32> size;
            size.AppendUnsigned(m_entries[index].size);
            size.Append(" o");
            canvas.DrawTextClipped(gfx::Rect<std::int32_t>{line.Right() - 120, line.y + 2, 110,
                                             16},
                                   line.Right() - 120, line.y + 2, size.View(),
                                   theme.palette.text_dim);
        }
        canvas.FillRect(gfx::Rect<std::int32_t>{area.x, line.Bottom() - 1, area.width, 1},
                        theme.palette.border);
    }

    canvas.FillRect(gfx::Rect<std::int32_t>{0, height - STATUS, width, STATUS},
                    theme.palette.surface);
    canvas.DrawText(10, height - STATUS + 3, m_status.View(),
                    theme.palette.text_dim);

    if (m_modal) {
        const gfx::Rect<std::int32_t> panel{width / 2 - 180, height / 2 - 80, 360,
                              static_cast<std::int32_t>(m_candidate_count) * 28 + 52};
        canvas.FillRectBlend(gfx::Rect<std::int32_t>{panel.x + 5, panel.y + 5, panel.width,
                                       panel.height},
                             theme.palette.shadow);
        canvas.FillRoundedRect(panel, 10, theme.palette.surface);
        canvas.DrawRoundedRect(panel, 10, theme.palette.accent);
        canvas.DrawText(panel.x + 14, panel.y + 12, "Ouvrir avec",
                        theme.palette.text);
        for (std::size_t index = 0; index < m_candidate_count; ++index) {
            const gfx::Rect<std::int32_t> row{panel.x + 12, panel.y + 38 +
                                                 static_cast<std::int32_t>(index) * 28,
                                panel.width - 24, 24};
            canvas.FillRoundedRect(row, 5, theme.palette.surface_alt);
            canvas.DrawText(row.x + 10, row.y + 4, m_candidates[index]->name,
                            theme.palette.text);
        }
    }
}

bool ExplorerApplication::OnEvent(const ui::Event& event) {
    const std::int32_t width = m_context.Width();
    const std::int32_t height = m_context.Height();
    if (m_modal) {
        if (event.type == ui::EventType::MouseDown) {
            const gfx::Rect<std::int32_t> panel{width / 2 - 180, height / 2 - 80, 360,
                                  static_cast<std::int32_t>(m_candidate_count) * 28 + 52};
            if (!panel.Contains(event.position)) {
                m_modal = false;
                m_context.Damage();
                return true;
            }
            for (std::size_t index = 0; index < m_candidate_count; ++index) {
                const gfx::Rect<std::int32_t> row{panel.x + 12,
                                    panel.y + 38 +
                                        static_cast<std::int32_t>(index) * 28,
                                    panel.width - 24, 24};
                if (row.Contains(event.position)) {
                    LaunchCandidate(index);
                    m_context.Damage();
                    return true;
                }
            }
        }
        return true;
    }

    if (event.type == ui::EventType::MouseDown) {
        for (std::size_t index = 0; index < 8; ++index) {
            if (!Button(index).Contains(event.position)) continue;
            switch (index) {
            case 0: GoParent(); break;
            case 1: OpenSelected(); break;
            case 2: CreateFolder(); break;
            case 3: DeleteSelected(); break;
            case 4: CopySelected(); break;
            case 5: Paste(); break;
            case 6: ArchiveSelected(); break;
            case 7: ExtractSelected(); break;
            default: break;
            }
            m_context.Damage();
            return true;
        }
        const gfx::Rect<std::int32_t> area = ListArea();
        if (area.Contains(event.position)) {
            const std::size_t row = static_cast<std::size_t>(
                (event.position.y - area.y) / ROW_HEIGHT);
            const std::size_t index = m_scroll + row;
            if (index < m_count) {
                Select(index, false);
            }
            return true;
        }
    }
    if (event.type == ui::EventType::Wheel && m_count != 0) {
        if (event.wheel > 0 && m_scroll > 0) {
            --m_scroll;
        } else if (event.wheel < 0 &&
                   m_scroll + static_cast<std::size_t>(VisibleRows()) < m_count) {
            ++m_scroll;
        }
        m_context.Damage();
        return true;
    }
    if (event.type == ui::EventType::KeyDown) {
        if (event.key == static_cast<std::uint16_t>(ui::Key::Up) && m_selection > 0) {
            --m_selection;
            if (m_selection < m_scroll) m_scroll = m_selection;
            m_context.Damage();
            return true;
        }
        if (event.key == static_cast<std::uint16_t>(ui::Key::Down) &&
            m_selection + 1 < m_count) {
            ++m_selection;
            if (m_selection >= m_scroll + static_cast<std::size_t>(VisibleRows())) {
                ++m_scroll;
            }
            m_context.Damage();
            return true;
        }
        if (event.key == static_cast<std::uint16_t>(ui::Key::Enter)) {
            OpenSelected();
            m_context.Damage();
            return true;
        }
        if (event.key == static_cast<std::uint16_t>(ui::Key::Delete)) {
            DeleteSelected();
            return true;
        }
        if (event.key == static_cast<std::uint16_t>(ui::Key::Backspace)) {
            GoParent();
            return true;
        }
    }
    return false;
}

void ExplorerApplication::OnMessage(const kernel::proc::Message& message) {
    if (message.kind == kernel::proc::MessageKind::AppEvent) {
        m_context.Resize(static_cast<std::int32_t>(message.a),
                         static_cast<std::int32_t>(message.b));
        m_context.Damage();
    } else if (message.kind == kernel::proc::MessageKind::AppClose) {
        m_context.RequestClose();
    }
}

void ExplorerApplication::OnTick(std::uint64_t uptime_ms) {
    if (uptime_ms - m_last_theme < 1000) return;
    m_last_theme = uptime_ms;
    config::SystemSettings settings;
    if (!config::LoadSettings(settings)) return;
    const ui::Theme theme = ui::Theme::Named(core::StringView{settings.theme});
    if (theme.palette.background != m_theme.palette.background) {
        m_theme = theme;
        m_context.Damage();
    }
}

namespace {

    void ExplorerMain(app::Context& context) {
        alignas(ExplorerApplication) static unsigned char storage[
            sizeof(ExplorerApplication)]{};
        auto* application = new (static_cast<void*>(storage))
            ExplorerApplication(context);
        app::Run(context, *application);
    }

} /* namespace */

APP_REGISTER(explorer) = {
    "explorer",
    "Explorateur",
    "Fichiers, dossiers et archives TAR",
    "",
    &ExplorerMain,
};
