/**
 * @file main.cpp
 * @brief Visionneuse multimedia : images BMP, diaporama, audio/video.
 */

#include "app/application.hpp"

#include <new>

#include "config/settings.hpp"
#include "core/text.hpp"
#include "gfx/bmp.hpp"
#include "gfx/surface.hpp"
#include "sys/abi.hpp"
#include "ui/factory.hpp"
#include "ui/layout.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"

namespace {

    namespace app = aura::app;
    namespace config = aura::config;
    namespace core = aura::core;
    namespace gfx = aura::gfx;
    namespace kernel = ::kernel;
    namespace ui = aura::ui;

    constexpr std::size_t MAX_FILE = 2u * 1024u * 1024u;
    constexpr std::size_t READ_CHUNK = 60u * 1024u;
    constexpr std::size_t MAX_IMAGES = 24;
    constexpr std::int32_t MAX_IMAGE_WIDTH = 960;
    constexpr std::int32_t MAX_IMAGE_HEIGHT = 600;
    constexpr std::uint64_t SLIDESHOW_PERIOD_MS = 3000;
    constexpr std::int32_t TOOLBAR = 38;

    class MediaApplication final : public app::Application {
    public:
        explicit MediaApplication(app::Context& context);
        ~MediaApplication() override = default;

        void Draw(gfx::Canvas& canvas) override;
        bool OnEvent(const ui::Event& event) override;
        void OnMessage(const kernel::proc::Message& message) override;
        void OnTick(std::uint64_t uptime_ms) override;

    private:
        void Build();
        void ApplyTheme();
        void UpdateStatus();
        static void DrawBody(void* context, gfx::Canvas& canvas,
                             gfx::Rect<std::int32_t> bounds, const ui::Theme& theme);
        static void Previous(void* context, ui::Widget&);
        static void ToggleSlideshow(void* context, ui::Widget&);
        static void Next(void* context, ui::Widget&);
        void Open(core::StringView path);
        [[nodiscard]] bool CreateSample(core::StringView path);
        void ScanDirectory();
        void NextImage(bool forward);
        [[nodiscard]] bool LoadBmp(core::StringView path);
        [[nodiscard]] core::StringView Extension(core::StringView path) const;
        void DrawImage(gfx::Canvas& canvas, gfx::Rect<std::int32_t> area, const ui::Theme& theme);
        void DrawPlaceholder(gfx::Canvas& canvas, gfx::Rect<std::int32_t> area,
                             const ui::Theme& theme);

        app::Context& m_context;
        core::BasicText<192> m_path{};
        core::BasicText<160> m_directory{};
        core::BasicText<80> m_message{};
        core::BasicText<64> m_images[MAX_IMAGES]{};
        std::size_t m_image_count = 0;
        std::size_t m_image_index = 0;
        std::uint32_t* m_pixels = nullptr;
        gfx::Surface m_surface{};
        gfx::Texture m_texture{};
        std::uint8_t* m_file = nullptr;
        std::size_t m_file_capacity = 0;
        std::int32_t m_image_width = 0;
        std::int32_t m_image_height = 0;
        bool m_is_image = false;
        bool m_slideshow = false;
        std::uint64_t m_last_slide = 0;
        std::uint64_t m_last_theme = 0;
        ui::Theme m_theme = ui::Theme::Dark();
        alignas(16) unsigned char m_arena[32 * 1024]{};
        ui::Ui m_ui;
        ui::Widget* m_root_widget = nullptr;
        ui::Widget* m_header_widget = nullptr;
        ui::Widget* m_title_widget = nullptr;
        ui::Widget* m_slideshow_widget = nullptr;
        ui::Widget* m_status_widget = nullptr;
    };

    [[nodiscard]] bool IsImageExtension(core::StringView extension) {
        return extension == core::StringView{"bmp"};
    }

    [[nodiscard]] bool IsAudioVideo(core::StringView extension) {
        return extension == core::StringView{"wav"} ||
               extension == core::StringView{"mp3"} ||
               extension == core::StringView{"ogg"} ||
               extension == core::StringView{"mp4"} ||
               extension == core::StringView{"avi"} ||
               extension == core::StringView{"mkv"};
    }

} /* namespace */

