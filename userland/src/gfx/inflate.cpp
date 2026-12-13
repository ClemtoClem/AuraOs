#include "gfx/inflate.hpp"

#include "kernel/memory.hpp"

namespace aura::gfx {

namespace {

    constexpr std::int32_t MAX_BITS = 15;
    constexpr std::int32_t MAX_LITERALS = 286;
    constexpr std::int32_t MAX_DISTANCES = 30;
    constexpr std::int32_t FIXED_LITERALS = 288;

    struct Huffman {
        std::uint16_t count[MAX_BITS + 1]{};
        std::uint16_t symbol[FIXED_LITERALS]{};
    };

    struct State {
        const std::uint8_t* input = nullptr;
        std::size_t input_size = 0;
        std::size_t input_position = 0;
        std::uint32_t bit_buffer = 0;
        std::int32_t bit_count = 0;
        std::uint8_t* output = nullptr;
        std::size_t capacity = 0;
        std::size_t written = 0;
        bool failed = false;

        /// `need` bits (au plus 16), poids faible en premier comme l'impose DEFLATE.
        std::uint32_t Bits(std::int32_t need) {
            std::uint32_t value = bit_buffer;
            while (bit_count < need) {
                if (input_position >= input_size) {
                    failed = true;
                    return 0;
                }
                value |= static_cast<std::uint32_t>(input[input_position++]) << bit_count;
                bit_count += 8;
            }
            bit_buffer = value >> need;
            bit_count -= need;
            return value & ((1u << need) - 1u);
        }
    };

    /// Construit une table canonique. @returns 0 si complète, > 0 si incomplète
    /// (permis pour un code à un seul symbole), < 0 si sur-souscrite.
    std::int32_t Build(Huffman& table, const std::uint16_t* lengths, std::int32_t count) {
        for (auto& value : table.count) value = 0;
        for (std::int32_t symbol = 0; symbol < count; ++symbol) {
            ++table.count[lengths[symbol]];
        }
        if (table.count[0] == count) {
            return 0;
        }
        std::int32_t left = 1;
        for (std::int32_t length = 1; length <= MAX_BITS; ++length) {
            left <<= 1;
            left -= table.count[length];
            if (left < 0) {
                return left;
            }
        }
        std::uint16_t offsets[MAX_BITS + 1]{};
        for (std::int32_t length = 1; length < MAX_BITS; ++length) {
            offsets[length + 1] = static_cast<std::uint16_t>(offsets[length] + table.count[length]);
        }
        for (std::int32_t symbol = 0; symbol < count; ++symbol) {
            if (lengths[symbol] != 0) {
                table.symbol[offsets[lengths[symbol]]++] = static_cast<std::uint16_t>(symbol);
            }
        }
        return left;
    }

    std::int32_t Decode(State& state, const Huffman& table) {
        std::int32_t code = 0;
        std::int32_t first = 0;
        std::int32_t index = 0;
        for (std::int32_t length = 1; length <= MAX_BITS; ++length) {
            code |= static_cast<std::int32_t>(state.Bits(1));
            if (state.failed) return -1;
            const std::int32_t count = table.count[length];
            if (code - count < first) {
                return table.symbol[index + (code - first)];
            }
            index += count;
            first += count;
            first <<= 1;
            code <<= 1;
        }
        return -1;
    }

