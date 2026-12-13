#include "service/display_config.hpp"

namespace aura::service::display {

namespace {

    using aura::kernel::gfx::ConnectorType;
    using aura::kernel::gfx::OutputInfo;
    using aura::kernel::gfx::Rotation;
    using aura::kernel::gfx::VideoMode;

    [[nodiscard]] bool ParseNumber(aura::kernel::lib::StringView text, std::size_t& position, std::uint32_t& value) {
        const std::size_t start = position;
        value = 0;
        while (position < text.Size() && text[position] >= '0' && text[position] <= '9') {
            value = value * 10u + static_cast<std::uint32_t>(text[position] - '0');
            if (value > 100000u) return false;
            ++position;
        }
        return position != start;
    }

    [[nodiscard]] std::size_t FindByName(const OutputInfo* outputs, std::size_t count,
                                         aura::kernel::lib::StringView name) {
        for (std::size_t index = 0; index < count; ++index) {
            if (outputs[index].connected && aura::kernel::lib::StringView{outputs[index].name} == name) return index;
        }
        return count;
    }

    [[nodiscard]] VideoMode ChooseMode(const OutputInfo& output, const VideoMode& wanted) {
        if (wanted.width == 0) return PreferredMode(output);
        const VideoMode* best = nullptr;
        std::int32_t best_delta = 0x7FFFFFFF;
        for (std::size_t index = 0; index < output.edid.mode_count; ++index) {
            const VideoMode& mode = output.edid.modes[index];
            if (mode.width != wanted.width || mode.height != wanted.height) continue;
            // Sans frequence demandee : la plus elevee.
            const std::int32_t delta = wanted.refresh == 0
                                           ? 100000 - mode.refresh
                                           : (mode.refresh > wanted.refresh ? mode.refresh - wanted.refresh
                                                                            : wanted.refresh - mode.refresh);
            if (delta < best_delta) {
                best = &mode;
                best_delta = delta;
            }
        }
        if (best != nullptr) return *best;
        // Une sortie virtuelle accepte n'importe quelle definition.
        if (output.type == ConnectorType::Virtual) {
            return VideoMode{wanted.width, wanted.height,
                             static_cast<std::uint16_t>(wanted.refresh == 0 ? 6000 : wanted.refresh), false};
        }
        return PreferredMode(output);
    }

    /// Facteur d'echelle deduit de la densite de l'ecran (EDID), en pourcents.
    [[nodiscard]] std::uint16_t AutoScale(const OutputInfo& output, const VideoMode& mode) {
        if (output.edid.width_mm >= 100) {
            const std::uint32_t dpi = (static_cast<std::uint32_t>(mode.width) * 254u) /
                                      (static_cast<std::uint32_t>(output.edid.width_mm) * 10u);
            if (dpi >= 192) return 200;
            if (dpi >= 168) return 175;
            if (dpi >= 144) return 150;
            if (dpi >= 120) return 125;
            return 100;
        }
        if (mode.width >= 3200) return 200;
        if (mode.width >= 2400) return 150;
        return 100;
    }

    struct Placement {
        std::size_t output = 0;
        VideoMode mode{};
        Rotation rotation = Rotation::Normal;
        std::uint16_t scale = 100;
        gfx::Rect<std::int32_t> logical{};
    };

    void LogicalSize(Placement& placement) {
        const bool turned = placement.rotation == Rotation::Right || placement.rotation == Rotation::Left;
        const std::int32_t width = turned ? placement.mode.height : placement.mode.width;
        const std::int32_t height = turned ? placement.mode.width : placement.mode.height;
        placement.logical.width = (width * 100) / placement.scale;
        placement.logical.height = (height * 100) / placement.scale;
    }

    void CopyName(char (&destination)[16], const char* source) {
        std::size_t index = 0;
        while (index + 1 < sizeof(destination) && source[index] != '\0') {
            destination[index] = source[index];
            ++index;
        }
        destination[index] = '\0';
    }

