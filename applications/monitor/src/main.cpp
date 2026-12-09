/**
 * @file main.cpp
 * @brief Moniteur systeme : ressources, coeurs, memoire, disques et processus.
 */

#include "app/application.hpp"

#include <new>

#include "config/settings.hpp"

#include "core/text.hpp"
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

    constexpr std::size_t MAX_PROCESSES = 32;
    constexpr std::size_t MAX_DEVICES = 32;
    constexpr std::uint64_t SAMPLE_PERIOD_MS = 500;

    struct ProcessView {
        std::uint32_t pid = 0;
        std::uint32_t state = 0;
        std::uint32_t mailbox = 0;
        char name[32]{};
    };

    struct DeviceView {
        char name[32]{};
        char compatible[64]{};
        std::uint32_t bus = 0;
        std::uint16_t vendor = 0;
        std::uint16_t device = 0;
    };

    [[nodiscard]] bool ContainsToken(core::StringView text, core::StringView token) {
        if (token.Empty() || text.Size() < token.Size()) return false;
        for (std::size_t start = 0; start + token.Size() <= text.Size(); ++start) {
            bool match = true;
            for (std::size_t index = 0; index < token.Size(); ++index) {
                char left = text[start + index];
                char right = token[index];
                if (left >= 'A' && left <= 'Z') left = static_cast<char>(left - 'A' + 'a');
                if (right >= 'A' && right <= 'Z') right = static_cast<char>(right - 'A' + 'a');
                if (left != right) {
                    match = false;
                    break;
                }
            }
            if (match) return true;
        }
        return false;
    }

    [[nodiscard]] bool IsDisk(const DeviceView& device) {
        const core::StringView name{device.name};
        const core::StringView compatible{device.compatible};
        return ContainsToken(name, core::StringView{"blk"}) ||
               ContainsToken(name, core::StringView{"disk"}) ||
               ContainsToken(name, core::StringView{"ata"}) ||
               ContainsToken(name, core::StringView{"hd"}) ||
               ContainsToken(name, core::StringView{"sd"}) ||
               ContainsToken(compatible, core::StringView{"block"}) ||
               (device.vendor == 0x1AF4 &&
                (device.device == 0x1001 || device.device == 0x1042));
    }

    [[nodiscard]] bool IsDisplay(const DeviceView& device) {
        const core::StringView name{device.name};
        const core::StringView compatible{device.compatible};
        return ContainsToken(name, core::StringView{"gpu"}) ||
               ContainsToken(name, core::StringView{"vga"}) ||
               ContainsToken(compatible, core::StringView{"display"}) ||
               ContainsToken(compatible, core::StringView{"vga"}) ||
               (device.vendor == 0x1234 && device.device == 0x1111);
    }

    class MonitorApplication final : public app::Application {
    public:
        explicit MonitorApplication(app::Context& context)
            : m_context(context), m_ui(m_arena, sizeof(m_arena), ui::Theme::Dark()) {
            config::SystemSettings settings;
            (void)config::LoadSettings(settings);
            m_theme = ui::Theme::Named(core::StringView{settings.theme});
            m_last_theme = 0;
            m_ui.SetTheme(m_theme);
            Build();
        }
        ~MonitorApplication() override = default;

        void Draw(gfx::Canvas& canvas) override;
        bool OnEvent(const ui::Event& event) override;
        void OnMessage(const kernel::proc::Message& message) override;
        void OnTick(std::uint64_t uptime_ms) override;

    private:
        void Sample(std::uint64_t now);
        void Build();
        void ApplyTheme();
        static void DrawBody(void* context, gfx::Canvas& canvas,
                             gfx::Rect<std::int32_t> bounds, const ui::Theme& theme);
        static void SelectResources(void* context, ui::Widget&);
        static void SelectProcesses(void* context, ui::Widget&);
        void DrawResources(gfx::Canvas& canvas, const ui::Theme& theme,
                           gfx::Rect<std::int32_t> area);
        void DrawProcesses(gfx::Canvas& canvas, const ui::Theme& theme,
                           gfx::Rect<std::int32_t> area);
        void DrawBar(gfx::Canvas& canvas, const ui::Theme& theme, gfx::Rect<std::int32_t> bar,
                     std::uint32_t value, std::uint32_t maximum,
                     gfx::Color color);

        app::Context& m_context;
        ui::Theme m_theme = ui::Theme::Dark();
        std::uint64_t m_last_theme = 0;
        int m_tab = 0;
        alignas(16) unsigned char m_arena[32 * 1024]{};
        ui::Ui m_ui;
        ui::Widget* m_root_widget = nullptr;
        ui::Widget* m_header_widget = nullptr;
        ui::Widget* m_resources_widget = nullptr;
        ui::Widget* m_processes_widget = nullptr;
        std::uint64_t m_last_sample = 0;
        std::uint64_t m_uptime_seconds = 0;
        kernel::sys::MemoryInfo m_memory{};
        kernel::gfx::DisplayInfo m_display{};
        kernel::sys::CpuStats m_cpu{};
        kernel::sys::CpuStats m_previous_cpu{};
        std::uint64_t m_interrupt_delta[kernel::sys::MAX_CPU_RECORDS]{};
        std::uint64_t m_switch_delta[kernel::sys::MAX_CPU_RECORDS]{};
        std::uint64_t m_max_interrupts = 1;
        std::uint64_t m_max_switches = 1;
        ProcessView m_processes[MAX_PROCESSES]{};
        std::size_t m_process_count = 0;
        DeviceView m_devices[MAX_DEVICES]{};
        std::size_t m_device_count = 0;
        bool m_have_previous = false;
    };

    [[nodiscard]] const char* ProcessStateName(std::uint32_t state) {
        switch (state) {
        case 0: return "libre";
        case 1: return "demarrage";
        case 2: return "en cours";
        case 3: return "termine";
        case 4: return "echec";
        default: return "?";
        }
    }

    [[nodiscard]] const char* BusName(std::uint32_t bus) {
        switch (bus) {
        case 0: return "racine";
        case 1: return "virtuel";
        case 2: return "plateforme";
        case 3: return "pci";
        case 4: return "virtio";
        default: return "?";
        }
    }

} /* namespace */

