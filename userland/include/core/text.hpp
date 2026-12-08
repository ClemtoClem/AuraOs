#pragma once

/**
 * @file text.hpp
 * @brief Chaines fixes du userland.
 *
 * ## Pourquoi pas `lib::String`
 * Les conteneurs du noyau interrompent la machine quand le tas est epuise.
 * C'est acceptable pour un diagnostic, pas pour la saisie d'une commande :
 * une frappe ne doit jamais pouvoir arreter le systeme. Le userland dispose
 * donc de tampons bornes, dont le depassement est explicite et silencieux au
 * sens ou il tronque — jamais au sens ou il corrompt.
 *
 * ## Determinisme
 * Aucune allocation, aucun pointeur cache : la capacite est dans le type, la
 * longueur est toujours inferieure a la capacite, et deux executions du meme
 * script produisent les memes octets.
 */

#include <cstddef>
#include <cstdint>

namespace aura::core {

    /// Vue non proprietaire sur une suite d'octets.
    class StringView {
    public:
        constexpr StringView() = default;
        constexpr StringView(const char* text) : m_data(text), m_length(Measure(text)) {}
        constexpr StringView(const char* text, std::size_t length)
            : m_data(text), m_length(length) {}

        [[nodiscard]] constexpr const char* Data() const { return m_data; }
        [[nodiscard]] constexpr std::size_t Size() const { return m_length; }
        [[nodiscard]] constexpr bool Empty() const { return m_length == 0; }
        [[nodiscard]] constexpr char operator[](std::size_t index) const {
            return index < m_length ? m_data[index] : '\0';
        }
        [[nodiscard]] constexpr StringView Sub(std::size_t offset,
                                               std::size_t count) const {
            if (offset >= m_length) {
                return StringView{};
            }
            const std::size_t available = m_length - offset;
            return StringView{m_data + offset, count < available ? count : available};
        }
        [[nodiscard]] constexpr bool operator==(StringView other) const {
            if (m_length != other.m_length) {
                return false;
            }
            for (std::size_t index = 0; index < m_length; ++index) {
                if (m_data[index] != other.m_data[index]) {
                    return false;
                }
            }
            return true;
        }
        [[nodiscard]] constexpr bool operator!=(StringView other) const {
            return !(*this == other);
        }
        [[nodiscard]] constexpr bool StartsWith(StringView prefix) const {
            return m_length >= prefix.m_length && Sub(0, prefix.m_length) == prefix;
        }

    private:
        static constexpr std::size_t Measure(const char* text) {
            std::size_t length = 0;
            while (text != nullptr && text[length] != '\0') {
                ++length;
            }
            return length;
        }

        const char* m_data = "";
        std::size_t m_length = 0;
    };

    /// Tampon de texte borne. La troncature est la seule perte possible.
    template <std::size_t Capacity>
    class BasicText {
    public:
        static constexpr std::size_t CAPACITY = Capacity;

        constexpr BasicText() = default;
        BasicText(const char* text) { Assign(text); }

        void Clear() {
            m_length = 0;
            m_data[0] = '\0';
        }

        [[nodiscard]] std::size_t Size() const { return m_length; }
        [[nodiscard]] bool Empty() const { return m_length == 0; }
        [[nodiscard]] const char* CStr() const { return m_data; }
        [[nodiscard]] StringView View() const { return StringView{m_data, m_length}; }
        [[nodiscard]] char operator[](std::size_t index) const {
            return index < m_length ? m_data[index] : '\0';
        }
        [[nodiscard]] char* Data() { return m_data; }

        void Append(char character) {
            if (m_length + 1 >= Capacity) {
                return;
            }
            m_data[m_length++] = character;
            m_data[m_length] = '\0';
        }

        void Append(StringView text) {
            for (std::size_t index = 0; index < text.Size(); ++index) {
                Append(text[index]);
            }
        }

        void Append(const char* text) { Append(StringView{text}); }

        void AppendLine(StringView text = StringView{}) {
            Append(text);
            Append('\n');
        }

        void AppendUnsigned(std::uint64_t value, int base = 10) {
            char digits[32];
            std::size_t count = 0;
            if (value == 0) {
                Append('0');
                return;
            }
            while (value != 0 && count < sizeof(digits)) {
                const std::uint64_t digit = value % static_cast<std::uint64_t>(base);
                digits[count++] = static_cast<char>(digit < 10 ? '0' + digit
                                                               : 'a' + digit - 10);
                value /= static_cast<std::uint64_t>(base);
            }
            while (count != 0) {
                Append(digits[--count]);
            }
        }

        void AppendSigned(std::int64_t value) {
            if (value < 0) {
                Append('-');
                // Le minimum signe n'a pas d'oppose representable : on le
                // traite sur la valeur non signee, qui est exacte.
                AppendUnsigned(static_cast<std::uint64_t>(-(value + 1)) + 1u);
                return;
            }
            AppendUnsigned(static_cast<std::uint64_t>(value));
        }

        void AppendHex(std::uint64_t value, int width = 0) {
            char digits[32];
            std::size_t count = 0;
            if (value == 0) {
                digits[count++] = '0';
            }
            while (value != 0 && count < sizeof(digits)) {
                const std::uint64_t digit = value & 0xF;
                digits[count++] = static_cast<char>(digit < 10 ? '0' + digit
                                                               : 'a' + digit - 10);
                value >>= 4;
            }
            while (width > 0 && count < static_cast<std::size_t>(width)) {
                digits[count++] = '0';
            }
            while (count != 0) {
                Append(digits[--count]);
            }
        }

        void Assign(StringView text) {
            Clear();
            Append(text);
        }

        void Assign(const char* text) { Assign(StringView{text}); }

        BasicText& operator=(const char* text) {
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
            while (start < m_length && IsSpace(m_data[start])) {
                ++start;
            }
            std::size_t end = m_length;
            while (end > start && IsSpace(m_data[end - 1])) {
                --end;
            }
            const std::size_t count = end - start;
            for (std::size_t index = 0; index < count; ++index) {
                m_data[index] = m_data[start + index];
            }
            m_length = count;
            m_data[m_length] = '\0';
        }

        void AppendPadded(StringView text, std::size_t width) {
            Append(text);
            for (std::size_t index = text.Size(); index < width; ++index) {
                Append(' ');
            }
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

        char m_data[Capacity]{};
        std::size_t m_length = 0;
    };

    using Text = BasicText<4096>;
    using SmallText = BasicText<256>;

    /// Analyse un entier decimal signe. @returns `false` si la chaine n'en est pas un.
    [[nodiscard]] inline bool ParseInt(StringView text, std::int64_t& value) {
        if (text.Empty()) {
            return false;
        }
        std::size_t index = 0;
        bool negative = false;
        if (text[0] == '-' || text[0] == '+') {
            negative = text[0] == '-';
            index = 1;
        }
        if (index >= text.Size()) {
            return false;
        }
        std::int64_t result = 0;
        for (; index < text.Size(); ++index) {
            const char character = text[index];
            if (character < '0' || character > '9') {
                return false;
            }
            result = result * 10 + (character - '0');
        }
        value = negative ? -result : result;
        return true;
    }

    [[nodiscard]] inline bool EqualsIgnoreCase(StringView left, StringView right) {
        if (left.Size() != right.Size()) {
            return false;
        }
        for (std::size_t index = 0; index < left.Size(); ++index) {
            char a = left[index];
            char b = right[index];
            if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
            if (a != b) {
                return false;
            }
        }
        return true;
    }

} /* namespace aura::core */