    [[nodiscard]] Plan Assemble(const OutputInfo* outputs, Placement* placements, std::size_t used,
                                std::size_t primary_slot, bool mirror, std::size_t capacity) {
        Plan plan{};
        // Tout doit tenir dans le tampon de composition : sinon l'echelle de
        // chaque sortie augmente d'un quart, jusqu'a ce que ce soit le cas.
        for (int attempt = 0; attempt < 12; ++attempt) {
            std::int64_t width = 0;
            std::int64_t height = 0;
            if (mirror) {
                width = placements[primary_slot].logical.width;
                height = placements[primary_slot].logical.height;
            } else {
                for (std::size_t index = 0; index < used; ++index) {
                    const auto& rect = placements[index].logical;
                    if (rect.Right() > width) width = rect.Right();
                    if (rect.Bottom() > height) height = rect.Bottom();
                }
            }
            if (width * height <= static_cast<std::int64_t>(capacity) && width > 0 && height > 0) {
                plan.canvas_width = static_cast<std::int32_t>(width);
                plan.canvas_height = static_cast<std::int32_t>(height);
                break;
            }
            // Agrandir l'echelle, puis recalculer tailles et positions.
            for (std::size_t index = 0; index < used; ++index) {
                placements[index].scale = static_cast<std::uint16_t>((placements[index].scale * 5u) / 4u);
                const gfx::Rect<std::int32_t> previous = placements[index].logical;
                LogicalSize(placements[index]);
                placements[index].logical.x = (previous.x * 4) / 5;
                placements[index].logical.y = (previous.y * 4) / 5;
            }
        }
        if (plan.canvas_width == 0) return plan;

        // Sorties physiques cote a cote dans la surface du pilote ; leur
        // disposition logique (le bureau) est independante.
        std::int32_t physical_x = 0;
        for (std::size_t index = 0; index < used; ++index) {
            const Placement& placement = placements[index];
            aura::kernel::gfx::OutputRequest& request = plan.configuration.outputs[plan.configuration.count++];
            request.output = static_cast<std::uint8_t>(placement.output);
            request.enabled = true;
            request.mode = placement.mode;
            request.rotation = placement.rotation;
            request.x = physical_x;
            request.y = 0;
            physical_x += placement.mode.width;
            const gfx::Rect<std::int32_t> source =
                mirror ? gfx::Rect<std::int32_t>{0, 0, plan.canvas_width, plan.canvas_height}
                       : placement.logical;
            request.source_x = source.x;
            request.source_y = source.y;
            request.source_width = source.width;
            request.source_height = source.height;
            if (!mirror || index == primary_slot) {
                Monitor& monitor = plan.monitors[plan.monitor_count];
                monitor.bounds = source;
                monitor.output = request.output;
                monitor.scale = placement.scale;
                CopyName(monitor.name, outputs[placement.output].name);
                if (index == primary_slot) plan.primary = plan.monitor_count;
                ++plan.monitor_count;
            }
        }
        plan.valid = true;
        return plan;
    }

