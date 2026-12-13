#include "security/sha512.hpp"

namespace aura::security {

namespace {

    constexpr std::uint64_t K[80] = {
        0x428a2f98d728ae22ull, 0x7137449123ef65cdull, 0xb5c0fbcfec4d3b2full, 0xe9b5dba58189dbbcull,
        0x3956c25bf348b538ull, 0x59f111f1b605d019ull, 0x923f82a4af194f9bull, 0xab1c5ed5da6d8118ull,
        0xd807aa98a3030242ull, 0x12835b0145706fbeull, 0x243185be4ee4b28cull, 0x550c7dc3d5ffb4e2ull,
        0x72be5d74f27b896full, 0x80deb1fe3b1696b1ull, 0x9bdc06a725c71235ull, 0xc19bf174cf692694ull,
        0xe49b69c19ef14ad2ull, 0xefbe4786384f25e3ull, 0x0fc19dc68b8cd5b5ull, 0x240ca1cc77ac9c65ull,
        0x2de92c6f592b0275ull, 0x4a7484aa6ea6e483ull, 0x5cb0a9dcbd41fbd4ull, 0x76f988da831153b5ull,
        0x983e5152ee66dfabull, 0xa831c66d2db43210ull, 0xb00327c898fb213full, 0xbf597fc7beef0ee4ull,
        0xc6e00bf33da88fc2ull, 0xd5a79147930aa725ull, 0x06ca6351e003826full, 0x142929670a0e6e70ull,
        0x27b70a8546d22ffcull, 0x2e1b21385c26c926ull, 0x4d2c6dfc5ac42aedull, 0x53380d139d95b3dfull,
        0x650a73548baf63deull, 0x766a0abb3c77b2a8ull, 0x81c2c92e47edaee6ull, 0x92722c851482353bull,
        0xa2bfe8a14cf10364ull, 0xa81a664bbc423001ull, 0xc24b8b70d0f89791ull, 0xc76c51a30654be30ull,
        0xd192e819d6ef5218ull, 0xd69906245565a910ull, 0xf40e35855771202aull, 0x106aa07032bbd1b8ull,
        0x19a4c116b8d2d0c8ull, 0x1e376c085141ab53ull, 0x2748774cdf8eeb99ull, 0x34b0bcb5e19b48a8ull,
        0x391c0cb3c5c95a63ull, 0x4ed8aa4ae3418acbull, 0x5b9cca4f7763e373ull, 0x682e6ff3d6b2b8a3ull,
        0x748f82ee5defb2fcull, 0x78a5636f43172f60ull, 0x84c87814a1f0ab72ull, 0x8cc702081a6439ecull,
        0x90befffa23631e28ull, 0xa4506cebde82bde9ull, 0xbef9a3f7b2c67915ull, 0xc67178f2e372532bull,
        0xca273eceea26619cull, 0xd186b8c721c0c207ull, 0xeada7dd6cde0eb1eull, 0xf57d4f7fee6ed178ull,
        0x06f067aa72176fbaull, 0x0a637dc5a2c898a6ull, 0x113f9804bef90daeull, 0x1b710b35131c471bull,
        0x28db77f523047d84ull, 0x32caab7b40c72493ull, 0x3c9ebe0a15c9bebcull, 0x431d67c49c100d4cull,
        0x4cc5d4becb3e42b6ull, 0x597f299cfc657e2aull, 0x5fcb6fab3ad6faecull, 0x6c44198c4a475817ull,
    };

