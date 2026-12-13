#pragma once

/**
 * @file text.hpp
 * @brief Chaines du noyau et du userland : vue non proprietaire et tampon fixe.
 *
 * Toutes les chaines de caractères d'AuraOS convergent ici. Le noyau et le
 * userland partagent la même vue `StringView` et le même tampon borné
 * `BasicString<N>` : aucune allocation, aucune exception, et une troncature
 * toujours observable via `IsTruncated()`.
 *
 * `FixedString<N>` et `BasicText<N>` restent des alias de compatibilité de
 * `BasicString<N>` : les deux API historiques sont fusionnées, pas dupliquées.
 */

#include <cstddef>
#include <cstdint>

namespace aura::kernel::lib {

    /// Vue non proprietaire sur une suite d'octets.
    class StringView {
    public:
        constexpr StringView() = default;
        constexpr StringView(const char* text)
            : m_data(text != nullptr ? text : ""), m_length(Measure(text)) {}
        constexpr StringView(const char* text, std::size_t length)
            : m_data(text != nullptr ? text : ""), m_length(length) {}

        [[nodiscard]] constexpr const char* Data() const { return m_data; }
        [[nodiscard]] constexpr const char* GetData() const { return m_data; }
        [[nodiscard]] constexpr std::size_t Size() const { return m_length; }
        [[nodiscard]] constexpr std::size_t GetLength() const { return m_length; }
        [[nodiscard]] constexpr std::size_t Length() const { return m_length; }
        [[nodiscard]] constexpr bool Empty() const { return m_length == 0; }
        [[nodiscard]] constexpr bool IsEmpty() const { return m_length == 0; }

        [[nodiscard]] constexpr char operator[](std::size_t index) const {
            return index < m_length ? m_data[index] : '\0';
        }

        [[nodiscard]] constexpr const char* begin() const { return m_data; }
        [[nodiscard]] constexpr const char* end() const { return m_data + m_length; }

        [[nodiscard]] constexpr StringView Sub(std::size_t offset,
                                               std::size_t count) const {
            if (offset >= m_length) return StringView{};
            const std::size_t available = m_length - offset;
            return StringView{m_data + offset, count < available ? count : available};
        }

        [[nodiscard]] constexpr bool StartsWith(StringView prefix) const {
            return m_length >= prefix.m_length && Sub(0, prefix.m_length) == prefix;
        }

        friend constexpr bool operator==(StringView left, StringView right) {
            if (left.m_length != right.m_length) return false;
            for (std::size_t index = 0; index < left.m_length; ++index) {
                if (left.m_data[index] != right.m_data[index]) return false;
            }
            return true;
        }

        friend constexpr bool operator!=(StringView left, StringView right) {
            return !(left == right);
        }

    private:
        static constexpr std::size_t Measure(const char* text) {
            std::size_t length = 0;
            while (text != nullptr && text[length] != '\0') ++length;
            return length;
        }

        const char* m_data = "";
        std::size_t m_length = 0;
    };

    /**
     * @brief Tampon de texte borné, sur la pile.
     *
     * La capacité `Capacity` compte les caractères utiles ; le zero final est
     * stocké en plus. Un débordement tronque et lève `IsTruncated()`.
     */
    template <std::size_t Capacity>
    class BasicString {
        static_assert(Capacity > 0, "BasicString : capacité nulle");

    public:
        static constexpr std::size_t CAPACITY = Capacity;

        constexpr BasicString() = default;
        BasicString(const char* text) { Assign(text); }
        BasicString(StringView text) { Assign(text); }

        void Clear() {
            m_length = 0;
            m_data[0] = '\0';
            m_truncated = false;
        }

        [[nodiscard]] std::size_t Size() const { return m_length; }
        [[nodiscard]] std::size_t Length() const { return m_length; }
        [[nodiscard]] bool Empty() const { return m_length == 0; }
        [[nodiscard]] bool IsEmpty() const { return m_length == 0; }
        [[nodiscard]] const char* CStr() const { return m_data; }
        [[nodiscard]] StringView View() const { return StringView{m_data, m_length}; }
        [[nodiscard]] char operator[](std::size_t index) const {
            return index < m_length ? m_data[index] : '\0';
        }
        [[nodiscard]] char* Data() { return m_data; }
        [[nodiscard]] const char* Data() const { return m_data; }
        [[nodiscard]] bool IsTruncated() const { return m_truncated; }

        BasicString& Append(char character) {
            if (m_length < Capacity) {
                m_data[m_length++] = character;
                m_data[m_length] = '\0';
            } else {
                m_truncated = true;
            }
            return *this;
        }

        BasicString& Append(StringView text) {
            for (char character : text) Append(character);
            return *this;
        }

        BasicString& Append(const char* text) { return Append(StringView{text}); }

        /// Encode un point de code Unicode en UTF-8 dans le tampon.
        BasicString& AppendCodepoint(std::uint32_t codepoint) {
            if (codepoint <= 0x7Fu) {
                Append(static_cast<char>(codepoint));
            } else if (codepoint <= 0x7FFu) {
                Append(static_cast<char>(0xC0u | (codepoint >> 6)));
                Append(static_cast<char>(0x80u | (codepoint & 0x3Fu)));
            } else if (codepoint <= 0xFFFFu) {
                Append(static_cast<char>(0xE0u | (codepoint >> 12)));
                Append(static_cast<char>(0x80u | ((codepoint >> 6) & 0x3Fu)));
                Append(static_cast<char>(0x80u | (codepoint & 0x3Fu)));
            } else if (codepoint <= 0x10FFFFu) {
                Append(static_cast<char>(0xF0u | (codepoint >> 18)));
                Append(static_cast<char>(0x80u | ((codepoint >> 12) & 0x3Fu)));
                Append(static_cast<char>(0x80u | ((codepoint >> 6) & 0x3Fu)));
                Append(static_cast<char>(0x80u | (codepoint & 0x3Fu)));
            }
            return *this;
        }

