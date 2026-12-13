/**
 * @file main.cpp
 * @brief Visionneuse multimedia : images BMP, diaporama, audio/video.
 */

#include "app/widget_application.hpp"

#include "audio/mixer.hpp"
#include "audio/sound.hpp"
#include "lib/text.hpp"
#include "gfx/bmp.hpp"
#include "gfx/surface.hpp"
#include "media/wav.hpp"
#include "sys/abi.hpp"

namespace {

    namespace app = aura::app;
    namespace gfx = aura::gfx;
    namespace ui = aura::ui;

    constexpr std::size_t MAX_FILE = 2u * 1024u * 1024u;
    constexpr std::size_t READ_CHUNK = 60u * 1024u;
    constexpr std::size_t MAX_IMAGES = 24;
    constexpr std::int32_t MAX_IMAGE_WIDTH = 960;
    constexpr std::int32_t MAX_IMAGE_HEIGHT = 600;
    constexpr std::uint64_t SLIDESHOW_PERIOD_MS = 3000;

    class MediaApplication final : public app::WidgetApp<16 * 1024> {
    public:
        explicit MediaApplication(app::Context& context);
        ~MediaApplication() override;

        bool OnEvent(const ui::Event& event) override;
        void OnTick(std::uint64_t uptime_ms) override;

    protected:
        void Build(ui::NodeBuilder& root) override;
        bool OnShortcut(const ui::Event& event) override;

    private:
        void UpdateStatus();
        static void DrawBody(void* context, gfx::Canvas& canvas,
                             gfx::Rect<std::int32_t> bounds, const ui::Theme& theme);
        static void Previous(void* context, ui::Widget&);
        static void ToggleSlideshow(void* context, ui::Widget&);
        static void Next(void* context, ui::Widget&);
        static void ToggleAudio(void* context, ui::Widget&);
        void ToggleAudio();
        [[nodiscard]] bool LoadWav(aura::kernel::lib::StringView path);
        void DrawAudio(gfx::Canvas& canvas, gfx::Rect<std::int32_t> area,
                       const ui::Theme& theme);
        void Open(aura::kernel::lib::StringView path);
        [[nodiscard]] bool CreateSample(aura::kernel::lib::StringView path);
        void ScanDirectory();
        void NextImage(bool forward);
        [[nodiscard]] bool LoadBmp(aura::kernel::lib::StringView path);
        [[nodiscard]] aura::kernel::lib::StringView Extension(aura::kernel::lib::StringView path) const;
        void DrawImage(gfx::Canvas& canvas, gfx::Rect<std::int32_t> area, const ui::Theme& theme);
        void DrawPlaceholder(gfx::Canvas& canvas, gfx::Rect<std::int32_t> area,
                             const ui::Theme& theme);

        aura::kernel::lib::BasicText<192> m_path{};
        aura::kernel::lib::BasicText<160> m_directory{};
        aura::kernel::lib::BasicText<80> m_message{};
        aura::kernel::lib::BasicText<64> m_images[MAX_IMAGES]{};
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
        bool m_audio = false;
        bool m_playing = false;
        aura::media::WavDecoder m_wav{};
        aura::audio::Mixer m_mixer{};
        aura::audio::Sound* m_sound = nullptr;
        std::uint64_t m_last_slide = 0;
        ui::Widget* m_title_widget = nullptr;
        ui::Widget* m_status_widget = nullptr;
    };

    [[nodiscard]] bool IsImageExtension(aura::kernel::lib::StringView extension) {
        return extension == aura::kernel::lib::StringView{"bmp"};
    }

    [[nodiscard]] bool IsAudioVideo(aura::kernel::lib::StringView extension) {
        return extension == aura::kernel::lib::StringView{"wav"} ||
               extension == aura::kernel::lib::StringView{"mp3"} ||
               extension == aura::kernel::lib::StringView{"ogg"} ||
               extension == aura::kernel::lib::StringView{"mp4"} ||
               extension == aura::kernel::lib::StringView{"avi"} ||
               extension == aura::kernel::lib::StringView{"mkv"};
    }

} /* namespace */

