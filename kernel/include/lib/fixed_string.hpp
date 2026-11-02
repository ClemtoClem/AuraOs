#pragma once

/**
 * @file fixed_string.hpp
 * @brief FixedString<N> — une chaîne à capacité fixe, sur la pile, pour
 *        fabriquer des noms.
 *
 * `String` alloue et s'arrête quand le tas est épuisé ; `Printf` écrit sur la
 * console et nulle part ailleurs. Ni l'un ni l'autre ne convient pour composer
 * `pci:0000:00:1f.2` ou `disk0` au moment où un bus déclare un périphérique.
 *
 * **La troncature se voit.** Une chaîne qui déborde est coupée — il le faut
 * bien, la capacité est fixe — mais `IsTruncated` le dit, et un nom tronqué
 * doit être refusé par l'appelant : deux noms coupés au même endroit
 * désigneraient le même périphérique.
 */

#include <cstddef>
#include <cstdint>

#include "lib/string.hpp"

namespace kernel::lib {

    template <std::size_t Capacity>
    class FixedString {
        static_assert(Capacity > 0, "FixedString : capacité nulle");

    public:
        constexpr FixedString() = default;

        FixedString& Append(StringView text) {
            for (char character : text) {
                Append(character);
            }
            return *this;
        }

        FixedString& Append(char character) {
            if (m_length < Capacity) {
                m_data[m_length++] = character;
                m_data[m_length]   = '\0';
            } else {
                m_truncated = true;
            }
            return *this;
        }

        /// Hexadécimal minuscule, complété à gauche par des zéros jusqu'à `digits`.
        FixedString& AppendHex(std::uint64_t value, unsigned digits = 1) {
            char        buffer[16];
            std::size_t count = 0;
            do {
                const auto nibble = static_cast<unsigned>(value & 0xF);
                buffer[count++]   = static_cast<char>(nibble < 10 ? '0' + nibble : 'a' + nibble - 10);
                value >>= 4;
            } while (value != 0 && count < sizeof(buffer));

            for (std::size_t pad = count; pad < digits && pad < sizeof(buffer); ++pad) {
                Append('0');
            }
            while (count != 0) {
                Append(buffer[--count]);
            }
            return *this;
        }

        FixedString& AppendDecimal(std::uint64_t value) {
            char        buffer[20];
            std::size_t count = 0;
            do {
                buffer[count++] = static_cast<char>('0' + value % 10);
                value /= 10;
            } while (value != 0);

            while (count != 0) {
                Append(buffer[--count]);
            }
            return *this;
        }

        void Clear() {
            m_length    = 0;
            m_data[0]   = '\0';
            m_truncated = false;
        }

        [[nodiscard]] StringView  View() const { return StringView{m_data, m_length}; }
        [[nodiscard]] const char* CStr() const { return m_data; }
        [[nodiscard]] std::size_t Length() const { return m_length; }
        [[nodiscard]] bool        IsTruncated() const { return m_truncated; }

    private:
        char        m_data[Capacity + 1]{};
        std::size_t m_length    = 0;
        bool        m_truncated = false;
    };

} // namespace kernel::lib