void MonitorApplication::Build() {
    ui::NodeBuilder root = ui::Box()
                               .Background(m_theme.palette.background)
                               .Ref(m_root_widget);
    root.Add(ui::Row()
                 .Padding(8)
                 .Gap(8)
                 .Background(m_theme.palette.surface)
                 .Ref(m_header_widget)
                 .Children({
                     ui::Text("Moniteur systeme").Grow(1),
                     ui::factory::Button("Ressources")
                         .OnClick(&MonitorApplication::SelectResources, this)
                         .Primary(true)
                         .Ref(m_resources_widget),
                     ui::factory::Button("Processus")
                         .OnClick(&MonitorApplication::SelectProcesses, this)
                         .Ref(m_processes_widget),
                 }));
    root.Add(ui::factory::Canvas(&MonitorApplication::DrawBody, nullptr, this)
                 .Grow(1));
    m_ui.Root(root);
}

void MonitorApplication::ApplyTheme() {
    m_ui.SetTheme(m_theme);
    if (m_root_widget != nullptr) {
        m_root_widget->SetBackground(m_theme.palette.background);
    }
    if (m_header_widget != nullptr) {
        m_header_widget->SetBackground(m_theme.palette.surface);
    }
    if (m_root_widget != nullptr) m_root_widget->InvalidateLayout();
}

void MonitorApplication::DrawBody(void* context, gfx::Canvas& canvas,
                                  gfx::Rect<std::int32_t> bounds,
                                  const ui::Theme& theme) {
    auto* application = static_cast<MonitorApplication*>(context);
    const gfx::Rect<std::int32_t> area = bounds.Inset(16);
    if (application->m_tab == 0) {
        application->DrawResources(canvas, theme, area);
    } else {
        application->DrawProcesses(canvas, theme, area);
    }
}

void MonitorApplication::SelectResources(void* context, ui::Widget&) {
    auto* application = static_cast<MonitorApplication*>(context);
    application->m_tab = 0;
    if (application->m_resources_widget != nullptr) {
        static_cast<ui::Button*>(application->m_resources_widget)
            ->SetPrimary(true);
    }
    if (application->m_processes_widget != nullptr) {
        static_cast<ui::Button*>(application->m_processes_widget)
            ->SetPrimary(false);
    }
    application->m_context.Damage();
}

