/**
 * @file main.cpp
 * @brief Moniteur systeme : ressources, processus et peripheriques.
 *
 * Bureau : cartes sur deux colonnes, tableau complet. Mobile : une colonne,
 * colonnes secondaires du tableau masquees. Les mesures sont prises toutes
 * les 500 ms ; l'historique des 60 dernieres alimente les courbes.
 */

#include "app/widget_application.hpp"

#include "lib/text.hpp"
#include "sys/abi.hpp"

namespace {

    namespace app = aura::app;
    namespace gfx = aura::gfx;
    namespace ui = aura::ui;
    using Rect = gfx::Rect<std::int32_t>;

    constexpr std::size_t MAX_PROCESSES = 32;
    constexpr std::size_t MAX_DEVICES = 32;
    constexpr std::size_t HISTORY = 60;
    constexpr std::uint64_t SAMPLE_PERIOD_MS = 500;
    constexpr std::int32_t ROW = 24;
    constexpr std::size_t NO_SELECTION = static_cast<std::size_t>(-1);

    /// Copie bornee d'un nom C dans un tampon de taille fixe.
    void CopyText(char* destination, std::size_t capacity, const char* source) {
        if (destination == nullptr || capacity == 0) return;
        std::size_t index = 0;
        if (source != nullptr) {
            while (source[index] != '\0' && index + 1 < capacity) {
                destination[index] = source[index];
                ++index;
            }
        }
        destination[index] = '\0';
    }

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

    [[nodiscard]] bool ContainsToken(aura::kernel::lib::StringView text, aura::kernel::lib::StringView token) {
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
        const aura::kernel::lib::StringView name{device.name};
        const aura::kernel::lib::StringView compatible{device.compatible};
        return ContainsToken(name, aura::kernel::lib::StringView{"blk"}) ||
               ContainsToken(name, aura::kernel::lib::StringView{"disk"}) ||
               ContainsToken(name, aura::kernel::lib::StringView{"ata"}) ||
               ContainsToken(name, aura::kernel::lib::StringView{"hd"}) ||
               ContainsToken(name, aura::kernel::lib::StringView{"sd"}) ||
               ContainsToken(compatible, aura::kernel::lib::StringView{"block"}) ||
               (device.vendor == 0x1AF4 &&
                (device.device == 0x1001 || device.device == 0x1042));
    }

    [[nodiscard]] bool IsDisplay(const DeviceView& device) {
        const aura::kernel::lib::StringView name{device.name};
        const aura::kernel::lib::StringView compatible{device.compatible};
        return ContainsToken(name, aura::kernel::lib::StringView{"gpu"}) ||
               ContainsToken(name, aura::kernel::lib::StringView{"vga"}) ||
               ContainsToken(compatible, aura::kernel::lib::StringView{"display"}) ||
               ContainsToken(compatible, aura::kernel::lib::StringView{"vga"}) ||
               (device.vendor == 0x1234 && device.device == 0x1111);
    }

    enum class Tab : std::uint8_t { Resources, Processes, Devices };

    class MonitorApplication final : public app::WidgetApp<16 * 1024> {
    public:
        explicit MonitorApplication(app::Context& context) : WidgetApp(context) {}
        void OnTick(std::uint64_t uptime_ms) override;

    protected:
        void Build(ui::NodeBuilder& root) override;
        bool OnEvent(const ui::Event& event) override;

    private:
        struct TabBinding {
            MonitorApplication* self = nullptr;
            Tab tab = Tab::Resources;
        };

        void Sample(std::uint64_t now);
        static void OnTab(void* context, ui::Widget&);
        static void OnStop(void* context, ui::Widget&);
        static void DrawBody(void* context, gfx::Canvas& canvas, Rect bounds,
                             const ui::Theme& theme);
        Rect DrawCard(gfx::Canvas& canvas, const ui::Theme& theme, Rect card,
                      aura::kernel::lib::StringView title, ui::Glyph glyph);
        void DrawResources(gfx::Canvas& canvas, const ui::Theme& theme, Rect area);
        void DrawProcesses(gfx::Canvas& canvas, const ui::Theme& theme, Rect area);
        void DrawDevices(gfx::Canvas& canvas, const ui::Theme& theme, Rect area);
        static void DrawBar(gfx::Canvas& canvas, const ui::Theme& theme, Rect bar,
                            std::uint64_t value, std::uint64_t maximum, gfx::Color color);
        static void DrawCurve(gfx::Canvas& canvas, const ui::Theme& theme, Rect area,
                              const std::uint8_t* values, std::size_t count, std::size_t head,
                              gfx::Color color);

