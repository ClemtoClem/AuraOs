#include "core/i18n.hpp"

#include "config/settings.hpp"

namespace aura::i18n {

Language Current() {
    static std::uint32_t cached_generation = 0;
    static Language cached = Language::French;
    const std::uint32_t generation = config::Generation();
    if (generation != __atomic_load_n(&cached_generation, __ATOMIC_ACQUIRE)) {
        const config::SystemSettings settings = config::Current();
        cached = aura::kernel::lib::StringView{settings.language} == aura::kernel::lib::StringView{"en"} ? Language::English
                                                                                : Language::French;
        __atomic_store_n(&cached_generation, generation, __ATOMIC_RELEASE);
    }
    return cached;
}

} /* namespace aura::i18n */
