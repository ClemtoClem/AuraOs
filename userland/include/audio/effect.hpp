#pragma once

/**
 * @file effect.hpp
 * @brief Effet audio traitable en place.
 *
 * Un effet est un simple couple fonction/contexte. Il est copié dans la
 * chaîne de la piste ou du groupe ; c'est au créateur de l'effet de garantir
 * la durée de vie de son contexte.
 */

#include <cstdint>

namespace aura::audio {

    using EffectProcess = void (*)(void* user, std::int16_t* pcm,
                                   std::uint32_t frames, std::uint8_t channels,
                                   std::uint32_t sample_rate);

    struct Effect {
        EffectProcess process = nullptr;
        void* user = nullptr;
        bool enabled = true;

        [[nodiscard]] constexpr bool Valid() const { return process != nullptr; }
    };

} // namespace aura::audio
