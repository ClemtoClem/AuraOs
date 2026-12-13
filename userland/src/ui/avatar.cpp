#include "ui/avatar.hpp"

#include "config/storage.hpp"
#include "gfx/bmp.hpp"
#include "sched/runtime.hpp"

namespace aura::ui::avatar {

namespace {

    constexpr std::int32_t SIZE = 96;
    constexpr std::size_t CACHE = 4;

    struct Entry {
        char name[security::NAME_CAPACITY]{};
        std::uint32_t generation = 0;
        bool valid = false;
        std::uint32_t pixels[SIZE * SIZE]{};
    };

    constinit Entry g_cache[CACHE]{};
    constinit std::size_t g_next = 0;
    constinit bool g_taken = false;
    /// Lecture du fichier : 54 octets d'en-tete et 96x96x4.
    alignas(4) constinit std::uint8_t g_file[54 + SIZE * SIZE * 4 + 64]{};

    class Guard {
    public:
        Guard() {
            while (__atomic_exchange_n(&g_taken, true, __ATOMIC_ACQUIRE)) (void)aura::kernel::sched::Yield();
        }
        ~Guard() { __atomic_store_n(&g_taken, false, __ATOMIC_RELEASE); }
        Guard(const Guard&) = delete;
        Guard& operator=(const Guard&) = delete;
    };

    /// Image en cache, chargee au besoin. Appelant sous verrou.
    const Entry* Load(aura::kernel::lib::StringView name) {
        const std::uint32_t generation = security::Generation();
        for (Entry& entry : g_cache) {
            if (aura::kernel::lib::StringView{entry.name} == name && entry.generation == generation) {
                return entry.valid ? &entry : nullptr;
            }
        }
        Entry& entry = g_cache[g_next];
        g_next = (g_next + 1) % CACHE;
        std::size_t length = name.Size() < sizeof(entry.name) - 1 ? name.Size() : sizeof(entry.name) - 1;
        for (std::size_t index = 0; index < length; ++index) entry.name[index] = name[index];
        entry.name[length] = '\0';
        entry.generation = generation;
        entry.valid = false;
        aura::kernel::lib::BasicText<96> path;
        path.Append(security::AVATAR_DIRECTORY);
        path.Append('/');
        path.Append(name);
        path.Append(".bmp");
        std::size_t size = 0;
        if (config::ReadFile(path.View(), reinterpret_cast<char*>(g_file), sizeof(g_file), size)) {
            const gfx::Bmp::Result decoded = gfx::Bmp::Decode(g_file, size, entry.pixels, SIZE, SIZE);
            entry.valid = decoded.ok && decoded.width == SIZE && decoded.height == SIZE;
        }
        return entry.valid ? &entry : nullptr;
    }

    [[nodiscard]] std::uint32_t Initial(aura::kernel::lib::StringView label) {
        if (label.Empty()) return '?';
        std::size_t index = 0;
        std::uint32_t codepoint = gfx::DecodeUtf8(label, index);
        if (codepoint >= 'a' && codepoint <= 'z') codepoint -= 32;
        if (codepoint >= 0xE0 && codepoint <= 0xFE && codepoint != 0xF7) codepoint -= 32;  // é -> É
        return codepoint;
    }

} /* namespace */

gfx::Color PresetColor(std::size_t index) {
    constexpr std::uint32_t COLORS[PRESET_COUNT] = {0x3B82F6, 0x10B981, 0xF59E0B, 0xEF4444,
                                                    0x8B5CF6, 0xEC4899, 0x14B8A6, 0x64748B};
    return gfx::Color::Rgb(COLORS[index % PRESET_COUNT]);
}

void DrawPreset(gfx::Canvas& canvas, gfx::Rect<std::int32_t> box, std::size_t index,
                aura::kernel::lib::StringView label) {
    const std::int32_t side = box.width < box.height ? box.width : box.height;
    const gfx::Rect<std::int32_t> disc{box.x + (box.width - side) / 2, box.y + (box.height - side) / 2,
                                       side, side};
    const gfx::Color base = PresetColor(index);
    canvas.FillRoundedRect(disc, side / 2, base.Mix(gfx::Color::Rgb(0xFFFFFF), 50), base.Mix(gfx::Color::Rgb(0x000000), 60));
    aura::kernel::lib::BasicText<8> letter;
    letter.AppendCodepoint(Initial(label));
    std::int32_t scale = side / 28;
    if (scale < 1) scale = 1;
    const std::int32_t width = gfx::Canvas::TextWidth(letter.View(), scale);
    canvas.DrawText(disc.x + (side - width) / 2, disc.y + (side - gfx::Canvas::LineHeight(scale)) / 2, letter.View(),
                    gfx::Color::Rgb(0xFFFFFF), scale);
}

void Draw(gfx::Canvas& canvas, gfx::Rect<std::int32_t> box, const security::AccountInfo& account) {
    const aura::kernel::lib::StringView label{account.display[0] != '\0' ? account.display : account.name};
    if (aura::kernel::lib::StringView{account.avatar} == aura::kernel::lib::StringView{"image"}) {
        const Guard guard;
        if (const Entry* entry = Load(aura::kernel::lib::StringView{account.name})) {
            const std::int32_t side = box.width < box.height ? box.width : box.height;
            const std::int32_t left = box.x + (box.width - side) / 2;
            const std::int32_t top = box.y + (box.height - side) / 2;
            const std::int32_t radius = side / 2;
            const std::int64_t limit = static_cast<std::int64_t>(radius) * radius;
            for (std::int32_t y = 0; y < side; ++y) {
                const std::int32_t dy = y - radius;
                for (std::int32_t x = 0; x < side; ++x) {
                    const std::int32_t dx = x - radius;
                    if (static_cast<std::int64_t>(dx) * dx + static_cast<std::int64_t>(dy) * dy > limit) {
                        continue;
                    }
                    const std::uint32_t pixel = entry->pixels[(y * SIZE / side) * SIZE + (x * SIZE / side)];
                    canvas.SetPixel(left + x, top + y, gfx::Color::Rgb(pixel & 0xFFFFFFu));
                }
            }
            return;
        }
    }
    std::size_t preset = 0;
    if (account.avatar[0] == 'p' && account.avatar[6] >= '0' && account.avatar[6] <= '7') {
        preset = static_cast<std::size_t>(account.avatar[6] - '0');
    }
    DrawPreset(canvas, box, preset, label);
}

} /* namespace aura::ui::avatar */