MediaApplication::MediaApplication(app::Context& context) : WidgetApp(context) {
    // Tampons d'image et de fichier : trop grands pour le stockage de session,
    // ils restent statiques (une seule visionneuse decode a la fois).
    static std::uint32_t pixels[static_cast<std::size_t>(MAX_IMAGE_WIDTH) * MAX_IMAGE_HEIGHT]{};
    static std::uint8_t file[MAX_FILE]{};
    m_pixels = pixels;
    m_file = file;
    m_file_capacity = MAX_FILE;
    (void)m_mixer.Configure(aura::audio::AudioSpec{
                                aura::audio::SampleFormat::S16, 48000, 2},
                            8);
    Open(context.Argument().Empty() ? aura::kernel::lib::StringView{"/tmp/aura.bmp"} : context.Argument());
}

MediaApplication::~MediaApplication() {
    m_mixer.CloseDevice();
    delete m_sound;
    m_sound = nullptr;
}

void MediaApplication::Build(ui::NodeBuilder& root) {
    ui::NodeBuilder play = Tool(m_playing ? ui::Glyph::Pause : ui::Glyph::Play,
                                m_playing ? "Pause" : "Lecture", &MediaApplication::ToggleAudio,
                                this);
    if (m_playing) play.Primary();
    ui::NodeBuilder slideshow =
        Tool(ui::Glyph::Image, "Diaporama", &MediaApplication::ToggleSlideshow, this);
    if (m_slideshow) slideshow.Primary();
    root.Add(Toolbar().Children({
        Title("").Grow(1).Ref(m_title_widget),
        Tool(ui::Glyph::Previous, "Precedent", &MediaApplication::Previous, this),
        play,
        Tool(ui::Glyph::Next, "Suivant", &MediaApplication::Next, this),
        slideshow,
    }));
    root.Add(ui::factory::Canvas(&MediaApplication::DrawBody, nullptr, this).Grow(1));
    root.Add(Caption("").Margin(6).Ref(m_status_widget));
    UpdateStatus();
}

void MediaApplication::UpdateStatus() {
    aura::kernel::lib::BasicText<128> status;
    if (m_is_image) {
        status.AppendUnsigned(static_cast<std::uint64_t>(m_image_width));
        status.Append('x');
        status.AppendUnsigned(static_cast<std::uint64_t>(m_image_height));
        status.Append("  image ");
        status.AppendUnsigned(m_image_index + 1);
        status.Append('/');
        status.AppendUnsigned(m_image_count);
    } else if (m_audio) {
        status.Append(m_playing ? "lecture" : "pause");
        status.Append("  ");
        status.AppendUnsigned(m_wav.Info().sample_rate);
        status.Append(" Hz  ");
        status.AppendUnsigned(m_wav.RemainingMs() / 1000);
        status.Append(" s");
        if (!m_message.Empty()) {
            status.Append("  ");
            status.Append(m_message.View());
        }
    } else if (!m_message.Empty()) {
        status.Append(m_message.View());
    } else {
        status.Append("aucun media");
    }
    SetLabel(m_status_widget, status.View());
    std::size_t slash = 0;
    for (std::size_t index = 0; index < m_path.Size(); ++index) {
        if (m_path[index] == '/') slash = index + 1;
    }
    SetLabel(m_title_widget, Compact() ? m_path.View().Sub(slash, m_path.Size() - slash)
                                       : m_path.View());
    Damage();
}

void MediaApplication::DrawBody(void* context, gfx::Canvas& canvas,
                                gfx::Rect<std::int32_t> bounds,
                                const ui::Theme& theme) {
    auto* application = static_cast<MediaApplication*>(context);
    canvas.FillRect(bounds, theme.palette.background_alt);
    const gfx::Rect<std::int32_t> area = bounds.Inset(application->Compact() ? 6 : 14);
    if (application->m_is_image) {
        application->DrawImage(canvas, area, theme);
    } else if (application->m_audio) {
        application->DrawAudio(canvas, area, theme);
    } else {
        application->DrawPlaceholder(canvas, area, theme);
    }
}

void MediaApplication::Previous(void* context, ui::Widget&) {
    auto* application = static_cast<MediaApplication*>(context);
    application->m_slideshow = false;
    application->NextImage(false);
    application->UpdateStatus();
    application->Damage();
}

void MediaApplication::ToggleSlideshow(void* context, ui::Widget&) {
    auto* application = static_cast<MediaApplication*>(context);
    application->m_slideshow = !application->m_slideshow;
    application->m_last_slide = static_cast<std::uint64_t>(
        aura::kernel::sys::UptimeMs().value);
    application->RequestRebuild();
}

void MediaApplication::Next(void* context, ui::Widget&) {
    auto* application = static_cast<MediaApplication*>(context);
    application->m_slideshow = false;
    application->NextImage(true);
    application->UpdateStatus();
    application->Damage();
}

