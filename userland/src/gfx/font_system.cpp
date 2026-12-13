#include "gfx/font_system.hpp"

#include "gfx/font_assets.hpp"
#include "kernel/memory.hpp"
#include "memory/sync/spinlock.hpp"
#include "sys/abi.hpp"

namespace aura::gfx {

namespace {

    struct RoleState {
        Font* font = nullptr;  ///< nul : police intégrée
        std::int32_t size = DEFAULT_FONT_SIZE;
        aura::kernel::lib::BasicText<FONT_SPEC_CAPACITY> spec{};
    };

    constinit aura::kernel::memory::Spinlock g_lock{};
    RoleState g_roles[FONT_ROLE_COUNT]{};
    std::uint32_t g_generation = 1;

    [[nodiscard]] std::int32_t ClampSystemSize(std::int32_t size) {
        if (size < SYSTEM_FONT_MIN_SIZE) return SYSTEM_FONT_MIN_SIZE;
        if (size > SYSTEM_FONT_MAX_SIZE) return SYSTEM_FONT_MAX_SIZE;
        return size;
    }

    [[nodiscard]] char Lower(char character) {
        return character >= 'A' && character <= 'Z' ? static_cast<char>(character - 'A' + 'a')
                                                    : character;
    }

    [[nodiscard]] bool EndsWithNoCase(aura::kernel::lib::StringView text,
                                      aura::kernel::lib::StringView suffix) {
        if (suffix.Size() > text.Size()) return false;
        const std::size_t offset = text.Size() - suffix.Size();
        for (std::size_t index = 0; index < suffix.Size(); ++index) {
            if (Lower(text[offset + index]) != suffix[index]) return false;
        }
        return true;
    }

    [[nodiscard]] bool IsBuiltin(aura::kernel::lib::StringView spec) {
        return spec.Empty() || spec == aura::kernel::lib::StringView{BUILTIN_FONT};
    }

    [[nodiscard]] const FontAsset* FindAsset(aura::kernel::lib::StringView name) {
        for (std::size_t index = 0; index < FONT_ASSET_COUNT; ++index) {
            if (aura::kernel::lib::StringView{FONT_ASSETS[index].name} == name) {
                return &FONT_ASSETS[index];
            }
        }
        return nullptr;
    }