MediaApplication::MediaApplication(app::Context& context)
    : m_context(context), m_ui(m_arena, sizeof(m_arena), ui::Theme::Dark()) {
    static std::uint32_t pixels[
        static_cast<std::size_t>(MAX_IMAGE_WIDTH) * MAX_IMAGE_HEIGHT]{};
    static std::uint8_t file[MAX_FILE]{};
    m_pixels = pixels;
    m_file = file;
    m_file_capacity = MAX_FILE;
    core::BasicText<160> settings_path;
    config::SystemSettings settings;
    (void)config::LoadSettings(settings);
    m_theme = ui::Theme::Named(core::StringView{settings.theme});
    m_ui.SetTheme(m_theme);
    Build();
    Open(context.Argument().Empty() ? core::StringView{"/tmp/aura.bmp"}
                                    : context.Argument());
}

void MediaApplication::Build() {
    ui::NodeBuilder root = ui::Box()
                               .Background(m_theme.palette.background)
                               .Ref(m_root_widget);
    root.Add(ui::Row()
                 .Padding(8)
                 .Gap(8)
                 .Background(m_theme.palette.surface)
                 .Ref(m_header_widget)
                 .Children({
                     ui::Text("Multimedia").Grow(1).Ref(m_title_widget),
                     ui::factory::Button("Precedent")
                         .OnClick(&MediaApplication::Previous, this),
                     ui::factory::Button("Diaporama")
                         .OnClick(&MediaApplication::ToggleSlideshow, this)
                         .Ref(m_slideshow_widget),
                     ui::factory::Button("Suivant")
                         .OnClick(&MediaApplication::Next, this),
                 }));
    root.Add(ui::factory::Canvas(&MediaApplication::DrawBody, nullptr, this)
                 .Grow(1));
    root.Add(ui::Text("").Margin(4).Ref(m_status_widget));
    m_ui.Root(root);
}

void MediaApplication::ApplyTheme() {
    m_ui.SetTheme(m_theme);
    if (m_root_widget != nullptr) {
        m_root_widget->SetBackground(m_theme.palette.background);
    }
    if (m_header_widget != nullptr) {
        m_header_widget->SetBackground(m_theme.palette.surface);
    }
    if (m_root_widget != nullptr) m_root_widget->InvalidateLayout();
}

void MediaApplication::UpdateStatus() {
    core::BasicText<128> status;
    if (m_is_image) {
        status.AppendUnsigned(static_cast<std::uint64_t>(m_image_width));
        status.Append('x');
        status.AppendUnsigned(static_cast<std::uint64_t>(m_image_height));
        status.Append("  image ");
        status.AppendUnsigned(m_image_index + 1);
        status.Append('/');
        status.AppendUnsigned(m_image_count);
    } else if (!m_message.Empty()) {
        status.Append(m_message.View());
    } else {
        status.Append("aucun media");
    }
    if (m_status_widget != nullptr) {
        static_cast<ui::Label*>(m_status_widget)->SetText(status.View());
    }
    if (m_title_widget != nullptr) {
        static_cast<ui::Label*>(m_title_widget)->SetText(m_path.View());
    }
    if (m_slideshow_widget != nullptr) {
        static_cast<ui::Button*>(m_slideshow_widget)->SetPrimary(m_slideshow);
    }
    if (m_root_widget != nullptr) m_root_widget->InvalidateLayout();
}

void MediaApplication::DrawBody(void* context, gfx::Canvas& canvas,
                                gfx::Rect<std::int32_t> bounds,
                                const ui::Theme& theme) {
    auto* application = static_cast<MediaApplication*>(context);
    const gfx::Rect<std::int32_t> area = bounds.Inset(10);
    if (application->m_is_image) {
        application->DrawImage(canvas, area, theme);
    } else {
        application->DrawPlaceholder(canvas, area, theme);
    }
}

void MediaApplication::Previous(void* context, ui::Widget&) {
    auto* application = static_cast<MediaApplication*>(context);
    application->m_slideshow = false;
    application->NextImage(false);
    application->UpdateStatus();
    application->m_context.Damage();
}