    constexpr std::uint16_t LENGTH_BASE[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,
                                               15, 17, 19, 23, 27, 31, 35, 43, 51,  59,
                                               67, 83, 99, 115, 131, 163, 195, 227, 258};
    constexpr std::uint8_t LENGTH_EXTRA[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                               2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    constexpr std::uint16_t DISTANCE_BASE[30] = {
        1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
        193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    constexpr std::uint8_t DISTANCE_EXTRA[30] = {0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
                                                 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

    bool Codes(State& state, const Huffman& literals, const Huffman& distances) {
        for (;;) {
            const std::int32_t symbol = Decode(state, literals);
            if (symbol < 0) return false;
            if (symbol < 256) {
                if (state.written >= state.capacity) return false;
                state.output[state.written++] = static_cast<std::uint8_t>(symbol);
                continue;
            }
            if (symbol == 256) return true;
            const std::int32_t length_code = symbol - 257;
            if (length_code >= 29) return false;
            const std::size_t length =
                LENGTH_BASE[length_code] + state.Bits(LENGTH_EXTRA[length_code]);
            const std::int32_t distance_code = Decode(state, distances);
            if (distance_code < 0 || distance_code >= 30) return false;
            const std::size_t distance =
                DISTANCE_BASE[distance_code] + state.Bits(DISTANCE_EXTRA[distance_code]);
            if (state.failed || distance > state.written ||
                length > state.capacity - state.written) {
                return false;
            }
            // Copie octet par octet : la source peut chevaucher la destination
            // (distance < longueur répète un motif), c'est voulu.
            for (std::size_t copied = 0; copied < length; ++copied) {
                state.output[state.written] = state.output[state.written - distance];
                ++state.written;
            }
        }
    }

    bool Stored(State& state) {
        state.bit_buffer = 0;
        state.bit_count = 0;
        if (state.input_position + 4 > state.input_size) return false;
        const std::uint8_t* header = state.input + state.input_position;
        const std::size_t length = header[0] | (static_cast<std::size_t>(header[1]) << 8);
        const std::size_t complement = header[2] | (static_cast<std::size_t>(header[3]) << 8);
        if ((length ^ 0xFFFFu) != complement) return false;
        state.input_position += 4;
        if (length > state.input_size - state.input_position ||
            length > state.capacity - state.written) {
            return false;
        }
        memcpy(state.output + state.written, state.input + state.input_position, length);
        state.input_position += length;
        state.written += length;
        return true;
    }

    bool Fixed(State& state) {
        static Huffman literals;
        static Huffman distances;
        static bool built = false;
        if (!built) {
            // Construction idempotente : deux fils qui s'y croisent écrivent
            // les mêmes valeurs.
            std::uint16_t lengths[FIXED_LITERALS];
            std::int32_t symbol = 0;
            for (; symbol < 144; ++symbol) lengths[symbol] = 8;
            for (; symbol < 256; ++symbol) lengths[symbol] = 9;
            for (; symbol < 280; ++symbol) lengths[symbol] = 7;
            for (; symbol < FIXED_LITERALS; ++symbol) lengths[symbol] = 8;
            (void)Build(literals, lengths, FIXED_LITERALS);
            for (symbol = 0; symbol < MAX_DISTANCES; ++symbol) lengths[symbol] = 5;
            (void)Build(distances, lengths, MAX_DISTANCES);
            built = true;
        }
        return Codes(state, literals, distances);
    }

    bool Dynamic(State& state) {
        constexpr std::uint8_t ORDER[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5,
                                            11, 4,  12, 3, 13, 2, 14, 1, 15};
        const std::int32_t literal_count = static_cast<std::int32_t>(state.Bits(5)) + 257;
        const std::int32_t distance_count = static_cast<std::int32_t>(state.Bits(5)) + 1;
        const std::int32_t code_count = static_cast<std::int32_t>(state.Bits(4)) + 4;
        if (state.failed || literal_count > MAX_LITERALS || distance_count > MAX_DISTANCES) {
            return false;
        }
        std::uint16_t lengths[MAX_LITERALS + MAX_DISTANCES]{};
        for (std::int32_t index = 0; index < code_count; ++index) {
            lengths[ORDER[index]] = static_cast<std::uint16_t>(state.Bits(3));
        }
        Huffman codes;
        if (state.failed || Build(codes, lengths, 19) != 0) return false;

        std::int32_t index = 0;
        while (index < literal_count + distance_count) {
            std::int32_t symbol = Decode(state, codes);
            if (symbol < 0) return false;
            if (symbol < 16) {
                lengths[index++] = static_cast<std::uint16_t>(symbol);
                continue;
            }
            std::uint16_t repeated = 0;
            std::int32_t times = 0;
            if (symbol == 16) {
                if (index == 0) return false;
                repeated = lengths[index - 1];
                times = 3 + static_cast<std::int32_t>(state.Bits(2));
            } else if (symbol == 17) {
                times = 3 + static_cast<std::int32_t>(state.Bits(3));
            } else {
                times = 11 + static_cast<std::int32_t>(state.Bits(7));
            }
            if (state.failed || index + times > literal_count + distance_count) return false;
            while (times-- > 0) lengths[index++] = repeated;
        }
        if (lengths[256] == 0) return false;  // pas de code de fin de bloc

        Huffman literals;
        Huffman distances;
        std::int32_t error = Build(literals, lengths, literal_count);
        if (error < 0 || (error > 0 && literal_count - literals.count[0] != 1)) return false;
        error = Build(distances, lengths + literal_count, distance_count);
        if (error < 0 || (error > 0 && distance_count - distances.count[0] != 1)) return false;
        return Codes(state, literals, distances);
    }

    constexpr auto CRC_TABLE = [] {
        struct Table {
            std::uint32_t value[256]{};
        } table;
        for (std::uint32_t index = 0; index < 256; ++index) {
            std::uint32_t crc = index;
            for (int bit = 0; bit < 8; ++bit) {
                crc = (crc & 1u) != 0 ? 0xEDB88320u ^ (crc >> 1) : crc >> 1;
            }
            table.value[index] = crc;
        }
        return table;
    }();

    std::uint32_t Read32(const std::uint8_t* bytes) {
        return static_cast<std::uint32_t>(bytes[0]) | (static_cast<std::uint32_t>(bytes[1]) << 8) |
               (static_cast<std::uint32_t>(bytes[2]) << 16) |
               (static_cast<std::uint32_t>(bytes[3]) << 24);
    }

} /* namespace */

bool Inflate(const std::uint8_t* input, std::size_t input_size, std::uint8_t* output,
             std::size_t capacity, std::size_t& written) {
    State state;
    state.input = input;
    state.input_size = input_size;
    state.output = output;
    state.capacity = capacity;
    bool last = false;
    while (!last) {
        last = state.Bits(1) != 0;
        const std::uint32_t type = state.Bits(2);
        if (state.failed) return false;
        bool ok = false;
        switch (type) {
            case 0: ok = Stored(state); break;
            case 1: ok = Fixed(state); break;
            case 2: ok = Dynamic(state); break;
            default: ok = false; break;
        }
        if (!ok || state.failed) return false;
    }
    written = state.written;
    return true;
}

bool IsGzip(const std::uint8_t* data, std::size_t size) {
    return data != nullptr && size >= 18 && data[0] == 0x1F && data[1] == 0x8B && data[2] == 8;
}

bool Gunzip(const std::uint8_t* data, std::size_t size, std::uint8_t*& output,
            std::size_t& output_size) {
    output = nullptr;
    output_size = 0;
    if (!IsGzip(data, size)) return false;
    const std::uint8_t flags = data[3];
    if ((flags & 0xE0) != 0) return false;  // bits réservés
    std::size_t position = 10;
    if ((flags & 0x04) != 0) {  // FEXTRA
        if (position + 2 > size) return false;
        position += 2 + (data[position] | (static_cast<std::size_t>(data[position + 1]) << 8));
    }
    constexpr std::uint8_t TEXT_FIELDS[2] = {0x08, 0x10};  // FNAME, FCOMMENT
    for (const std::uint8_t field : TEXT_FIELDS) {
        if ((flags & field) == 0) continue;
        while (position < size && data[position] != 0) ++position;
        ++position;
    }
    if ((flags & 0x02) != 0) position += 2;  // FHCRC
    if (position + 8 > size) return false;

    const std::uint32_t expected_crc = Read32(data + size - 8);
    const std::uint32_t expected_size = Read32(data + size - 4);
    if (expected_size == 0 || expected_size > INFLATE_MAX_OUTPUT) return false;

    auto* buffer = static_cast<std::uint8_t*>(malloc(expected_size));
    if (buffer == nullptr) return false;
    std::size_t written = 0;
    if (!Inflate(data + position, size - 8 - position, buffer, expected_size, written) ||
        written != expected_size || Crc32Ieee(buffer, written) != expected_crc) {
        free(buffer);
        return false;
    }
    output = buffer;
    output_size = written;
    return true;
}

std::uint32_t Crc32Ieee(const std::uint8_t* data, std::size_t size) {
    std::uint32_t crc = 0xFFFFFFFFu;
    for (std::size_t index = 0; index < size; ++index) {
        crc = CRC_TABLE.value[(crc ^ data[index]) & 0xFFu] ^ (crc >> 8);
    }
    return crc ^ 0xFFFFFFFFu;
}

} /* namespace aura::gfx */