void MonitorApplication::SelectProcesses(void* context, ui::Widget&) {
    auto* application = static_cast<MonitorApplication*>(context);
    application->m_tab = 1;
    if (application->m_resources_widget != nullptr) {
        static_cast<ui::Button*>(application->m_resources_widget)
            ->SetPrimary(false);
    }
    if (application->m_processes_widget != nullptr) {
        static_cast<ui::Button*>(application->m_processes_widget)
            ->SetPrimary(true);
    }
    application->m_context.Damage();
}

void MonitorApplication::Sample(std::uint64_t now) {
    m_last_sample = now;
    m_uptime_seconds = now / 1000;
    (void)kernel::sys::Memory(m_memory);
    (void)kernel::sys::CpuInformation(m_cpu);
    (void)kernel::sys::Display(m_display);

    m_max_interrupts = 1;
    m_max_switches = 1;
    for (std::uint32_t index = 0; index < m_cpu.count; ++index) {
        if (index >= kernel::sys::MAX_CPU_RECORDS) break;
        if (m_have_previous) {
            m_interrupt_delta[index] =
                m_cpu.interrupts[index] >= m_previous_cpu.interrupts[index]
                    ? m_cpu.interrupts[index] - m_previous_cpu.interrupts[index]
                    : 0;
            m_switch_delta[index] =
                m_cpu.switches[index] >= m_previous_cpu.switches[index]
                    ? m_cpu.switches[index] - m_previous_cpu.switches[index]
                    : 0;
        } else {
            m_interrupt_delta[index] = 0;
            m_switch_delta[index] = 0;
        }
        if (m_interrupt_delta[index] > m_max_interrupts) {
            m_max_interrupts = m_interrupt_delta[index];
        }
        if (m_switch_delta[index] > m_max_switches) {
            m_max_switches = m_switch_delta[index];
        }
    }
    m_previous_cpu = m_cpu;
    m_have_previous = true;

    m_process_count = 0;
    for (std::size_t index = 0; index < MAX_PROCESSES; ++index) {
        kernel::sys::ProcessRecord record;
        const auto listed = kernel::sys::Invoke(
            kernel::sys::Number::ProcessList,
            kernel::sys::Args::Of(index,
                                  reinterpret_cast<std::uintptr_t>(&record)));
        if (!listed.IsOk() || listed.value == 0) break;
        ProcessView& view = m_processes[m_process_count++];
        view.pid = record.pid;
        view.state = record.state;
        view.mailbox = record.mailbox;
        for (std::size_t part = 0; part < sizeof(view.name) - 1; ++part) {
            view.name[part] = record.name[part];
            if (view.name[part] == '\0') break;
        }
    }

    m_device_count = 0;
    for (std::size_t index = 0; index < MAX_DEVICES; ++index) {
        kernel::sys::DeviceRecord record;
        const auto listed = kernel::sys::Invoke(
            kernel::sys::Number::DeviceList,
            kernel::sys::Args::Of(index,
                                  reinterpret_cast<std::uintptr_t>(&record)));
        if (!listed.IsOk() || listed.value == 0) break;
        DeviceView& view = m_devices[m_device_count++];
        view.bus = record.bus;
        view.vendor = record.vendor;
        view.device = record.device;
        for (std::size_t part = 0; part < sizeof(view.name) - 1; ++part) {
            view.name[part] = record.name[part];
            if (view.name[part] == '\0') break;
        }
        for (std::size_t part = 0; part < sizeof(view.compatible) - 1; ++part) {
            view.compatible[part] = record.compatible[part];
            if (view.compatible[part] == '\0') break;
        }
    }
}

void MonitorApplication::DrawBar(gfx::Canvas& canvas, const ui::Theme& theme,
                                 gfx::Rect<std::int32_t> bar, std::uint32_t value,
                                 std::uint32_t maximum, gfx::Color color) {
    canvas.FillRoundedRect(bar, 4, theme.palette.surface_alt);
    if (maximum == 0) maximum = 1;
    std::int32_t filled = static_cast<std::int32_t>(
        (static_cast<std::uint64_t>(bar.width) * value) / maximum);
    if (filled < 0) filled = 0;
    if (filled > bar.width) filled = bar.width;
    canvas.FillRoundedRect(gfx::Rect<std::int32_t>{bar.x, bar.y, filled, bar.height}, 4, color);
}