void MediaApplication::ToggleSlideshow(void* context, ui::Widget&) {
    auto* application = static_cast<MediaApplication*>(context);
    application->m_slideshow = !application->m_slideshow;
    application->m_last_slide = static_cast<std::uint64_t>(
        kernel::sys::UptimeMs().value);
    application->UpdateStatus();
    application->m_context.Damage();
}

void MediaApplication::Next(void* context, ui::Widget&) {
    auto* application = static_cast<MediaApplication*>(context);
    application->m_slideshow = false;
    application->NextImage(true);
    application->UpdateStatus();
    application->m_context.Damage();
}

core::StringView MediaApplication::Extension(core::StringView path) const {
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

bool MediaApplication::CreateSample(core::StringView path) {
    constexpr std::int32_t WIDTH = 320;
    constexpr std::int32_t HEIGHT = 200;
    constexpr std::size_t ROW = ((WIDTH * 3 + 3) / 4) * 4;
    constexpr std::size_t SIZE = 54 + ROW * HEIGHT;
    if (SIZE > m_file_capacity) return false;
    for (std::size_t index = 0; index < SIZE; ++index) m_file[index] = 0;
    m_file[0] = 'B';
    m_file[1] = 'M';
    const auto store32 = [](std::uint8_t* destination, std::uint32_t value) {
        destination[0] = static_cast<std::uint8_t>(value & 0xFF);
        destination[1] = static_cast<std::uint8_t>((value >> 8) & 0xFF);
        destination[2] = static_cast<std::uint8_t>((value >> 16) & 0xFF);
        destination[3] = static_cast<std::uint8_t>((value >> 24) & 0xFF);
    };
    store32(m_file + 2, static_cast<std::uint32_t>(SIZE));
    store32(m_file + 10, 54);
    store32(m_file + 14, 40);
    store32(m_file + 18, WIDTH);
    store32(m_file + 22, HEIGHT);
    m_file[26] = 1;
    m_file[28] = 24;
    for (std::int32_t y = 0; y < HEIGHT; ++y) {
        const std::int32_t source_y = HEIGHT - 1 - y;
        std::uint8_t* row = m_file + 54 + static_cast<std::size_t>(source_y) * ROW;
        for (std::int32_t x = 0; x < WIDTH; ++x) {
            const auto red = static_cast<std::uint8_t>((x * 255) / WIDTH);
            const auto green = static_cast<std::uint8_t>((y * 255) / HEIGHT);
            const auto blue = static_cast<std::uint8_t>(180);
            row[x * 3 + 0] = blue;
            row[x * 3 + 1] = green;
            row[x * 3 + 2] = red;
        }
    }
    (void)kernel::sys::Invoke(
        kernel::sys::Number::FileRemove,
        kernel::sys::Args::Of(reinterpret_cast<std::uintptr_t>(path.Data()),
                              path.Size()));
    std::size_t offset = 0;
    while (offset < SIZE) {
        const std::size_t chunk =
            (SIZE - offset) < READ_CHUNK ? (SIZE - offset) : READ_CHUNK;
        if (!kernel::sys::Invoke(
                 kernel::sys::Number::FileWrite,
                 kernel::sys::Args::Of(
                     reinterpret_cast<std::uintptr_t>(path.Data()), path.Size(),
                     offset, reinterpret_cast<std::uintptr_t>(m_file + offset),
                     chunk, 1))
                 .IsOk()) {
            return false;
        }
        offset += chunk;
    }
    return true;
}

void MediaApplication::Open(core::StringView path) {
    m_path.Assign(path);
    m_is_image = false;
    m_image_width = 0;
    m_image_height = 0;
    m_message.Clear();

    const core::StringView extension = Extension(path);
    std::size_t slash = path.Size();
    for (std::size_t index = path.Size(); index != 0; --index) {
        if (path[index - 1] == '/') {
            slash = index - 1;
            break;
        }
    }
    if (slash == 0) {
        m_directory.Assign("/");
    } else {
        m_directory.Assign(path.Sub(0, slash));
    }

    if (IsImageExtension(extension)) {
        kernel::sys::FileStat stat;
        const bool exists = kernel::sys::Invoke(
                                kernel::sys::Number::FileStat,
                                kernel::sys::Args::Of(
                                    reinterpret_cast<std::uintptr_t>(path.Data()),
                                    path.Size(),
                                    reinterpret_cast<std::uintptr_t>(&stat)))
                                .IsOk();
        if (!exists && path == core::StringView{"/tmp/aura.bmp"}) {
            (void)CreateSample(path);
        }
        if (!LoadBmp(path)) {
            if (m_message.Empty()) m_message.Assign("image illisible");
        } else {
            m_is_image = true;
            m_message.Assign("image BMP");
        }
        ScanDirectory();
    } else if (IsAudioVideo(extension)) {
        m_message.Assign("audio/video : backend absent");
    } else {
        m_message.Assign("format non pris en charge");
    }
    UpdateStatus();
    m_context.Damage();
}

bool MediaApplication::LoadBmp(core::StringView path) {
    kernel::sys::FileStat stat;
    const auto stated = kernel::sys::Invoke(
        kernel::sys::Number::FileStat,
        kernel::sys::Args::Of(reinterpret_cast<std::uintptr_t>(path.Data()),
                              path.Size(),
                              reinterpret_cast<std::uintptr_t>(&stat)));
    if (!stated.IsOk() || stat.size == 0 || stat.size > m_file_capacity) {
        m_message.Assign("fichier absent ou trop grand");
        return false;
    }
    std::uint64_t offset = 0;
    while (offset < stat.size) {
        const std::uint64_t remaining = stat.size - offset;
        const std::uint64_t chunk = remaining < READ_CHUNK ? remaining : READ_CHUNK;
        const auto read = kernel::sys::Invoke(
            kernel::sys::Number::FileRead,
            kernel::sys::Args::Of(reinterpret_cast<std::uintptr_t>(path.Data()),
                                  path.Size(), offset,
                                  reinterpret_cast<std::uintptr_t>(m_file + offset),
                                  chunk));
        if (!read.IsOk() || read.value == 0) {
            m_message.Assign("lecture BMP impossible");
            return false;
        }
        offset += static_cast<std::uint64_t>(read.value);
    }
    const gfx::Bmp::Result decoded =
        gfx::Bmp::Decode(m_file, static_cast<std::size_t>(stat.size), m_pixels,
                         MAX_IMAGE_WIDTH, MAX_IMAGE_HEIGHT);
    if (!decoded.ok) {
        m_message.Assign(decoded.error);
        return false;
    }
    m_image_width = decoded.width;
    m_image_height = decoded.height;
    m_surface = gfx::Surface{m_pixels, m_image_width, m_image_height,
                             m_image_width, gfx::PixelFormat::XRGB8888};
    m_texture.SetSurface(m_surface);
    m_texture.SetScaleMode(gfx::ScaleMode::Nearest);
    return true;
}

void MediaApplication::ScanDirectory() {
    m_image_count = 0;
    m_image_index = 0;
    const core::StringView directory = m_directory.View();
    const core::StringView current = m_path.View();
    for (std::size_t index = 0; index < MAX_IMAGES; ++index) {
        kernel::sys::DirectoryRecord record;
        const auto listed = kernel::sys::Invoke(
            kernel::sys::Number::DirectoryList,
            kernel::sys::Args::Of(
                reinterpret_cast<std::uintptr_t>(directory.Data()),
                directory.Size(), index,
                reinterpret_cast<std::uintptr_t>(&record)));
        if (!listed.IsOk() || listed.value == 0) break;
        const core::StringView name{record.name};
        if (!IsImageExtension(Extension(name))) continue;
        core::BasicText<64>& slot = m_images[m_image_count];
        slot.Assign(name);
        core::BasicText<200> full;
        full.Assign(directory == core::StringView{"/"}
                        ? core::StringView{"/"}
                        : directory);
        if (full[full.Size() - 1] != '/') full.Append('/');
        full.Append(name);
        if (full.View() == current) m_image_index = m_image_count;
        ++m_image_count;
    }
}

void MediaApplication::NextImage(bool forward) {
    if (m_image_count < 2) return;
    if (forward) {
        m_image_index = (m_image_index + 1) % m_image_count;
    } else {
        m_image_index = (m_image_index + m_image_count - 1) % m_image_count;
    }
    core::BasicText<200> full;
    full.Assign(m_directory.View());
    if (full[full.Size() - 1] != '/') full.Append('/');
    full.Append(m_images[m_image_index].View());
    Open(full.View());
    m_last_slide = static_cast<std::uint64_t>(kernel::sys::UptimeMs().value);
}

void MediaApplication::DrawImage(gfx::Canvas& canvas, gfx::Rect<std::int32_t> area,
                                 const ui::Theme& theme) {
    if (m_image_width <= 0 || m_image_height <= 0) return;
    const std::int32_t available_width = area.width;
    const std::int32_t available_height = area.height;
    std::int32_t width = available_width;
    std::int32_t height =
        (m_image_height * width) / (m_image_width > 0 ? m_image_width : 1);
    if (height > available_height) {
        height = available_height;
        width = (m_image_width * height) / (m_image_height > 0 ? m_image_height : 1);
    }
    if (width < 1) width = 1;
    if (height < 1) height = 1;
    const gfx::Rect<std::int32_t> destination{area.x + (available_width - width) / 2,
                                area.y + (available_height - height) / 2, width,
                                height};
    canvas.FillRect(destination.Inset(-2), theme.palette.border);
    canvas.DrawTexture(m_texture, destination);
}

void MediaApplication::DrawPlaceholder(gfx::Canvas& canvas, gfx::Rect<std::int32_t> area,
                                       const ui::Theme& theme) {
    canvas.FillRoundedRect(area, 10, theme.palette.surface);
    canvas.DrawRoundedRect(area, 10, theme.palette.border);
    canvas.DrawText(area.x + 20, area.y + 24, "Aucune image BMP chargee",
                    theme.palette.text);
    if (!m_message.Empty()) {
        canvas.DrawText(area.x + 20, area.y + 48, m_message.View(),
                        theme.palette.text_dim);
    }
}

void MediaApplication::Draw(gfx::Canvas& canvas) {
    canvas.Clear(m_theme.palette.background);
    m_ui.Render(canvas);
}

bool MediaApplication::OnEvent(const ui::Event& event) {
    if (event.type == ui::EventType::Wheel && m_image_count > 1) {
        m_slideshow = false;
        NextImage(event.wheel < 0);
        UpdateStatus();
        m_context.Damage();
        return true;
    }
    const bool handled = m_ui.Handle(event);
    if (handled) m_context.Damage();
    return handled;
}

void MediaApplication::OnMessage(const kernel::proc::Message& message) {
    if (message.kind == kernel::proc::MessageKind::AppEvent) {
        m_context.Resize(static_cast<std::int32_t>(message.a),
                         static_cast<std::int32_t>(message.b));
        m_context.Damage();
    } else if (message.kind == kernel::proc::MessageKind::AppClose) {
        m_context.RequestClose();
    }
}

void MediaApplication::OnTick(std::uint64_t uptime_ms) {
    if (uptime_ms - m_last_theme >= 1000) {
        m_last_theme = uptime_ms;
        config::SystemSettings settings;
        if (config::LoadSettings(settings)) {
            const ui::Theme theme =
                ui::Theme::Named(core::StringView{settings.theme});
            if (theme.palette.background != m_theme.palette.background) {
                m_theme = theme;
                ApplyTheme();
                m_context.Damage();
            }
        }
    }
    if (m_slideshow && m_image_count > 1 &&
        uptime_ms - m_last_slide >= SLIDESHOW_PERIOD_MS) {
        NextImage(true);
        UpdateStatus();
        m_context.Damage();
    }
}

namespace {

    void MediaMain(app::Context& context) {
        alignas(MediaApplication) static unsigned char storage[
            sizeof(MediaApplication)]{};
        auto* application = new (static_cast<void*>(storage)) MediaApplication(context);
        app::Run(context, *application);
    }

} /* namespace */

APP_REGISTER(media) = {
    "media",
    "Multimedia",
    "Visionneuse BMP, diaporama, audio et video",
    "bmp,wav,mp3,ogg,mp4,avi,mkv",
    &MediaMain,
};