    [[nodiscard]] std::size_t ChoosePrimary(const OutputInfo* outputs, std::size_t count,
                                            aura::kernel::lib::StringView wanted) {
        std::size_t primary = FindByName(outputs, count, wanted);
        if (primary < count) return primary;
        for (std::size_t index = 0; index < count; ++index) {
            if (outputs[index].connected && outputs[index].type == ConnectorType::EmbeddedDisplayPort) {
                return index;
            }
        }
        for (std::size_t index = 0; index < count; ++index) {
            if (outputs[index].connected) return index;
        }
        return count;
    }

} /* namespace */

bool ParseMode(aura::kernel::lib::StringView text, VideoMode& mode) {
    std::size_t position = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    if (!ParseNumber(text, position, width) || position >= text.Size() ||
        (text[position] != 'x' && text[position] != 'X')) {
        return false;
    }
    ++position;
    if (!ParseNumber(text, position, height)) return false;
    std::uint32_t refresh = 0;
    if (position < text.Size() && text[position] == '@') {
        ++position;
        std::uint32_t whole = 0;
        if (!ParseNumber(text, position, whole)) return false;
        refresh = whole * 100u;
        if (position < text.Size() && text[position] == '.') {
            ++position;
            std::uint32_t fraction = 0;
            const std::size_t start = position;
            if (ParseNumber(text, position, fraction)) {
                if (position - start == 1) fraction *= 10u;
                while (fraction >= 100u) fraction /= 10u;
                refresh += fraction;
            }
        }
    }
    if (position != text.Size() || width < 320 || height < 200 || width > 8192 || height > 8192) {
        return false;
    }
    mode = VideoMode{static_cast<std::uint16_t>(width), static_cast<std::uint16_t>(height),
                     static_cast<std::uint16_t>(refresh), false};
    return true;
}

std::uint16_t ParseScale(aura::kernel::lib::StringView text) {
    if (text.Empty() || text == aura::kernel::lib::StringView{"auto"}) return 0;
    std::size_t position = 0;
    std::uint32_t whole = 0;
    if (!ParseNumber(text, position, whole)) return 0;
    std::uint32_t percent = whole * 100u;
    if (position < text.Size() && text[position] == '.') {
        ++position;
        std::uint32_t fraction = 0;
        const std::size_t start = position;
        if (ParseNumber(text, position, fraction)) {
            if (position - start == 1) fraction *= 10u;
            while (fraction >= 100u) fraction /= 10u;
            percent += fraction;
        }
    } else if (position < text.Size() && text[position] == '%') {
        percent = whole;
    }
    if (percent < 50) percent = 50;
    if (percent > 400) percent = 400;
    return static_cast<std::uint16_t>(percent);
}

Rotation ParseRotation(aura::kernel::lib::StringView text) {
    if (text == aura::kernel::lib::StringView{"right"} || text == aura::kernel::lib::StringView{"90"}) return Rotation::Right;
    if (text == aura::kernel::lib::StringView{"inverted"} || text == aura::kernel::lib::StringView{"180"}) return Rotation::Inverted;
    if (text == aura::kernel::lib::StringView{"left"} || text == aura::kernel::lib::StringView{"270"}) return Rotation::Left;
    return Rotation::Normal;
}

VideoMode PreferredMode(const OutputInfo& output) {
    for (std::size_t index = 0; index < output.edid.mode_count; ++index) {
        if (output.edid.modes[index].preferred) return output.edid.modes[index];
    }
    if (output.edid.mode_count != 0) return output.edid.modes[0];
    if (output.current.width != 0) return output.current;
    return VideoMode{1024, 768, 6000, true};
}

void FormatMode(const VideoMode& mode, aura::kernel::lib::BasicText<24>& text) {
    text.Clear();
    text.AppendUnsigned(mode.width);
    text.Append('x');
    text.AppendUnsigned(mode.height);
    if (mode.refresh != 0) {
        text.Append('@');
        text.AppendUnsigned((mode.refresh + 50u) / 100u);
    }
}

Plan BuildPlan(const OutputInfo* outputs, std::size_t count, const config::SystemSettings& settings,
               std::size_t capacity) {
    if (outputs == nullptr || count == 0) return Plan{};
    const std::size_t primary = ChoosePrimary(outputs, count, aura::kernel::lib::StringView{settings.display_primary});
    if (primary >= count) return Plan{};

    const aura::kernel::lib::StringView target_name{settings.display_output};
    std::size_t target = primary;
    if (target_name != aura::kernel::lib::StringView{"auto"} && target_name != aura::kernel::lib::StringView{"primary"}) {
        const std::size_t named = FindByName(outputs, count, target_name);
        if (named < count) target = named;
    }
    const aura::kernel::lib::StringView layout{settings.display_layout};
    const bool single = layout == aura::kernel::lib::StringView{"single"};
    const bool mirror = layout == aura::kernel::lib::StringView{"mirror"};

    VideoMode wanted{};
    const bool explicit_mode = ParseMode(aura::kernel::lib::StringView{settings.display_mode}, wanted);
    const std::uint16_t explicit_scale = ParseScale(aura::kernel::lib::StringView{settings.display_scale});

    Placement placements[MAX_MONITORS]{};
    std::size_t used = 0;
    std::size_t primary_slot = 0;
    // L'ecran principal d'abord : il est a l'origine du bureau.
    for (int pass = 0; pass < 2; ++pass) {
        for (std::size_t index = 0; index < count && used < MAX_MONITORS; ++index) {
            if (!outputs[index].connected) continue;
            if ((pass == 0) != (index == primary)) continue;
            if (single && index != primary) continue;
            Placement& placement = placements[used];
            placement.output = index;
            placement.mode = index == target && explicit_mode ? ChooseMode(outputs[index], wanted)
                                                              : PreferredMode(outputs[index]);
            placement.rotation = index == target ? ParseRotation(aura::kernel::lib::StringView{settings.display_rotation})
                                                 : Rotation::Normal;
            placement.scale = index == target && explicit_scale != 0 ? explicit_scale
                                                                     : AutoScale(outputs[index], placement.mode);
            LogicalSize(placement);
            if (index == primary) primary_slot = used;
            ++used;
        }
    }

    if (!mirror && used > 1) {
        // Bureau etendu : la sortie ciblee se place par rapport a l'ecran
        // principal ; les autres s'alignent a droite de l'ensemble.
        const gfx::Rect<std::int32_t> base = placements[primary_slot].logical;
        std::int32_t right = base.Right();
        const aura::kernel::lib::StringView position{settings.display_position};
        for (std::size_t index = 0; index < used; ++index) {
            if (index == primary_slot) continue;
            gfx::Rect<std::int32_t>& rect = placements[index].logical;
            if (placements[index].output == target && target != primary) {
                if (position == aura::kernel::lib::StringView{"left"}) {
                    rect.x = base.x - rect.width;
                    rect.y = base.y;
                } else if (position == aura::kernel::lib::StringView{"above"}) {
                    rect.x = base.x;
                    rect.y = base.y - rect.height;
                } else if (position == aura::kernel::lib::StringView{"below"}) {
                    rect.x = base.x;
                    rect.y = base.Bottom();
                } else {
                    rect.x = base.Right();
                    rect.y = base.y;
                }
            } else {
                rect.x = right;
                rect.y = base.y;
            }
            if (rect.Right() > right) right = rect.Right();
        }
        // Coordonnees positives : le bureau commence en (0, 0).
        std::int32_t min_x = 0;
        std::int32_t min_y = 0;
        for (std::size_t index = 0; index < used; ++index) {
            if (placements[index].logical.x < min_x) min_x = placements[index].logical.x;
            if (placements[index].logical.y < min_y) min_y = placements[index].logical.y;
        }
        for (std::size_t index = 0; index < used; ++index) {
            placements[index].logical.x -= min_x;
            placements[index].logical.y -= min_y;
        }
    }
    return Assemble(outputs, placements, used, primary_slot, mirror && used > 1, capacity);
}

Plan PrimaryOnly(const OutputInfo* outputs, std::size_t count, std::size_t capacity) {
    config::SystemSettings defaults{};
    config::Assign(defaults.display_layout, aura::kernel::lib::StringView{"single"});
    return BuildPlan(outputs, count, defaults, capacity);
}

} /* namespace aura::service::display */
