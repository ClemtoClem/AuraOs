#include "config/settings.hpp"

#include "config/flat_json.hpp"
#include "sys/abi.hpp"

namespace aura::config {

namespace {

    void CopyField(char* destination, std::size_t capacity, core::StringView value) {
        std::size_t length = value.Size();
        if (length >= capacity) length = capacity - 1;
        for (std::size_t index = 0; index < length; ++index) {
            destination[index] = value[index];
        }
        destination[length] = '\0';
    }

    [[nodiscard]] bool ReadTextFile(core::StringView path,
                                    core::BasicText<2048>& output) {
        kernel::sys::FileStat stat;
        const auto stated = kernel::sys::Invoke(
            kernel::sys::Number::FileStat,
            kernel::sys::Args::Of(reinterpret_cast<std::uintptr_t>(path.Data()),
                                  path.Size(),
                                  reinterpret_cast<std::uintptr_t>(&stat)));
        if (!stated.IsOk() || stat.size >= 2048) return false;
        char buffer[2048]{};
        const auto read = kernel::sys::Invoke(
            kernel::sys::Number::FileRead,
            kernel::sys::Args::Of(reinterpret_cast<std::uintptr_t>(path.Data()),
                                  path.Size(), 0,
                                  reinterpret_cast<std::uintptr_t>(buffer),
                                  stat.size));
        if (!read.IsOk()) return false;
        output.Assign(core::StringView{buffer, static_cast<std::size_t>(read.value)});
        return true;
    }

    [[nodiscard]] bool WriteTextFile(core::StringView path, core::StringView data) {
        (void)kernel::sys::Invoke(
            kernel::sys::Number::FileRemove,
            kernel::sys::Args::Of(reinterpret_cast<std::uintptr_t>(path.Data()),
                                  path.Size()));
        return kernel::sys::Invoke(
                   kernel::sys::Number::FileWrite,
                   kernel::sys::Args::Of(
                       reinterpret_cast<std::uintptr_t>(path.Data()), path.Size(), 0,
                       reinterpret_cast<std::uintptr_t>(data.Data()), data.Size(), 1))
            .IsOk();
    }

} /* namespace */

bool LoadSettings(SystemSettings& settings, core::StringView path) {
    settings = SystemSettings{};
    core::BasicText<2048> content;
    if (!ReadTextFile(path, content)) {
        return true;  // fichier absent : les valeurs par defaut restent valables
    }
    FlatJson json;
    if (!json.Parse(content.View())) {
        return false;
    }
    settings.utc = json.Boolean("utc", true);
    settings.vsync = json.Boolean("vsync", true);
    CopyField(settings.keyboard, sizeof(settings.keyboard),
              json.String("keyboard", "azerty"));
    CopyField(settings.language, sizeof(settings.language),
              json.String("language", "fr"));
    CopyField(settings.theme, sizeof(settings.theme), json.String("theme", "dark"));
    return true;
}

bool SaveSettings(const SystemSettings& settings, core::StringView path,
                  core::Text* error) {
    FlatJson json;
    (void)json.SetBoolean("utc", settings.utc);
    (void)json.SetBoolean("vsync", settings.vsync);
    (void)json.SetString("keyboard", core::StringView{settings.keyboard});
    (void)json.SetString("language", core::StringView{settings.language});
    (void)json.SetString("theme", core::StringView{settings.theme});
    core::BasicText<2048> output;
    (void)json.Save(output);
    if (!WriteTextFile(path, output.View())) {
        if (error != nullptr) error->Assign("ecriture de settings.json impossible");
        return false;
    }
    return true;
}

} /* namespace aura::config */
