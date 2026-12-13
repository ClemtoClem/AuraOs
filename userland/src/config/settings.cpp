#include "config/settings.hpp"

#include "config/flat_json.hpp"
#include "config/storage.hpp"
#include "config/timezone.hpp"
#include "gfx/font_system.hpp"
#include "memory/sync/lock_guard.hpp"
#include "memory/sync/spinlock.hpp"
#include "sys/abi.hpp"

namespace aura::config {

namespace {

    constexpr std::size_t FILE_CAPACITY = 2048;

    [[nodiscard]] bool ReadTextFile(aura::kernel::lib::StringView path,
                                    aura::kernel::lib::BasicText<FILE_CAPACITY>& output) {
        aura::kernel::sys::FileStat stat;
        const auto stated = aura::kernel::sys::Invoke(
            aura::kernel::sys::Number::FileStat,
            aura::kernel::sys::Args::Of(reinterpret_cast<std::uintptr_t>(path.Data()),
                                  path.Size(),
                                  reinterpret_cast<std::uintptr_t>(&stat)));
        if (!stated.IsOk() || stat.size >= FILE_CAPACITY) return false;
        char buffer[FILE_CAPACITY]{};
        const auto read = aura::kernel::sys::Invoke(
            aura::kernel::sys::Number::FileRead,
            aura::kernel::sys::Args::Of(reinterpret_cast<std::uintptr_t>(path.Data()),
                                  path.Size(), 0,
                                  reinterpret_cast<std::uintptr_t>(buffer),
                                  stat.size));
        if (!read.IsOk()) return false;
        output.Assign(aura::kernel::lib::StringView{buffer, static_cast<std::size_t>(read.value)});
        return true;
    }

    [[nodiscard]] bool WriteTextFile(aura::kernel::lib::StringView path, aura::kernel::lib::StringView data,
                                     aura::kernel::lib::Text* error) {
        // Le repertoire parent peut manquer au premier demarrage.
        std::size_t slash = path.Size();
        while (slash > 0 && path[slash - 1] != '/') --slash;
        if (slash > 1) (void)EnsureDirectory(path.Sub(0, slash - 1));
        return WriteAtomic(path, data, error);
    }

    // Cache partage. Le verrou protege une copie de quelques centaines
    // d'octets : il n'est jamais tenu pendant une entree/sortie.
    constinit aura::kernel::memory::Spinlock g_lock{};
    constinit SystemSettings g_current{};
    constinit std::uint32_t g_generation = 0;

