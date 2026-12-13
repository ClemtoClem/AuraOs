#pragma once

/**
 * @file sha512.hpp
 * @brief SHA-512 (FIPS 180-4), sans allocation.
 */

#include <cstddef>
#include <cstdint>

namespace aura::security {

    class Sha512 {
    public:
        static constexpr std::size_t DIGEST_SIZE = 64;
        static constexpr std::size_t BLOCK_SIZE = 128;

        Sha512() { Reset(); }
        void Reset();
        void Update(const void* data, std::size_t length);
        /// Termine le calcul ; l'objet doit etre `Reset` avant reutilisation.
        void Finish(std::uint8_t (&digest)[DIGEST_SIZE]);

        static void Hash(const void* data, std::size_t length,
                         std::uint8_t (&digest)[DIGEST_SIZE]) {
            Sha512 context;
            context.Update(data, length);
            context.Finish(digest);
        }

    private:
        void Compress(const std::uint8_t* block);

        std::uint64_t m_state[8]{};
        std::uint8_t m_buffer[BLOCK_SIZE]{};
        std::size_t m_buffered = 0;
        std::uint64_t m_length = 0;  ///< octets traites (2^64 suffit largement)
    };

    /// Efface une zone sensible (mot de passe, condensat intermediaire).
    void SecureZero(void* data, std::size_t length);

} /* namespace aura::security */
