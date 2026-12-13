#pragma once

/**
 * @file sound.hpp
 * @brief Données audio immuables, à la manière d'un `MIX_Audio`.
 *
 * Un `Sound` conserve ses échantillons dans leur format natif (S16, canaux et
 * fréquence d'origine). C'est le mélangeur qui se charge de le rééchantillonner
 * vers la fréquence de sortie, si bien qu'un même son peut être joué par
 * plusieurs pistes à des vitesses différentes.
 *
 * Les décodeurs restent volontairement limités aux formats non compressés :
 * RIFF/WAVE PCM 8/16/24/32 bits et flottant 32 bits. Les codecs compressés
 * s'ajouteront au registre un par un (voir `docs/MEDIA.md`).
 */

#include <cstddef>
#include <cstdint>

#include "audio/format.hpp"
#include "lib/text.hpp"

namespace aura::audio {

    class Sound {
    public:
        Sound() = default;
        ~Sound();
        Sound(const Sound&) = delete;
        Sound& operator=(const Sound&) = delete;

        /// Charge un WAV depuis la mémoire. Le tampon n'est pas conservé.
        [[nodiscard]] static Sound* LoadWav(const std::uint8_t* data, std::size_t size,
                                            aura::kernel::lib::Text* error = nullptr);
        /// Charge un WAV depuis le système de fichiers.
        [[nodiscard]] static Sound* LoadFile(aura::kernel::lib::StringView path,
                                             aura::kernel::lib::Text* error = nullptr);

        /// Génère une sinusoïde de `milliseconds` millisecondes.
        [[nodiscard]] static Sound* CreateSineWave(std::uint32_t hz,
                                                   std::int32_t amplitude_q15,
                                                   std::uint32_t milliseconds,
                                                   std::uint32_t sample_rate = 48'000,
                                                   std::uint8_t channels = 2);
        [[nodiscard]] static Sound* CreateSilence(std::uint32_t frames,
                                                  std::uint32_t sample_rate = 48'000,
                                                  std::uint8_t channels = 2);

        [[nodiscard]] const AudioSpec& Spec() const { return m_spec; }
        [[nodiscard]] const std::int16_t* Samples() const { return m_samples; }
        [[nodiscard]] std::uint32_t Frames() const { return m_frames; }
        [[nodiscard]] std::uint32_t DurationMs() const;
        [[nodiscard]] bool Valid() const { return m_samples != nullptr && m_frames != 0; }

        /// Libère les échantillons, sans détruire l'objet.
        void Release();

    private:
        [[nodiscard]] static Sound* Allocate(const AudioSpec& spec, std::uint32_t frames);
        [[nodiscard]] bool ParseWav(const std::uint8_t* data, std::size_t size,
                                    aura::kernel::lib::Text* error);

        AudioSpec     m_spec{};
        std::int16_t* m_samples = nullptr;
        std::uint32_t m_frames = 0;
    };

} // namespace aura::audio