        BasicString& AppendLine(StringView text = StringView{}) {
            Append(text);
            Append('\n');
            return *this;
        }

        BasicString& AppendUnsigned(std::uint64_t value, int base = 10) {
            char digits[32];
            std::size_t count = 0;
            if (value == 0) {
                Append('0');
                return *this;
            }
            while (value != 0 && count < sizeof(digits)) {
                const std::uint64_t digit = value % static_cast<std::uint64_t>(base);
                digits[count++] = static_cast<char>(digit < 10 ? '0' + digit
                                                               : 'a' + digit - 10);
                value /= static_cast<std::uint64_t>(base);
            }
            while (count != 0) Append(digits[--count]);
            return *this;
        }

        BasicString& AppendSigned(std::int64_t value) {
            if (value < 0) {
                Append('-');
                AppendUnsigned(static_cast<std::uint64_t>(-(value + 1)) + 1u);
                return *this;
            }
            AppendUnsigned(static_cast<std::uint64_t>(value));
            return *this;
        }

        BasicString& AppendHex(std::uint64_t value, int width = 0) {
            char digits[32];
            std::size_t count = 0;
            if (value == 0) digits[count++] = '0';
            while (value != 0 && count < sizeof(digits)) {
                const std::uint64_t digit = value & 0xF;
                digits[count++] = static_cast<char>(digit < 10 ? '0' + digit
                                                               : 'a' + digit - 10);
                value >>= 4;
            }
            while (width > 0 && count < static_cast<std::size_t>(width)) {
                digits[count++] = '0';
            }
            while (count != 0) Append(digits[--count]);
            return *this;
        }

        /// Alias historique du noyau.
        BasicString& AppendDecimal(std::uint64_t value) {
            return AppendUnsigned(value);
        }

        void Assign(StringView text) {
            Clear();
            Append(text);
        }

        void Assign(const char* text) { Assign(StringView{text}); }

        BasicString& operator=(const char* text) {
            Assign(text);
            return *this;
        }

        BasicString& operator=(StringView text) {
            Assign(text);
            return *this;
        }

        void AssignUnsigned(std::uint64_t value, int base = 10) {
            Clear();
            AppendUnsigned(value, base);
        }

        void AssignSigned(std::int64_t value) {
            Clear();
            AppendSigned(value);
        }

        /// Trunque a `count` caracteres. Idempotent au-dela de la longueur.
        void Truncate(std::size_t count) {
            if (count < m_length) {
                m_length = count;
                m_data[m_length] = '\0';
            }
        }

        /// Retire les espaces de tete et de queue.
        void Trim() {
            std::size_t start = 0;
            while (start < m_length && IsSpace(m_data[start])) ++start;
            std::size_t end = m_length;
            while (end > start && IsSpace(m_data[end - 1])) --end;
            const std::size_t count = end - start;
            for (std::size_t index = 0; index < count; ++index) {
                m_data[index] = m_data[start + index];
            }
            m_length = count;
            m_data[m_length] = '\0';
        }

        BasicString& AppendPadded(StringView text, std::size_t width) {
            Append(text);
            for (std::size_t index = text.Size(); index < width; ++index) {
                Append(' ');
            }
            return *this;
        }

        [[nodiscard]] bool StartsWith(StringView prefix) const {
            return View().StartsWith(prefix);
        }

        [[nodiscard]] bool Equals(StringView other) const { return View() == other; }

    private:
        static constexpr bool IsSpace(char character) {
            return character == ' ' || character == '\t' || character == '\r' ||
                   character == '\n';
        }

        char m_data[Capacity + 1]{};
        std::size_t m_length = 0;
        bool m_truncated = false;
    };

    /// Ancien nom du noyau et ancien nom du userland : une seule classe.
    template <std::size_t Capacity>
    using FixedString = BasicString<Capacity>;
    template <std::size_t Capacity>
    using BasicText = BasicString<Capacity>;

    using Text = BasicString<4096>;
    using SmallText = BasicString<256>;

    /// Analyse un entier decimal signe. @returns `false` si la chaine n'en est pas un.
    [[nodiscard]] inline bool ParseInt(StringView text, std::int64_t& value) {
        if (text.Empty()) return false;
        std::size_t index = 0;
        bool negative = false;
        if (text[0] == '-' || text[0] == '+') {
            negative = text[0] == '-';
            index = 1;
        }
        if (index >= text.Size()) return false;
        std::int64_t result = 0;
        for (; index < text.Size(); ++index) {
            const char character = text[index];
            if (character < '0' || character > '9') return false;
            result = result * 10 + (character - '0');
        }
        value = negative ? -result : result;
        return true;
    }

    [[nodiscard]] inline bool EqualsIgnoreCase(StringView left, StringView right) {
        if (left.Size() != right.Size()) return false;
        for (std::size_t index = 0; index < left.Size(); ++index) {
            char a = left[index];
            char b = right[index];
            if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
            if (a != b) return false;
        }
        return true;
    }

} // namespace aura::kernel::lib

/// Alias de transition : les anciens appels `aura::kernel::lib::StringView` continuent de
/// fonctionner, mais la source de vérité reste `aura::kernel::lib`.