void MonitorApplication::DrawResources(gfx::Canvas& canvas, const ui::Theme& theme,
                                       gfx::Rect<std::int32_t> area) {
    core::BasicText<64> text;

    text.Append("uptime ");
    text.AppendUnsigned(m_uptime_seconds);
    text.Append(" s   coeurs ");
    text.AppendUnsigned(m_cpu.online);
    text.Append('/');
    text.AppendUnsigned(m_cpu.count);
    canvas.DrawText(area.x, area.y, text.View(), theme.palette.text_dim);

    std::int32_t y = area.y + 24;
    canvas.DrawText(area.x, y, "CPU - interruptions par intervalle",
                    theme.palette.accent);
    y += 18;
    const std::uint32_t cores = m_cpu.count > 8 ? 8 : m_cpu.count;
    for (std::uint32_t index = 0; index < cores; ++index) {
        core::BasicText<24> label;
        label.Append("CPU");
        label.AppendUnsigned(index);
        canvas.DrawText(area.x, y + 2, label.View(), theme.palette.text_dim);
        DrawBar(canvas, theme,
                gfx::Rect<std::int32_t>{area.x + 52, y, area.width / 2, 12},
                static_cast<std::uint32_t>(m_interrupt_delta[index]),
                static_cast<std::uint32_t>(m_max_interrupts),
                theme.palette.accent);
        core::BasicText<24> switches;
        switches.AppendUnsigned(m_switch_delta[index]);
        switches.Append(" ctx");
        canvas.DrawText(area.x + 60 + area.width / 2, y, switches.View(),
                        theme.palette.text_dim);
        y += 18;
    }
    if (cores == 0) {
        canvas.DrawText(area.x, y, "aucun coeur annonce", theme.palette.text_dim);
        y += 18;
    }

    y += 8;
    canvas.DrawText(area.x, y, "Memoire", theme.palette.accent);
    y += 18;
    const std::uint64_t total_mib =
        static_cast<std::uint64_t>(m_memory.total_pages) * 4096 / (1024 * 1024);
    const std::uint64_t free_mib =
        static_cast<std::uint64_t>(m_memory.free_pages) * 4096 / (1024 * 1024);
    core::BasicText<64> memory;
    memory.AppendUnsigned(free_mib);
    memory.Append(" Mio libres / ");
    memory.AppendUnsigned(total_mib);
    memory.Append(" Mio");
    canvas.DrawText(area.x, y, memory.View(), theme.palette.text_dim);
    const std::uint32_t used = total_mib > free_mib
                                   ? static_cast<std::uint32_t>(total_mib - free_mib)
                                   : 0;
    DrawBar(canvas, theme, gfx::Rect<std::int32_t>{area.x, y + 18, area.width - 8, 12}, used,
            static_cast<std::uint32_t>(total_mib), theme.palette.success);
    y += 44;

    core::BasicText<96> gpu;
    gpu.Append("GPU / affichage : ");
    bool gpu_found = false;
    for (std::size_t index = 0; index < m_device_count; ++index) {
        if (!IsDisplay(m_devices[index])) continue;
        gpu.Append(m_devices[index].name);
        gpu.Append(" (");
        gpu.AppendUnsigned(m_devices[index].vendor, 16);
        gpu.Append(':');
        gpu.AppendUnsigned(m_devices[index].device, 16);
        gpu.Append(')');
        gpu_found = true;
        break;
    }
    if (!gpu_found) {
        gpu.Append("pilote non expose, ");
        gpu.AppendUnsigned(m_display.width);
        gpu.Append('x');
        gpu.AppendUnsigned(m_display.height);
    }
    canvas.DrawTextClipped(gfx::Rect<std::int32_t>{area.x, y, area.width, 16}, area.x, y,
                           gpu.View(), theme.palette.text_dim);
    y += 22;

    canvas.DrawText(area.x, y, "Disques", theme.palette.accent);
    y += 18;
    bool disk_found = false;
    for (std::size_t index = 0; index < m_device_count; ++index) {
        if (!IsDisk(m_devices[index])) continue;
        disk_found = true;
        core::BasicText<80> line;
        line.Append(m_devices[index].name);
        line.Append("  [");
        line.Append(BusName(m_devices[index].bus));
        line.Append("]  ");
        line.Append(m_devices[index].compatible);
        canvas.DrawTextClipped(gfx::Rect<std::int32_t>{area.x, y, area.width, 16}, area.x, y,
                               line.View(), theme.palette.text_dim);
        y += 16;
        if (y > area.Bottom() - 16) break;
    }
    if (!disk_found) {
        canvas.DrawText(area.x, y, "aucun disque bloc annonce",
                        theme.palette.text_dim);
        y += 16;
    }

    y += 8;
    canvas.DrawText(area.x, y, "Peripheriques", theme.palette.accent);
    y += 18;
    const std::int32_t rows = (area.Bottom() - y) / 16;
    for (std::size_t index = 0; index < m_device_count; ++index) {
        if (static_cast<std::int32_t>(index) >= rows) break;
        core::BasicText<80> line;
        line.Append(m_devices[index].name);
        line.Append("  [");
        line.Append(BusName(m_devices[index].bus));
        line.Append("]  ");
        line.Append(m_devices[index].compatible);
        canvas.DrawTextClipped(gfx::Rect<std::int32_t>{area.x, y, area.width, 16}, area.x, y,
                               line.View(), theme.palette.text_dim);
        y += 16;
    }
}