    [[nodiscard]] constexpr std::uint64_t Rotr(std::uint64_t value, unsigned count) {
        return (value >> count) | (value << (64 - count));
    }

} /* namespace */

void SecureZero(void* data, std::size_t length) {
    // Ecriture volatile : le compilateur ne peut pas supprimer l'effacement
    // d'un tampon qu'il juge mort.
    volatile std::uint8_t* bytes = static_cast<volatile std::uint8_t*>(data);
    for (std::size_t index = 0; index < length; ++index) bytes[index] = 0;
}

void Sha512::Reset() {
    m_state[0] = 0x6a09e667f3bcc908ull;
    m_state[1] = 0xbb67ae8584caa73bull;
    m_state[2] = 0x3c6ef372fe94f82bull;
    m_state[3] = 0xa54ff53a5f1d36f1ull;
    m_state[4] = 0x510e527fade682d1ull;
    m_state[5] = 0x9b05688c2b3e6c1full;
    m_state[6] = 0x1f83d9abfb41bd6bull;
    m_state[7] = 0x5be0cd19137e2179ull;
    m_buffered = 0;
    m_length = 0;
}

void Sha512::Compress(const std::uint8_t* block) {
    std::uint64_t w[80];
    for (int index = 0; index < 16; ++index) {
        std::uint64_t value = 0;
        for (int byte = 0; byte < 8; ++byte) value = (value << 8) | block[index * 8 + byte];
        w[index] = value;
    }
    for (int index = 16; index < 80; ++index) {
        const std::uint64_t s0 = Rotr(w[index - 15], 1) ^ Rotr(w[index - 15], 8) ^ (w[index - 15] >> 7);
        const std::uint64_t s1 = Rotr(w[index - 2], 19) ^ Rotr(w[index - 2], 61) ^ (w[index - 2] >> 6);
        w[index] = w[index - 16] + s0 + w[index - 7] + s1;
    }
    std::uint64_t a = m_state[0], b = m_state[1], c = m_state[2], d = m_state[3];
    std::uint64_t e = m_state[4], f = m_state[5], g = m_state[6], h = m_state[7];
    for (int index = 0; index < 80; ++index) {
        const std::uint64_t s1 = Rotr(e, 14) ^ Rotr(e, 18) ^ Rotr(e, 41);
        const std::uint64_t choice = (e & f) ^ (~e & g);
        const std::uint64_t t1 = h + s1 + choice + K[index] + w[index];
        const std::uint64_t s0 = Rotr(a, 28) ^ Rotr(a, 34) ^ Rotr(a, 39);
        const std::uint64_t majority = (a & b) ^ (a & c) ^ (b & c);
        const std::uint64_t t2 = s0 + majority;
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    m_state[0] += a; m_state[1] += b; m_state[2] += c; m_state[3] += d;
    m_state[4] += e; m_state[5] += f; m_state[6] += g; m_state[7] += h;
    SecureZero(w, sizeof(w));
}

void Sha512::Update(const void* data, std::size_t length) {
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    m_length += length;
    while (length != 0) {
        const std::size_t room = BLOCK_SIZE - m_buffered;
        const std::size_t chunk = length < room ? length : room;
        for (std::size_t index = 0; index < chunk; ++index) m_buffer[m_buffered + index] = bytes[index];
        m_buffered += chunk;
        bytes += chunk;
        length -= chunk;
        if (m_buffered == BLOCK_SIZE) {
            Compress(m_buffer);
            m_buffered = 0;
        }
    }
}

void Sha512::Finish(std::uint8_t (&digest)[DIGEST_SIZE]) {
    const std::uint64_t bits = m_length * 8;
    m_buffer[m_buffered++] = 0x80;
    if (m_buffered > BLOCK_SIZE - 16) {
        while (m_buffered < BLOCK_SIZE) m_buffer[m_buffered++] = 0;
        Compress(m_buffer);
        m_buffered = 0;
    }
    while (m_buffered < BLOCK_SIZE - 8) m_buffer[m_buffered++] = 0;
    for (int byte = 7; byte >= 0; --byte) {
        m_buffer[m_buffered++] = static_cast<std::uint8_t>(bits >> (byte * 8));
    }
    Compress(m_buffer);
    for (int index = 0; index < 8; ++index) {
        for (int byte = 0; byte < 8; ++byte) {
            digest[index * 8 + byte] = static_cast<std::uint8_t>(m_state[index] >> (56 - byte * 8));
        }
    }
    SecureZero(m_buffer, sizeof(m_buffer));
    SecureZero(m_state, sizeof(m_state));
}

} /* namespace aura::security */