    void EnsureLoaded() {
        if (__atomic_load_n(&g_generation, __ATOMIC_ACQUIRE) != 0) {
            return;
        }
        SystemSettings loaded;
        (void)LoadSettings(loaded);
        const aura::kernel::memory::LockGuard guard(g_lock);
        if (g_generation == 0) {
            g_current = loaded;
            __atomic_store_n(&g_generation, 1u, __ATOMIC_RELEASE);
        }
    }

} /* namespace */

bool LoadSettings(SystemSettings& settings, aura::kernel::lib::StringView path) {
    settings = SystemSettings{};
    aura::kernel::lib::BasicText<FILE_CAPACITY> content;
    if (!ReadTextFile(path, content)) {
        return true;  // fichier absent : les valeurs par defaut restent valables
    }
    FlatJson json;
    if (!json.Parse(content.View())) {
        return false;
    }
    settings.utc = json.Boolean("utc", true);
    settings.vsync = json.Boolean("vsync", true);
    Assign(settings.keyboard, json.String("keyboard", "azerty"));
    Assign(settings.language, json.String("language", "fr"));
    // Migration : l'ancien `utc: false` voulait dire UTC+1.
    Assign(settings.timezone, json.String("timezone", settings.utc ? "UTC" : "UTC+01:00"));
    if (!timezone::IsValid(aura::kernel::lib::StringView{settings.timezone})) Assign(settings.timezone, "UTC");
    if (aura::kernel::lib::StringView{settings.language} != aura::kernel::lib::StringView{"fr"} &&
        aura::kernel::lib::StringView{settings.language} != aura::kernel::lib::StringView{"en"}) {
        Assign(settings.language, "fr");
    }
    Assign(settings.theme, json.String("theme", "dark"));
    Assign(settings.wallpaper, json.String("wallpaper", "aurora"));
    Assign(settings.mode, json.String("mode", "auto"));
    Assign(settings.font, json.String("font", gfx::BUILTIN_FONT));
    if (!gfx::IsValidFontSpec(aura::kernel::lib::StringView{settings.font})) Assign(settings.font, gfx::BUILTIN_FONT);
    Assign(settings.font_mono, json.String("font_mono", gfx::BUILTIN_FONT));
    if (!gfx::IsValidFontSpec(aura::kernel::lib::StringView{settings.font_mono})) {
        Assign(settings.font_mono, gfx::BUILTIN_FONT);
    }
    const std::int64_t font_size = json.Integer("font_size", gfx::DEFAULT_FONT_SIZE);
    settings.font_size = font_size >= gfx::SYSTEM_FONT_MIN_SIZE && font_size <= gfx::SYSTEM_FONT_MAX_SIZE
                             ? static_cast<std::int32_t>(font_size)
                             : gfx::DEFAULT_FONT_SIZE;
    Assign(settings.display_output, json.String("display_output", "auto"));
    Assign(settings.display_mode, json.String("display_mode", "preferred"));
    Assign(settings.display_scale, json.String("display_scale", "auto"));
    Assign(settings.display_rotation, json.String("display_rotation", "normal"));
    Assign(settings.display_layout, json.String("display_layout", "extend"));
    Assign(settings.display_primary, json.String("display_primary", "auto"));
    Assign(settings.display_position, json.String("display_position", "right"));
    return true;
}

bool SaveSettings(const SystemSettings& settings, aura::kernel::lib::StringView path,
                  aura::kernel::lib::Text* error) {
    FlatJson json;
    (void)json.SetBoolean("utc", settings.utc);
    (void)json.SetBoolean("vsync", settings.vsync);
    (void)json.SetString("keyboard", aura::kernel::lib::StringView{settings.keyboard});
    (void)json.SetString("language", aura::kernel::lib::StringView{settings.language});
    (void)json.SetString("timezone", aura::kernel::lib::StringView{settings.timezone});
    (void)json.SetString("theme", aura::kernel::lib::StringView{settings.theme});
    (void)json.SetString("wallpaper", aura::kernel::lib::StringView{settings.wallpaper});
    (void)json.SetString("mode", aura::kernel::lib::StringView{settings.mode});
    (void)json.SetString("font", aura::kernel::lib::StringView{settings.font});
    (void)json.SetString("font_mono", aura::kernel::lib::StringView{settings.font_mono});
    (void)json.SetInteger("font_size", settings.font_size);
    (void)json.SetString("display_output", aura::kernel::lib::StringView{settings.display_output});
    (void)json.SetString("display_mode", aura::kernel::lib::StringView{settings.display_mode});
    (void)json.SetString("display_scale", aura::kernel::lib::StringView{settings.display_scale});
    (void)json.SetString("display_rotation", aura::kernel::lib::StringView{settings.display_rotation});
    (void)json.SetString("display_layout", aura::kernel::lib::StringView{settings.display_layout});
    (void)json.SetString("display_primary", aura::kernel::lib::StringView{settings.display_primary});
    (void)json.SetString("display_position", aura::kernel::lib::StringView{settings.display_position});
    aura::kernel::lib::BasicText<FILE_CAPACITY> output;
    (void)json.Save(output);
    if (!WriteTextFile(path, output.View(), error)) {
        return false;
    }
    return true;
}

SystemSettings Current() {
    EnsureLoaded();
    const aura::kernel::memory::LockGuard guard(g_lock);
    return g_current;
}

std::uint32_t Generation() {
    EnsureLoaded();
    return __atomic_load_n(&g_generation, __ATOMIC_ACQUIRE);
}

bool Apply(const SystemSettings& settings, aura::kernel::lib::Text* error) {
    EnsureLoaded();
    {
        const aura::kernel::memory::LockGuard guard(g_lock);
        g_current = settings;
        std::uint32_t next = g_generation + 1;
        if (next == 0) next = 1;
        __atomic_store_n(&g_generation, next, __ATOMIC_RELEASE);
    }
    return SaveSettings(settings, SETTINGS_PATH, error);
}

} /* namespace aura::config */