void MonitorApplication::DrawProcesses(gfx::Canvas& canvas, const ui::Theme& theme,
                                       gfx::Rect<std::int32_t> area) {
    core::BasicText<64> heading;
    heading.Append("Processus : ");
    heading.AppendUnsigned(m_process_count);
    canvas.DrawText(area.x, area.y, heading.View(), theme.palette.accent);

    std::int32_t y = area.y + 22;
    canvas.FillRect(gfx::Rect<std::int32_t>{area.x, y, area.width, 1}, theme.palette.border);
    y += 5;
    canvas.DrawText(area.x, y, "PID", theme.palette.text_dim);
    canvas.DrawText(area.x + 60, y, "ETAT", theme.palette.text_dim);
    canvas.DrawText(area.x + 150, y, "BOITE", theme.palette.text_dim);
    canvas.DrawText(area.x + 210, y, "NOM", theme.palette.text_dim);
    y += 18;

    const std::int32_t rows = (area.Bottom() - y) / 16;
    for (std::size_t index = 0; index < m_process_count; ++index) {
        if (static_cast<std::int32_t>(index) >= rows) break;
        const ProcessView& process = m_processes[index];
        core::BasicText<16> pid;
        pid.AppendUnsigned(process.pid);
        canvas.DrawText(area.x, y, pid.View(), theme.palette.text);
        canvas.DrawText(area.x + 60, y, ProcessStateName(process.state),
                        process.state == 4 ? theme.palette.danger
                                           : theme.palette.text_dim);
        core::BasicText<16> mailbox;
        mailbox.AppendUnsigned(process.mailbox);
        canvas.DrawText(area.x + 150, y, mailbox.View(), theme.palette.text_dim);
        canvas.DrawTextClipped(gfx::Rect<std::int32_t>{area.x + 210, y, area.width - 210, 16},
                               area.x + 210, y, core::StringView{process.name},
                               theme.palette.text);
        y += 16;
    }
}

void MonitorApplication::Draw(gfx::Canvas& canvas) {
    canvas.Clear(m_theme.palette.background);
    m_ui.Render(canvas);
}

bool MonitorApplication::OnEvent(const ui::Event& event) {
    const bool handled = m_ui.Handle(event);
    if (handled) m_context.Damage();
    return handled;
}

void MonitorApplication::OnMessage(const kernel::proc::Message& message) {
    if (message.kind == kernel::proc::MessageKind::AppEvent) {
        m_context.Resize(static_cast<std::int32_t>(message.a),
                         static_cast<std::int32_t>(message.b));
        m_context.Damage();
    } else if (message.kind == kernel::proc::MessageKind::AppClose) {
        m_context.RequestClose();
    }
}

void MonitorApplication::OnTick(std::uint64_t uptime_ms) {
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
    if (m_last_sample != 0 && uptime_ms - m_last_sample < SAMPLE_PERIOD_MS) {
        return;
    }
    Sample(uptime_ms);
    m_context.Damage();
}

namespace {

    void MonitorMain(app::Context& context) {
        alignas(MonitorApplication) static unsigned char storage[
            sizeof(MonitorApplication)]{};
        auto* application = new (static_cast<void*>(storage))
            MonitorApplication(context);
        app::Run(context, *application);
    }

} /* namespace */

APP_REGISTER(monitor) = {
    "monitor",
    "Moniteur systeme",
    "CPU, memoire, disques et processus",
    "",
    &MonitorMain,
};
