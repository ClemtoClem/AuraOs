#pragma once

/**
 * @file wav.hpp
 * @brief Décodeur WAV PCM pour le lecteur multimédia.
 *
 * Il couvre les fichiers RIFF/WAVE à échantillons entiers — 8, 16, 24 ou
 * 32 bits, mono ou stéréo — et produit le format unique du pilote audio :
 * stéréo entrelacée 16 bits à 48 kHz. Le rééchantillonnage est linéaire et
 * déterministe, sans allocation dans le chemin de lecture.
 *
 * Les formats compressés (MP3, Vorbis, FLAC, AAC…) ne sont pas prétendus
 * supportés par ce décodeur : ils demandent une chaîne de décodage distincte.
 */

#include <cstddef>
#include <cstdint>

namespace aura::media {

    struct WavInfo {
        std::uint32_t sample_rate = 0;
        std::uint16_t channels    = 0;
        std::uint16_t bits        = 0;
        std::uint64_t data_offset = 0;
        std::uint64_t data_bytes  = 0;
        std::uint64_t total_frames_48k = 0;
        bool          valid       = false;
        const char*   error       = "";
    };

    class WavDecoder {
    public:
        constexpr WavDecoder() = default;

        /**
         * @brief Analyse un fichier WAV déjà chargé en mémoire.
         *
         * Le tampon reste la propriété de l'appelant et doit vivre aussi
         * longtemps que le décodeur.
         */
        [[nodiscard]] bool Open(const std::uint8_t* data, std::size_t size);

        /// Remplit au plus `frames` trames stéréo 48 kHz.
        [[nodiscard]] std::uint32_t Read(std::int16_t* output,
                                         std::uint32_t frames);

        void Rewind();

        [[nodiscard]] const WavInfo& Info() const { return m_info; }
        [[nodiscard]] bool           IsValid() const { return m_info.valid; }

        /// Durée restante, en millisecondes.
        [[nodiscard]] std::uint32_t RemainingMs() const;

    private:
        [[nodiscard]] bool ReadSourceFrame(std::uint64_t index,
                                           std::int16_t& left,
                                           std::int16_t& right) const;

        const std::uint8_t* m_data = nullptr;
        std::size_t         m_size = 0;
        WavInfo             m_info{};
        std::uint32_t       m_block_align = 0;
        std::uint64_t       m_source_frames = 0;
        std::uint64_t       m_source_position = 0; ///< Position 32.32 fixe.
        std::uint64_t       m_source_step = 0;
    };

} // namespace aura::media