void MediaApplication::ToggleAudio(void* context, ui::Widget&) {
    static_cast<MediaApplication*>(context)->ToggleAudio();
}

void MediaApplication::ToggleAudio() {
    if (!m_audio) {
        m_message.Assign("aucun fichier WAV charge");
        UpdateStatus();
        Damage();
        return;
    }

    if (m_playing) {
        (void)m_mixer.PauseChannel(0);
        m_playing = false;
        m_message.Assign("lecture en pause");
    } else if (m_sound == nullptr || !m_mixer.OpenDevice()) {
        m_message.Assign("sortie audio indisponible");
    } else if (m_mixer.TrackPaused(0)) {
        if (m_mixer.ResumeChannel(0)) {
            m_playing = true;
            m_message.Assign("lecture reprise");
        } else {
            m_message.Assign("reprise impossible");
        }
    } else if (m_mixer.PlayChannel(0, *m_sound, 0, 20) < 0) {
        m_message.Assign("lecture audio impossible");
    } else {
        m_playing = true;
        m_message.Assign("lecture WAV (mixeur)");
    }
    RequestRebuild();
}

aura::kernel::lib::StringView MediaApplication::Extension(aura::kernel::lib::StringView path) const {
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

bool MediaApplication::CreateSample(aura::kernel::lib::StringView path) {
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
    (void)aura::kernel::sys::Invoke(
        aura::kernel::sys::Number::FileRemove,
        aura::kernel::sys::Args::Of(reinterpret_cast<std::uintptr_t>(path.Data()),
                              path.Size()));
    std::size_t offset = 0;
    while (offset < SIZE) {
        const std::size_t chunk =
            (SIZE - offset) < READ_CHUNK ? (SIZE - offset) : READ_CHUNK;
        if (!aura::kernel::sys::Invoke(
                 aura::kernel::sys::Number::FileWrite,
                 aura::kernel::sys::Args::Of(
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

void MediaApplication::Open(aura::kernel::lib::StringView path) {
    m_path.Assign(path);
    m_is_image = false;
    m_audio = false;
    m_playing = false;
    (void)m_mixer.HaltChannel(0, 0);
    m_mixer.CloseDevice();
    delete m_sound;
    m_sound = nullptr;
    m_image_width = 0;
    m_image_height = 0;
    m_message.Clear();

    const aura::kernel::lib::StringView extension = Extension(path);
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
        aura::kernel::sys::FileStat stat;
        const bool exists = aura::kernel::sys::Invoke(
                                aura::kernel::sys::Number::FileStat,
                                aura::kernel::sys::Args::Of(
                                    reinterpret_cast<std::uintptr_t>(path.Data()),
                                    path.Size(),
                                    reinterpret_cast<std::uintptr_t>(&stat)))
                                .IsOk();
        if (!exists && path == aura::kernel::lib::StringView{"/tmp/aura.bmp"}) {
            (void)CreateSample(path);
        }
        if (!LoadBmp(path)) {
            if (m_message.Empty()) m_message.Assign("image illisible");
        } else {
            m_is_image = true;
            m_message.Assign("image BMP");
        }
        ScanDirectory();
    } else if (extension == aura::kernel::lib::StringView{"wav"}) {
        if (LoadWav(path)) {
            m_audio = true;
            m_message.Assign("audio WAV PCM, lecture disponible");
        } else if (m_message.Empty()) {
            m_message.Assign("WAV illisible");
        }
    } else if (IsAudioVideo(extension)) {
        m_message.Assign("format compresse non integre (decodeur absent)");
    } else {
        m_message.Assign("format non pris en charge");
    }
    UpdateStatus();
    Damage();
}

bool MediaApplication::LoadBmp(aura::kernel::lib::StringView path) {
    aura::kernel::sys::FileStat stat;
    const auto stated = aura::kernel::sys::Invoke(
        aura::kernel::sys::Number::FileStat,
        aura::kernel::sys::Args::Of(reinterpret_cast<std::uintptr_t>(path.Data()),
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
        const auto read = aura::kernel::sys::Invoke(
            aura::kernel::sys::Number::FileRead,
            aura::kernel::sys::Args::Of(reinterpret_cast<std::uintptr_t>(path.Data()),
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

bool MediaApplication::LoadWav(aura::kernel::lib::StringView path) {
    aura::kernel::sys::FileStat stat;
    const auto stated = aura::kernel::sys::Invoke(
        aura::kernel::sys::Number::FileStat,
        aura::kernel::sys::Args::Of(reinterpret_cast<std::uintptr_t>(path.Data()),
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
        const auto read = aura::kernel::sys::Invoke(
            aura::kernel::sys::Number::FileRead,
            aura::kernel::sys::Args::Of(reinterpret_cast<std::uintptr_t>(path.Data()),
                                  path.Size(), offset,
                                  reinterpret_cast<std::uintptr_t>(m_file + offset),
                                  chunk));
        if (!read.IsOk() || read.value == 0) {
            m_message.Assign("lecture WAV impossible");
            return false;
        }
        offset += static_cast<std::uint64_t>(read.value);
    }

    if (!m_wav.Open(m_file, static_cast<std::size_t>(stat.size))) {
        m_message.Assign(m_wav.Info().error);
        return false;
    }
    delete m_sound;
    m_sound = aura::audio::Sound::LoadWav(m_file, static_cast<std::size_t>(stat.size));
    if (m_sound == nullptr) {
        m_message.Assign("WAV illisible par la bibliotheque audio");
        return false;
    }

    m_message.Assign("WAV ");
    aura::kernel::lib::BasicText<48> details;
    details.AppendUnsigned(m_wav.Info().sample_rate);
    details.Append(" Hz, ");
    details.AppendUnsigned(m_wav.Info().channels);
    details.Append(" canal(aux), ");
    details.AppendUnsigned(m_wav.Info().bits);
    details.Append(" bits");
    m_message.Append(details.View());
    return true;
}

void MediaApplication::ScanDirectory() {
    m_image_count = 0;
    m_image_index = 0;
    const aura::kernel::lib::StringView directory = m_directory.View();
    const aura::kernel::lib::StringView current = m_path.View();
    for (std::size_t index = 0; index < MAX_IMAGES; ++index) {
        aura::kernel::sys::DirectoryRecord record;
        const auto listed = aura::kernel::sys::Invoke(
            aura::kernel::sys::Number::DirectoryList,
            aura::kernel::sys::Args::Of(
                reinterpret_cast<std::uintptr_t>(directory.Data()),
                directory.Size(), index,
                reinterpret_cast<std::uintptr_t>(&record)));
        if (!listed.IsOk() || listed.value == 0) break;
        const aura::kernel::lib::StringView name{record.name};
        if (!IsImageExtension(Extension(name))) continue;
        aura::kernel::lib::BasicText<64>& slot = m_images[m_image_count];
        slot.Assign(name);
        aura::kernel::lib::BasicText<200> full;
        full.Assign(directory == aura::kernel::lib::StringView{"/"}
                        ? aura::kernel::lib::StringView{"/"}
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
    aura::kernel::lib::BasicText<200> full;
    full.Assign(m_directory.View());
    if (full[full.Size() - 1] != '/') full.Append('/');
    full.Append(m_images[m_image_index].View());
    Open(full.View());
    m_last_slide = static_cast<std::uint64_t>(aura::kernel::sys::UptimeMs().value);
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

void MediaApplication::DrawAudio(gfx::Canvas& canvas, gfx::Rect<std::int32_t> area,
                                 const ui::Theme& theme) {
    canvas.FillRoundedRect(area, 12, theme.palette.surface);
    canvas.DrawRoundedRect(area, 12, theme.palette.border);
    // Pochette generique : une tuile en degrade avec une note.
    const std::int32_t cover = area.height > 260 ? 120 : 72;
    const gfx::Rect<std::int32_t> art{area.x + 20, area.y + 20, cover, cover};
    canvas.FillRoundedRect(art, 14, gfx::Color::Rgb(0xC98BFF), gfx::Color::Rgb(0x5B21B6));
    ui::icons::Draw(canvas, ui::Glyph::Music, art.Inset(cover / 4), gfx::Color::Rgb(0xFFFFFF));
    area = gfx::Rect<std::int32_t>{area.x, art.Bottom() - 6, area.width, area.height - cover};
    canvas.DrawText(area.x + 20, area.y + 24, "Lecture audio WAV",
                    theme.palette.text);

    const auto& info = m_wav.Info();
    aura::kernel::lib::BasicText<96> format;
    format.AppendUnsigned(info.sample_rate);
    format.Append(" Hz  ");
    format.AppendUnsigned(info.channels);
    format.Append(" canal(aux)  ");
    format.AppendUnsigned(info.bits);
    format.Append(" bits");
    canvas.DrawText(area.x + 20, area.y + 50, format.View(),
                    theme.palette.text_dim);

    const std::uint32_t total_frames = m_sound != nullptr ? m_sound->Frames() : 0;
    const std::uint32_t position = m_mixer.TrackPosition(0);
    const std::uint32_t rate = m_sound != nullptr ? m_sound->Spec().sample_rate : 48000;
    const std::uint32_t remaining_ms =
        total_frames > position && rate != 0
            ? static_cast<std::uint32_t>(
                  (static_cast<std::uint64_t>(total_frames - position) * 1000) / rate)
            : 0;

    aura::kernel::lib::BasicText<96> status;
    status.Append(m_playing ? "en lecture" : "en pause");
    status.Append("  ");
    status.AppendUnsigned(remaining_ms / 1000);
    status.Append(" s restantes");
    canvas.DrawText(area.x + 20, area.y + 74, status.View(),
                    theme.palette.text_dim);

    const std::int32_t bar_width = area.width - 40;
    const gfx::Rect<std::int32_t> bar{area.x + 20, area.y + 110, bar_width, 10};
    canvas.FillRoundedRect(bar, 5, theme.palette.surface_alt);
    if (total_frames > 0 && position <= total_frames) {
        const std::int32_t progress = static_cast<std::int32_t>(
            (static_cast<std::uint64_t>(position) *
             static_cast<std::uint64_t>(bar_width)) /
            total_frames);
        if (progress > 0) {
            canvas.FillRoundedRect(gfx::Rect<std::int32_t>{bar.x, bar.y,
                                                           progress, bar.height},
                                   5, theme.palette.accent);
        }
    }

    canvas.DrawText(area.x + 20, area.y + 136, "Espace : lecture / pause",
                    theme.palette.text_dim);
}

void MediaApplication::DrawPlaceholder(gfx::Canvas& canvas, gfx::Rect<std::int32_t> area,
                                       const ui::Theme& theme) {
    const std::int32_t cx = area.x + area.width / 2;
    const std::int32_t cy = area.y + area.height / 2;
    canvas.FillCircle({cx, cy - 30}, 36, theme.palette.surface);
    ui::icons::Draw(canvas, ui::Glyph::Image, gfx::Rect<std::int32_t>{cx - 18, cy - 48, 36, 36},
                    theme.palette.text_dim);
    const aura::kernel::lib::StringView title = "Aucun media ouvert";
    canvas.DrawText(cx - gfx::Canvas::TextWidth(title) / 2, cy + 20, title, theme.palette.text);
    const aura::kernel::lib::StringView hint =
        m_message.Empty() ? aura::kernel::lib::StringView{"Ouvrez un .bmp ou un .wav depuis l'Explorateur"}
                          : m_message.View();
    canvas.DrawText(cx - gfx::Canvas::TextWidth(hint) / 2, cy + 44, hint, theme.palette.text_dim);
}

bool MediaApplication::OnEvent(const ui::Event& event) {
    if (event.type == ui::EventType::Wheel && m_image_count > 1) {
        m_slideshow = false;
        NextImage(event.wheel < 0);
        UpdateStatus();
        Damage();
        return true;
    }
    return WidgetApplication::OnEvent(event);
}

bool MediaApplication::OnShortcut(const ui::Event& event) {
    switch (static_cast<ui::Key>(event.key)) {
    case ui::Key::Space:
        ToggleAudio();
        return true;
    case ui::Key::Left:
    case ui::Key::Right:
        m_slideshow = false;
        NextImage(static_cast<ui::Key>(event.key) == ui::Key::Right);
        UpdateStatus();
        return true;
    default:
        return false;
    }
}

void MediaApplication::OnTick(std::uint64_t uptime_ms) {
    if (m_slideshow && m_image_count > 1 &&
        uptime_ms - m_last_slide >= SLIDESHOW_PERIOD_MS) {
        NextImage(true);
        UpdateStatus();
        Damage();
    }

    if (m_playing && m_audio) {
        if (!m_mixer.TrackPlaying(0)) {
            m_playing = false;
            m_message.Assign("fin de lecture");
            UpdateStatus();
            Damage();
        } else if (!m_mixer.Pump(512)) {
            m_playing = false;
            m_message.Assign("sortie audio indisponible");
            UpdateStatus();
            Damage();
        } else {
            UpdateStatus();
            Damage();
        }
    }
}

AURA_APPLICATION(media, "Multimedia", "Visionneuse BMP, diaporama et audio WAV", "bmp,wav",
                 MediaApplication);