    void Destroy(Font* font) {
        if (font == nullptr) return;
        font->Release();
        free(font);
    }

} /* namespace */

FontLease::FontLease(FontRole role) {
    g_lock.Lock();
    const RoleState& state = g_roles[static_cast<std::size_t>(role) % FONT_ROLE_COUNT];
    m_font = state.font != nullptr ? state.font : &Font::Builtin();
    m_size = state.size > 0 ? state.size : DEFAULT_FONT_SIZE;
}

FontLease::~FontLease() { g_lock.Unlock(); }

std::int32_t FontLease::Size(std::int32_t scale) const {
    if (scale < 1) scale = 1;
    const std::int32_t size = m_size * scale;
    return size > FONT_MAX_SIZE ? FONT_MAX_SIZE : size;
}

bool HasFontExtension(aura::kernel::lib::StringView name) {
    return EndsWithNoCase(name, ".ttf") || EndsWithNoCase(name, ".otf") ||
           EndsWithNoCase(name, ".ttc") || EndsWithNoCase(name, ".psf") ||
           EndsWithNoCase(name, ".psf.gz") || EndsWithNoCase(name, ".psfu") ||
           EndsWithNoCase(name, ".psfu.gz");
}

bool IsValidFontSpec(aura::kernel::lib::StringView spec) {
    if (spec.Empty() || spec.Size() >= FONT_SPEC_CAPACITY) return false;
    if (IsBuiltin(spec)) return true;
    bool has_slash = false;
    for (std::size_t index = 0; index < spec.Size(); ++index) {
        const char character = spec[index];
        const bool allowed = (character >= 'a' && character <= 'z') ||
                             (character >= 'A' && character <= 'Z') ||
                             (character >= '0' && character <= '9') || character == '.' ||
                             character == '_' || character == '-' || character == '+' ||
                             character == '/';
        if (!allowed) return false;
        if (character == '/') has_slash = true;
        if (character == '.' && index + 1 < spec.Size() && spec[index + 1] == '.') return false;
    }
    // Un nom simple, ou un chemin absolu : jamais de chemin relatif ambigu.
    if (has_slash && spec[0] != '/') return false;
    return spec[spec.Size() - 1] != '/';
}

FontError OpenFont(aura::kernel::lib::StringView spec, Font& font) {
    if (!IsValidFontSpec(spec) || IsBuiltin(spec)) return FontError::NotFound;
    if (spec[0] == '/') return font.LoadFile(spec);
    if (const FontAsset* asset = FindAsset(spec)) {
        return font.Load(asset->data, asset->Size(), false);
    }
    aura::kernel::lib::BasicText<FONT_SPEC_CAPACITY + 24> path;
    path.Append(USER_FONT_DIRECTORY);
    path.Append('/');
    path.Append(spec);
    if (path.IsTruncated()) return FontError::NotFound;
    return font.LoadFile(path.View());
}

FontError SetSystemFont(FontRole role, aura::kernel::lib::StringView spec, std::int32_t size) {
    if (!IsValidFontSpec(spec)) return FontError::NotFound;
    Font* loaded = nullptr;
    if (!IsBuiltin(spec)) {
        auto* font = static_cast<Font*>(malloc(sizeof(Font)));
        if (font == nullptr) return FontError::OutOfMemory;
        new (static_cast<void*>(font)) Font();
        const FontError error = OpenFont(spec, *font);
        if (error != FontError::None) {
            Destroy(font);
            return error;
        }
        loaded = font;
    }

    Font* previous = nullptr;
    {
        g_lock.Lock();
        RoleState& state = g_roles[static_cast<std::size_t>(role) % FONT_ROLE_COUNT];
        previous = state.font;
        state.font = loaded;
        state.size = ClampSystemSize(size);
        state.spec.Assign(IsBuiltin(spec) ? aura::kernel::lib::StringView{BUILTIN_FONT} : spec);
        __atomic_add_fetch(&g_generation, 1u, __ATOMIC_RELEASE);
        g_lock.Unlock();
    }
    // Plus personne ne peut tenir l'ancienne police : tout tracé la prend
    // sous le verrou, que nous venons de relâcher après l'échange.
    Destroy(previous);
    return FontError::None;
}

std::int32_t SystemFontSize(FontRole role) {
    g_lock.Lock();
    const std::int32_t size = g_roles[static_cast<std::size_t>(role) % FONT_ROLE_COUNT].size;
    g_lock.Unlock();
    return size > 0 ? size : DEFAULT_FONT_SIZE;
}

void SystemFontSpec(FontRole role, aura::kernel::lib::BasicText<FONT_SPEC_CAPACITY>& spec) {
    g_lock.Lock();
    const RoleState& state = g_roles[static_cast<std::size_t>(role) % FONT_ROLE_COUNT];
    if (state.spec.Empty()) {
        spec.Assign(BUILTIN_FONT);
    } else {
        spec.Assign(state.spec.View());
    }
    g_lock.Unlock();
}

std::uint32_t FontGeneration() { return __atomic_load_n(&g_generation, __ATOMIC_ACQUIRE); }

std::size_t ListFonts(FontEntry* entries, std::size_t capacity) {
    namespace sys = aura::kernel::sys;
    std::size_t count = 0;
    const auto add = [&](aura::kernel::lib::StringView name, bool embedded) {
        if (count >= capacity || name.Size() >= sizeof(entries[0].name)) return;
        for (std::size_t index = 0; index < count; ++index) {
            if (aura::kernel::lib::StringView{entries[index].name} == name) return;
        }
        FontEntry& entry = entries[count++];
        for (std::size_t index = 0; index < name.Size(); ++index) entry.name[index] = name[index];
        entry.name[name.Size()] = '\0';
        entry.embedded = embedded;
    };
    for (std::size_t index = 0; index < FONT_ASSET_COUNT; ++index) {
        add(aura::kernel::lib::StringView{FONT_ASSETS[index].name}, true);
    }
    const aura::kernel::lib::StringView directory{USER_FONT_DIRECTORY};
    for (std::size_t index = 0; count < capacity && index < 256; ++index) {
        sys::DirectoryRecord record;
        const auto status = sys::Invoke(
            sys::Number::DirectoryList,
            sys::Args::Of(reinterpret_cast<std::uintptr_t>(directory.Data()), directory.Size(), index,
                          reinterpret_cast<std::uintptr_t>(&record)));
        if (!status.IsOk() || status.value == 0) break;
        const aura::kernel::lib::StringView name{record.name};
        if (HasFontExtension(name) && IsValidFontSpec(name)) add(name, false);
    }
    return count;
}

} /* namespace aura::gfx */