        [[nodiscard]] std::size_t SelectedProcess() const;
        [[nodiscard]] std::size_t ProcessAt(gfx::Point<std::int32_t> point) const;
        void SelectProcess(std::size_t index);
        void MoveSelection(int delta);
        void StopSelected();
        void ClampScroll();
        void SetNotice(aura::kernel::lib::StringView text, bool error);

        Tab m_tab = Tab::Resources;
        TabBinding m_tab_bindings[3]{};
        std::int32_t m_scroll = 0;
        std::uint64_t m_last_sample = 0;
        std::uint64_t m_uptime_seconds = 0;
        aura::kernel::sys::MemoryInfo m_memory{};
        aura::kernel::gfx::DisplayInfo m_display{};
        aura::kernel::sys::CpuStats m_cpu{};
        aura::kernel::sys::CpuStats m_previous_cpu{};
        std::uint64_t m_interrupt_delta[aura::kernel::sys::MAX_CPU_RECORDS]{};
        std::uint64_t m_switch_delta[aura::kernel::sys::MAX_CPU_RECORDS]{};
        std::uint64_t m_max_interrupts = 1;
        std::uint64_t m_max_switches = 1;
        std::uint8_t m_memory_history[HISTORY]{};
        std::uint8_t m_activity_history[HISTORY]{};
        std::size_t m_history_head = 0;
        std::size_t m_history_count = 0;
        std::uint64_t m_peak_switches = 1;
        ProcessView m_processes[MAX_PROCESSES]{};
        std::size_t m_process_count = 0;
        DeviceView m_devices[MAX_DEVICES]{};
        std::size_t m_device_count = 0;
        bool m_have_previous = false;

        // Selection du tableau des processus. On retient le PID, pas la
        // position : un processus peut disparaitre pendant un echantillonnage.
        std::uint32_t m_selected_pid = 0;
        std::uint32_t m_stop_pending_pid = 0;
        Rect m_process_area{};
        std::int32_t m_process_rows_top = 0;
        std::int32_t m_visible_rows = 0;
        aura::kernel::lib::BasicText<112> m_notice{};
        bool m_notice_error = false;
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

void MonitorApplication::Build(ui::NodeBuilder& root) {
    static constexpr const char* LABELS[3] = {"Ressources", "Processus", "Peripheriques"};
    static constexpr ui::Glyph GLYPHS[3] = {ui::Glyph::Chart, ui::Glyph::Apps, ui::Glyph::Monitor};
    ui::NodeBuilder bar = Toolbar();
    if (!Compact()) bar.Add(Title("Moniteur systeme").Grow(1));
    for (std::size_t index = 0; index < 3; ++index) {
        m_tab_bindings[index] = TabBinding{this, static_cast<Tab>(index)};
        ui::NodeBuilder button = ui::factory::Button(LABELS[index], &MonitorApplication::OnTab,
                                                     &m_tab_bindings[index])
                                     .Icon(GLYPHS[index]);
        if (static_cast<Tab>(index) == m_tab) {
            button.Primary();
        } else {
            button.Flat();
        }
        if (Compact()) button.Grow(1);
        bar.Add(button);
    }
    if (m_tab == Tab::Processes) {
        bar.Add(ui::factory::Button(Compact() ? aura::kernel::lib::StringView{}
                                              : aura::kernel::lib::StringView{"Arreter"},
                                    &MonitorApplication::OnStop, this)
                    .Icon(ui::Glyph::Stop)
                    .Flat());
    }
    root.Add(bar);
    root.Add(ui::factory::Canvas(&MonitorApplication::DrawBody, nullptr, this).Grow(1));
}

void MonitorApplication::OnTab(void* context, ui::Widget&) {
    auto* binding = static_cast<TabBinding*>(context);
    binding->self->m_tab = binding->tab;
    binding->self->m_scroll = 0;
    binding->self->RequestRebuild();
}

void MonitorApplication::OnStop(void* context, ui::Widget&) {
    auto* self = static_cast<MonitorApplication*>(context);
    if (self != nullptr) self->StopSelected();
}

std::size_t MonitorApplication::SelectedProcess() const {
    if (m_selected_pid == 0) return NO_SELECTION;
    for (std::size_t index = 0; index < m_process_count; ++index) {
        if (m_processes[index].pid == m_selected_pid) return index;
    }
    return NO_SELECTION;
}

std::size_t MonitorApplication::ProcessAt(gfx::Point<std::int32_t> point) const {
    if (m_tab != Tab::Processes || m_process_count == 0 || m_visible_rows <= 0) {
        return NO_SELECTION;
    }
    if (point.x < m_process_area.x || point.x >= m_process_area.Right() ||
        point.y < m_process_rows_top) {
        return NO_SELECTION;
    }
    const std::int32_t row = (point.y - m_process_rows_top) / ROW;
    if (row < 0 || row >= m_visible_rows) return NO_SELECTION;
    const std::size_t index = static_cast<std::size_t>(m_scroll) +
                              static_cast<std::size_t>(row);
    return index < m_process_count ? index : NO_SELECTION;
}

void MonitorApplication::SelectProcess(std::size_t index) {
    if (index >= m_process_count) return;
    m_selected_pid = m_processes[index].pid;
    m_stop_pending_pid = 0;
    m_notice.Clear();
    m_notice_error = false;
    Damage();
}

void MonitorApplication::MoveSelection(int delta) {
    if (m_process_count == 0) return;
    std::size_t index = SelectedProcess();
    if (index == NO_SELECTION) {
        index = delta >= 0 ? 0 : m_process_count - 1;
    } else if (delta > 0) {
        if (index + 1 < m_process_count) ++index;
    } else if (index > 0) {
        --index;
    }
    m_selected_pid = m_processes[index].pid;
    m_stop_pending_pid = 0;
    m_notice.Clear();
    m_notice_error = false;

    // Garder la ligne selectionnee dans la partie visible du tableau.
    const std::int32_t visible = m_visible_rows > 0 ? m_visible_rows : 8;
    const std::int32_t selected = static_cast<std::int32_t>(index);
    if (selected < m_scroll) {
        m_scroll = selected;
    } else if (selected >= m_scroll + visible) {
        m_scroll = selected - visible + 1;
    }
    Damage();
}

void MonitorApplication::StopSelected() {
    const std::size_t index = SelectedProcess();
    if (index == NO_SELECTION) {
        SetNotice("Selectionnez d'abord un processus dans la liste.", true);
        return;
    }
    const ProcessView& process = m_processes[index];
    if (process.pid == m_stop_pending_pid) {
        SetNotice("Arret deja demande pour ce processus.", false);
        return;
    }
    const auto self = aura::kernel::sys::Invoke(
        aura::kernel::sys::Number::ProcessSelf, aura::kernel::sys::Args{});
    if (self.IsOk() && self.value != 0 &&
        static_cast<std::uint32_t>(self.value) == process.pid) {
        SetNotice("Le moniteur ne peut pas arreter son propre processus.", true);
        return;
    }

    const auto status = aura::kernel::sys::Invoke(
        aura::kernel::sys::Number::ProcessStop,
        aura::kernel::sys::Args::Of(process.pid));
    aura::kernel::lib::BasicText<112> line;
    if (status.IsOk()) {
        line.Append("Arret demande : ");
        line.Append(aura::kernel::lib::StringView{process.name});
        line.Append(" (PID ");
        line.AppendUnsigned(process.pid);
        line.Append(')');
        m_stop_pending_pid = process.pid;
        m_notice_error = false;
    } else {
        line.Append("Arret impossible : processus deja termine ou protege.");
        m_stop_pending_pid = 0;
        m_notice_error = true;
    }
    m_notice.Assign(line.View());
    Damage();
}

void MonitorApplication::ClampScroll() {
    const std::int32_t visible = m_visible_rows > 0 ? m_visible_rows : 1;
    const std::size_t count = m_tab == Tab::Processes ? m_process_count : m_device_count;
    if (count == 0) {
        m_scroll = 0;
        return;
    }
    const std::size_t visible_count = static_cast<std::size_t>(visible);
    const std::size_t maximum = count > visible_count ? count - visible_count : 0;
    if (m_scroll < 0) {
        m_scroll = 0;
    } else if (static_cast<std::size_t>(m_scroll) > maximum) {
        m_scroll = static_cast<std::int32_t>(maximum);
    }
}

void MonitorApplication::SetNotice(aura::kernel::lib::StringView text, bool error) {
    m_notice.Assign(text);
    m_notice_error = error;
    Damage();
}

bool MonitorApplication::OnEvent(const ui::Event& event) {
    if (m_tab == Tab::Processes) {
        if (event.type == ui::EventType::MouseDown &&
            (event.buttons & ui::LEFT) != 0) {
            const std::size_t index = ProcessAt(event.position);
            if (index != NO_SELECTION) {
                SelectProcess(index);
                return true;
            }
        }
        if (event.type == ui::EventType::KeyDown) {
            if (event.key == static_cast<std::uint32_t>(ui::Key::Down)) {
                MoveSelection(1);
                return true;
            }
            if (event.key == static_cast<std::uint32_t>(ui::Key::Up)) {
                MoveSelection(-1);
                return true;
            }
            if (event.key == static_cast<std::uint32_t>(ui::Key::Delete)) {
                StopSelected();
                return true;
            }
        }
    }
    if (event.type == ui::EventType::Wheel && m_tab != Tab::Resources) {
        m_scroll -= event.wheel;
        if (m_scroll < 0) m_scroll = 0;
        ClampScroll();
        Damage();
        return true;
    }
    return WidgetApplication::OnEvent(event);
}

void MonitorApplication::Sample(std::uint64_t now) {
    m_last_sample = now;
    m_uptime_seconds = now / 1000;
    (void)aura::kernel::sys::Memory(m_memory);
    (void)aura::kernel::sys::CpuInformation(m_cpu);
    (void)aura::kernel::sys::Display(m_display);

    m_max_interrupts = 1;
    m_max_switches = 1;
    for (std::uint32_t index = 0; index < m_cpu.count; ++index) {
        if (index >= aura::kernel::sys::MAX_CPU_RECORDS) break;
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

    // Historique circulaire : memoire occupee et activite d'ordonnancement.
    std::uint64_t switches = 0;
    for (std::uint32_t index = 0; index < m_cpu.count && index < aura::kernel::sys::MAX_CPU_RECORDS;
         ++index) {
        switches += m_switch_delta[index];
    }
    if (switches > m_peak_switches) m_peak_switches = switches;
    const std::uint64_t total = m_memory.total_pages != 0 ? m_memory.total_pages : 1;
    const std::uint64_t used = total > m_memory.free_pages ? total - m_memory.free_pages : 0;
    m_memory_history[m_history_head] = static_cast<std::uint8_t>((used * 100u) / total);
    m_activity_history[m_history_head] =
        static_cast<std::uint8_t>((switches * 100u) / m_peak_switches);
    m_history_head = (m_history_head + 1) % HISTORY;
    if (m_history_count < HISTORY) ++m_history_count;

    m_process_count = 0;
    for (std::size_t index = 0; index < MAX_PROCESSES; ++index) {
        aura::kernel::sys::ProcessRecord record;
        const auto listed = aura::kernel::sys::Invoke(
            aura::kernel::sys::Number::ProcessList,
            aura::kernel::sys::Args::Of(index,
                                  reinterpret_cast<std::uintptr_t>(&record)));
        if (!listed.IsOk() || listed.value == 0) break;
        ProcessView& view = m_processes[m_process_count++];
        view.pid = record.pid;
        view.state = record.state;
        view.mailbox = record.mailbox;
        // Les applications ont un nom lisible dans leur descripteur ; les
        // services n'en ont pas et gardent le nom du processus noyau.
        const app::Descriptor* descriptor =
            app::DescriptorOf(aura::kernel::proc::Pid{record.pid});
        CopyText(view.name, sizeof(view.name),
                 descriptor != nullptr ? descriptor->name : record.name);
    }

    // Un processus arrete ou ferme disparait de l'instantane : la selection
    // ne doit pas rester accrochee a une ligne qui n'existe plus.
    if (m_selected_pid != 0) {
        bool found = false;
        for (std::size_t index = 0; index < m_process_count; ++index) {
            if (m_processes[index].pid == m_selected_pid) {
                found = true;
                break;
            }
        }
        if (!found) {
            if (m_stop_pending_pid == m_selected_pid) {
                m_notice.Assign("Processus arrete.");
                m_notice_error = false;
            } else {
                m_notice.Clear();
                m_notice_error = false;
            }
            m_selected_pid = 0;
            m_stop_pending_pid = 0;
        }
    }

    m_device_count = 0;
    for (std::size_t index = 0; index < MAX_DEVICES; ++index) {
        aura::kernel::sys::DeviceRecord record;
        const auto listed = aura::kernel::sys::Invoke(
            aura::kernel::sys::Number::DeviceList,
            aura::kernel::sys::Args::Of(index,
                                  reinterpret_cast<std::uintptr_t>(&record)));
        if (!listed.IsOk() || listed.value == 0) break;
        DeviceView& view = m_devices[m_device_count++];
        view.bus = record.bus;
        view.vendor = record.vendor;
        view.device = record.device;
        CopyText(view.name, sizeof(view.name), record.name);
        CopyText(view.compatible, sizeof(view.compatible), record.compatible);
    }
    ClampScroll();
}

void MonitorApplication::DrawBar(gfx::Canvas& canvas, const ui::Theme& theme, Rect bar,
                                 std::uint64_t value, std::uint64_t maximum, gfx::Color color) {
    canvas.FillRoundedRect(bar, bar.height / 2, theme.palette.track);
    if (maximum == 0) maximum = 1;
    auto filled = static_cast<std::int32_t>((static_cast<std::uint64_t>(bar.width) * value) / maximum);
    if (filled > bar.width) filled = bar.width;
    if (filled > 0) {
        canvas.FillRoundedRect(Rect{bar.x, bar.y, filled < bar.height ? bar.height : filled,
                                    bar.height},
                               bar.height / 2, color);
    }
}

void MonitorApplication::DrawCurve(gfx::Canvas& canvas, const ui::Theme& theme, Rect area,
                                   const std::uint8_t* values, std::size_t count,
                                   std::size_t head, gfx::Color color) {
    canvas.FillRoundedRect(area, 6, theme.palette.background_alt);
    for (std::int32_t grid = 1; grid < 4; ++grid) {
        canvas.FillRect(Rect{area.x + 4, area.y + (area.height * grid) / 4, area.width - 8, 1},
                        theme.palette.border.WithAlpha(90));
    }
    if (count < 2) return;
    const auto step = static_cast<std::int32_t>(HISTORY - 1);
    gfx::Point<std::int32_t> previous{};
    for (std::size_t index = 0; index < count; ++index) {
        const std::size_t sample = (head + HISTORY - count + index) % HISTORY;
        const std::int32_t x = area.x + 4 +
                               ((area.width - 8) * static_cast<std::int32_t>(HISTORY - count + index)) /
                                   step;
        const std::int32_t y = area.Bottom() - 4 - ((area.height - 8) * values[sample]) / 100;
        // Aire sous la courbe, puis le trait.
        canvas.FillRect(Rect{x, y, 2, area.Bottom() - 4 - y}, color.WithAlpha(50));
        if (index != 0) canvas.DrawLine(previous, {x, y}, color, 2);
        previous = {x, y};
    }
}

Rect MonitorApplication::DrawCard(gfx::Canvas& canvas, const ui::Theme& theme, Rect card,
                                  aura::kernel::lib::StringView title, ui::Glyph glyph) {
    canvas.FillRoundedRect(card, 10, theme.palette.surface);
    canvas.DrawRoundedRect(card, 10, theme.palette.border.WithAlpha(160));
    ui::icons::Draw(canvas, glyph, Rect{card.x + 14, card.y + 12, 18, 18}, theme.palette.accent);
    canvas.DrawText(card.x + 42, card.y + 13, title, theme.palette.text);
    canvas.DrawText(card.x + 43, card.y + 13, title, theme.palette.text);
    return Rect{card.x + 14, card.y + 42, card.width - 28, card.height - 54};
}

void MonitorApplication::DrawResources(gfx::Canvas& canvas, const ui::Theme& theme, Rect area) {
    const bool two_columns = !Compact() && area.width >= 640;
    const std::int32_t gap = 12;
    const std::int32_t column = two_columns ? (area.width - gap) / 2 : area.width;
    const std::int32_t cores = static_cast<std::int32_t>(m_cpu.count > 8 ? 8 : m_cpu.count);

    // --- Processeur ---
    const std::int32_t cpu_height = 42 + 76 + cores * 22 + 16;
    Rect inner = DrawCard(canvas, theme, Rect{area.x, area.y, column, cpu_height}, "Processeur",
                          ui::Glyph::Chart);
    aura::kernel::lib::BasicText<64> summary;
    summary.AppendUnsigned(m_cpu.online);
    summary.Append('/');
    summary.AppendUnsigned(m_cpu.count);
    summary.Append(" coeurs en ligne - activite");
    canvas.DrawText(inner.x, inner.y, summary.View(), theme.palette.text_dim);
    DrawCurve(canvas, theme, Rect{inner.x, inner.y + 20, inner.width, 48}, m_activity_history,
              m_history_count, m_history_head, theme.palette.accent);
    std::int32_t y = inner.y + 78;
    for (std::int32_t index = 0; index < cores; ++index, y += 22) {
        aura::kernel::lib::BasicText<16> label;
        label.Append("CPU");
        label.AppendUnsigned(static_cast<std::uint32_t>(index));
        canvas.DrawText(inner.x, y, label.View(), theme.palette.text_dim);
        DrawBar(canvas, theme, Rect{inner.x + 48, y + 4, inner.width - 140, 8},
                m_switch_delta[index], m_max_switches, theme.palette.accent);
        aura::kernel::lib::BasicText<24> switches;
        switches.AppendUnsigned(m_switch_delta[index]);
        switches.Append(" ctx");
        canvas.DrawText(inner.Right() - 80, y, switches.View(), theme.palette.text_dim);
    }

    // --- Memoire ---
    const Rect memory_card = two_columns ? Rect{area.x + column + gap, area.y, column, cpu_height}
                                         : Rect{area.x, area.y + cpu_height + gap, column, 200};
    inner = DrawCard(canvas, theme, memory_card, "Memoire", ui::Glyph::Archive);
    const std::uint64_t total_mib = m_memory.total_pages * 4096 / (1024 * 1024);
    const std::uint64_t free_mib = m_memory.free_pages * 4096 / (1024 * 1024);
    const std::uint64_t used_mib = total_mib > free_mib ? total_mib - free_mib : 0;
    const std::uint64_t percent = total_mib != 0 ? (used_mib * 100u) / total_mib : 0;
    const std::int32_t radius = 44;
    const gfx::Point<std::int32_t> center{inner.x + radius + 4, inner.y + radius + 4};
    canvas.DrawCircle(center, radius, theme.palette.track, 8);
    canvas.DrawArc(center, radius - 4, 768,
                   768 + static_cast<std::int32_t>((percent * 1024u) / 100u),
                   percent > 80 ? theme.palette.warning : theme.palette.success, 8);
    aura::kernel::lib::BasicText<16> label;
    label.AppendUnsigned(percent);
    label.Append('%');
    canvas.DrawText(center.x - gfx::Canvas::TextWidth(label.View()) / 2, center.y - 8, label.View(),
                    theme.palette.text);
    const std::int32_t text_x = inner.x + radius * 2 + 24;
    aura::kernel::lib::BasicText<48> line;
    line.AppendUnsigned(used_mib);
    line.Append(" Mio utilises");
    canvas.DrawText(text_x, inner.y + 18, line.View(), theme.palette.text);
    line.Clear();
    line.AppendUnsigned(free_mib);
    line.Append(" Mio libres / ");
    line.AppendUnsigned(total_mib);
    canvas.DrawText(text_x, inner.y + 40, line.View(), theme.palette.text_dim);
    line.Clear();
    line.Append("tas noyau : ");
    line.AppendUnsigned(m_memory.heap_used_bytes / 1024);
    line.Append(" Kio");
    canvas.DrawText(text_x, inner.y + 62, line.View(), theme.palette.text_dim);
    if (inner.height > 140) {
        DrawCurve(canvas, theme, Rect{inner.x, inner.y + 110, inner.width, inner.height - 112},
                  m_memory_history, m_history_count, m_history_head, theme.palette.success);
    }

    // --- Systeme ---
    const std::int32_t top = memory_card.Bottom() > area.y + cpu_height ? memory_card.Bottom()
                                                                         : area.y + cpu_height;
    inner = DrawCard(canvas, theme, Rect{area.x, top + gap, area.width, 132}, "Systeme",
                     ui::Glyph::Info);
    line.Clear();
    line.Append("En marche depuis ");
    line.AppendUnsigned(m_uptime_seconds / 3600);
    line.Append(" h ");
    line.AppendUnsigned((m_uptime_seconds / 60) % 60);
    line.Append(" min ");
    line.AppendUnsigned(m_uptime_seconds % 60);
    line.Append(" s");
    canvas.DrawText(inner.x, inner.y, line.View(), theme.palette.text);
    aura::kernel::lib::BasicText<96> display;
    display.Append("Affichage ");
    display.AppendUnsigned(m_display.width);
    display.Append('x');
    display.AppendUnsigned(m_display.height);
    for (std::size_t index = 0; index < m_device_count; ++index) {
        if (!IsDisplay(m_devices[index])) continue;
        display.Append(" - ");
        display.Append(m_devices[index].name);
        break;
    }
    canvas.DrawTextClipped(Rect{inner.x, inner.y + 22, inner.width, 16}, inner.x, inner.y + 22,
                           display.View(), theme.palette.text_dim);
    aura::kernel::lib::BasicText<96> disks;
    disks.Append("Disques :");
    bool found = false;
    for (std::size_t index = 0; index < m_device_count; ++index) {
        if (!IsDisk(m_devices[index])) continue;
        disks.Append(' ');
        disks.Append(m_devices[index].name);
        found = true;
    }
    if (!found) disks.Append(" aucun");
    canvas.DrawTextClipped(Rect{inner.x, inner.y + 44, inner.width, 16}, inner.x, inner.y + 44,
                           disks.View(), theme.palette.text_dim);
    line.Clear();
    line.AppendUnsigned(m_process_count);
    line.Append(" processus, ");
    line.AppendUnsigned(m_device_count);
    line.Append(" peripheriques");
    canvas.DrawText(inner.x, inner.y + 66, line.View(), theme.palette.text_dim);
}

void MonitorApplication::DrawProcesses(gfx::Canvas& canvas, const ui::Theme& theme, Rect area) {
    const bool wide = !Compact();
    canvas.FillRoundedRect(area, 10, theme.palette.surface);
    m_process_area = area;

    std::int32_t y = area.y + 8;
    const std::int32_t name_x = area.x + (wide ? 260 : 150);
    canvas.DrawText(area.x + 14, y + 4, "PID", theme.palette.text_dim);
    canvas.DrawText(area.x + 80, y + 4, "Etat", theme.palette.text_dim);
    if (wide) canvas.DrawText(area.x + 190, y + 4, "Boite", theme.palette.text_dim);
    canvas.DrawText(name_x, y + 4, "Nom", theme.palette.text_dim);
    y += ROW + 4;
    m_process_rows_top = y;
    canvas.FillRect(Rect{area.x + 8, y - 4, area.width - 16, 1}, theme.palette.border);

    // Une ligne de pied reste visible : elle indique la selection et le
    // raccourci d'arret, sans jamais recouvrir la derniere ligne du tableau.
    constexpr std::int32_t FOOTER_HEIGHT = 34;
    const std::int32_t rows_bottom = area.Bottom() - FOOTER_HEIGHT;
    std::int32_t visible = (rows_bottom - y) / ROW;
    if (visible < 0) visible = 0;
    m_visible_rows = visible;

    if (m_process_count == 0) {
        m_scroll = 0;
    } else {
        const std::size_t visible_count = static_cast<std::size_t>(visible);
        const std::size_t maximum = m_process_count > visible_count
                                        ? m_process_count - visible_count
                                        : 0;
        if (m_scroll < 0) m_scroll = 0;
        if (static_cast<std::size_t>(m_scroll) > maximum) {
            m_scroll = static_cast<std::int32_t>(maximum);
        }
    }

    const std::size_t selected = SelectedProcess();
    const auto first = static_cast<std::size_t>(m_scroll);
    std::int32_t row = 0;
    for (std::size_t index = first;
         index < m_process_count && row < visible;
         ++index, ++row, y += ROW) {
        const ProcessView& process = m_processes[index];
        const bool is_selected = index == selected;
        if (is_selected) {
            canvas.FillRoundedRect(Rect{area.x + 8, y - 2, area.width - 16, ROW}, 5,
                                   theme.palette.selection);
            canvas.FillRect(Rect{area.x + 8, y - 2, 3, ROW}, theme.palette.accent);
        } else if (((index - first) & 1u) != 0) {
            canvas.FillRect(Rect{area.x + 8, y - 2, area.width - 16, ROW},
                            theme.palette.surface_alt);
        }
        aura::kernel::lib::BasicText<16> text;
        text.AppendUnsigned(process.pid);
        canvas.DrawText(area.x + 14, y + 2, text.View(), theme.palette.text);
        const gfx::Color chip = process.state == 2   ? theme.palette.success
                                : process.state == 4 ? theme.palette.danger
                                                     : theme.palette.text_dim;
        const aura::kernel::lib::StringView state = ProcessStateName(process.state);
        canvas.FillRoundedRect(Rect{area.x + 76, y, gfx::Canvas::TextWidth(state) + 14, 20}, 10,
                               chip.WithAlpha(40));
        canvas.DrawText(area.x + 83, y + 2, state, chip);
        if (wide) {
            text.Clear();
            text.AppendUnsigned(process.mailbox);
            canvas.DrawText(area.x + 190, y + 2, text.View(), theme.palette.text_dim);
        }
        canvas.DrawTextClipped(Rect{name_x, y, area.Right() - name_x - 8, ROW}, name_x, y + 2,
                               aura::kernel::lib::StringView{process.name}, theme.palette.text);
    }

    // Pied de tableau : etat de la selection ou derniere action.
    const std::int32_t footer_y = area.Bottom() - FOOTER_HEIGHT + 6;
    canvas.FillRect(Rect{area.x + 8, footer_y - 6, area.width - 16, 1},
                    theme.palette.border.WithAlpha(140));
    if (!m_notice.Empty()) {
        canvas.DrawTextClipped(Rect{area.x + 14, footer_y, area.width - 28, 18},
                               area.x + 14, footer_y, m_notice.View(),
                               m_notice_error ? theme.palette.danger
                                              : theme.palette.text_dim);
    } else if (selected != NO_SELECTION) {
        aura::kernel::lib::BasicText<112> line;
        line.Append("Selection : ");
        line.Append(aura::kernel::lib::StringView{m_processes[selected].name});
        line.Append(" (PID ");
        line.AppendUnsigned(m_processes[selected].pid);
        line.Append(") - Suppr ou bouton Arreter");
        canvas.DrawTextClipped(Rect{area.x + 14, footer_y, area.width - 28, 18},
                               area.x + 14, footer_y, line.View(),
                               theme.palette.text_dim);
    } else {
        canvas.DrawText(area.x + 14, footer_y,
                        "Cliquez sur un processus, puis Arreter.", theme.palette.text_dim);
    }
}

void MonitorApplication::DrawDevices(gfx::Canvas& canvas, const ui::Theme& theme, Rect area) {
    canvas.FillRoundedRect(area, 10, theme.palette.surface);
    m_visible_rows = (area.height - 20) / 44;
    if (m_visible_rows < 0) m_visible_rows = 0;
    if (m_device_count == 0) {
        m_scroll = 0;
    } else {
        const std::size_t visible_count = static_cast<std::size_t>(m_visible_rows);
        const std::size_t maximum = m_device_count > visible_count
                                        ? m_device_count - visible_count
                                        : 0;
        if (m_scroll < 0) m_scroll = 0;
        if (static_cast<std::size_t>(m_scroll) > maximum) {
            m_scroll = static_cast<std::int32_t>(maximum);
        }
    }
    std::int32_t y = area.y + 10;
    for (std::size_t index = static_cast<std::size_t>(m_scroll); index < m_device_count; ++index) {
        if (y + 40 > area.Bottom()) break;
        const DeviceView& device = m_devices[index];
        const ui::Glyph glyph = IsDisk(device)      ? ui::Glyph::Save
                                : IsDisplay(device) ? ui::Glyph::Monitor
                                                    : ui::Glyph::Gear;
        ui::icons::Draw(canvas, glyph, Rect{area.x + 14, y + 8, 20, 20}, theme.palette.accent);
        canvas.DrawText(area.x + 48, y + 2, aura::kernel::lib::StringView{device.name}, theme.palette.text);
        aura::kernel::lib::BasicText<96> detail;
        detail.Append(BusName(device.bus));
        if (device.vendor != 0) {
            detail.Append("  ");
            detail.AppendUnsigned(device.vendor, 16);
            detail.Append(':');
            detail.AppendUnsigned(device.device, 16);
        }
        detail.Append("  ");
        detail.Append(device.compatible);
        canvas.DrawTextClipped(Rect{area.x + 48, y + 18, area.width - 60, 16}, area.x + 48, y + 20,
                               detail.View(), theme.palette.text_dim);
        y += 44;
        canvas.FillRect(Rect{area.x + 48, y - 4, area.width - 60, 1}, theme.palette.border.WithAlpha(120));
    }
}

void MonitorApplication::DrawBody(void* context, gfx::Canvas& canvas, Rect bounds,
                                  const ui::Theme& theme) {
    auto* self = static_cast<MonitorApplication*>(context);
    const Rect area = bounds.Inset(self->Compact() ? 8 : 14);
    switch (self->m_tab) {
    case Tab::Resources: self->DrawResources(canvas, theme, area); break;
    case Tab::Processes: self->DrawProcesses(canvas, theme, area); break;
    case Tab::Devices: self->DrawDevices(canvas, theme, area); break;
    }
}

void MonitorApplication::OnTick(std::uint64_t uptime_ms) {
    if (m_last_sample != 0 && uptime_ms - m_last_sample < SAMPLE_PERIOD_MS) return;
    Sample(uptime_ms);
    Damage();
}

AURA_APPLICATION(monitor, "Moniteur systeme", "CPU, memoire, disques et processus", "",
                 MonitorApplication);
