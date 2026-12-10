#include "shell/lang/lexer.hpp"

namespace aura::shell::lang {

namespace {

    struct KeywordEntry {
        const char* text;
        TokenType type;
    };

    constexpr KeywordEntry KEYWORDS[] = {
        {"let", TokenType::Let},
        {"var", TokenType::Var},
        {"const", TokenType::Const},
        {"fn", TokenType::Fn},
        {"func", TokenType::Fn},
        {"class", TokenType::Class},
        {"extends", TokenType::Extends},
        {"if", TokenType::If},
        {"else", TokenType::Else},
        {"while", TokenType::While},
        {"do", TokenType::Do},
        {"for", TokenType::For},
        {"in", TokenType::In},
        {"break", TokenType::Break},
        {"continue", TokenType::Continue},
        {"switch", TokenType::Switch},
        {"case", TokenType::Case},
        {"return", TokenType::Return},
        {"new", TokenType::New},
        {"true", TokenType::True},
        {"false", TokenType::False},
        {"nil", TokenType::Nil},
        {"this", TokenType::This},
        {"super", TokenType::Super},
        {"static", TokenType::Static},
        {"factory", TokenType::Factory},
        {"export", TokenType::Export},
        {"abstract", TokenType::Abstract},
        {"enum", TokenType::Enum},
        {"namespace", TokenType::Namespace},
        {"and", TokenType::AndBinary},
        {"or", TokenType::OrBinary},
        {"not", TokenType::Not},
        {"xor", TokenType::XorBinary},
        {"is", TokenType::Is},
        {"as", TokenType::As},
        {"implements", TokenType::Implements},
    };

} /* namespace */

Lexer::Lexer(core::StringView source, NamePool& names)
    : m_source(source), m_names(names) {}

void Lexer::Reset(core::StringView source) {
    m_source = source;
    m_count = 0;
    m_index = 0;
    m_line = 1;
    m_error.Clear();
    m_error_line = 1;
    m_failed = false;
}

bool Lexer::Fail(const char* message) {
    if (!m_failed) {
        m_failed = true;
        m_error.Assign(message);
        m_error_line = m_line;
    }
    return false;
}

bool Lexer::IsIdentifierStart(char character) {
    return (character >= 'a' && character <= 'z') ||
           (character >= 'A' && character <= 'Z') || character == '_';
}

bool Lexer::IsIdentifier(char character) {
    return IsIdentifierStart(character) || (character >= '0' && character <= '9') ||
           character == '-';
}

TokenType Lexer::Keyword(core::StringView text) {
    for (const KeywordEntry& entry : KEYWORDS) {
        if (text == core::StringView{entry.text}) {
            return entry.type;
        }
    }
    return TokenType::Identifier;
}

void Lexer::Emit(TokenType type, std::size_t offset, std::size_t length) {
    if (m_count >= MAX_TOKENS) {
        (void)Fail("programme trop long : trop de jetons");
        return;
    }
    Token& token = m_tokens[m_count++];
    token.type = type;
    token.offset = static_cast<std::uint32_t>(offset);
    token.length = static_cast<std::uint16_t>(length);
    token.line = m_line;
}

bool Lexer::Scan() {
    while (m_index < m_source.Size()) {
        const char character = m_source[m_index];

        if (character == ' ' || character == '\t' || character == '\r') {
            ++m_index;
            continue;
        }
        if (character == '#') {
            while (m_index < m_source.Size() && m_source[m_index] != '\n') {
                ++m_index;
            }
            continue;
        }
        if (character == '/' && m_index + 1 < m_source.Size() &&
            m_source[m_index + 1] == '/') {
            while (m_index < m_source.Size() && m_source[m_index] != '\n') {
                ++m_index;
            }
            continue;
        }
        if (character == '/' && m_index + 1 < m_source.Size() &&
            m_source[m_index + 1] == '*') {
            m_index += 2;
            bool closed = false;
            while (m_index + 1 < m_source.Size()) {
                if (m_source[m_index] == '*' && m_source[m_index + 1] == '/') {
                    m_index += 2;
                    closed = true;
                    break;
                }
                if (m_source[m_index] == '\n') {
                    ++m_line;
                }
                ++m_index;
            }
            if (!closed) {
                return Fail("commentaire de bloc non termine");
            }
            continue;
        }
        if (character == '\n') {
            Emit(TokenType::Newline, m_index, 1);
            ++m_index;
            ++m_line;
            continue;
        }
        if (IsIdentifierStart(character)) {
            const std::size_t start = m_index;
            while (m_index < m_source.Size() && IsIdentifier(m_source[m_index])) {
                ++m_index;
            }
            const core::StringView text = m_source.Sub(start, m_index - start);
            Emit(Keyword(text), start, m_index - start);
            continue;
        }
        if (character == '$') {
            ++m_index;
            const std::size_t start = m_index;
            if (m_index >= m_source.Size() || !IsIdentifierStart(m_source[m_index])) {
                return Fail("nom de variable attendu apres '$'");
            }
            while (m_index < m_source.Size() && IsIdentifier(m_source[m_index])) {
                ++m_index;
            }
            Emit(TokenType::Variable, start, m_index - start);
            continue;
        }
        if (character == '0' && m_index + 1 < m_source.Size() &&
            (m_source[m_index + 1] == 'x' || m_source[m_index + 1] == 'X')) {
            const std::size_t start = m_index;
            m_index += 2;
            std::int64_t value = 0;
            while (m_index < m_source.Size()) {
                const char digit = m_source[m_index];
                std::int64_t part = -1;
                if (digit >= '0' && digit <= '9') part = digit - '0';
                else if (digit >= 'a' && digit <= 'f') part = digit - 'a' + 10;
                else if (digit >= 'A' && digit <= 'F') part = digit - 'A' + 10;
                if (part < 0) break;
                value = value * 16 + part;
                ++m_index;
            }
            Emit(TokenType::Integer, start, m_index - start);
            m_tokens[m_count - 1].number = value;
            continue;
        }
        if (character >= '0' && character <= '9') {
            const std::size_t start = m_index;
            std::int64_t value = 0;
            while (m_index < m_source.Size() && m_source[m_index] >= '0' &&
                   m_source[m_index] <= '9') {
                value = value * 10 + (m_source[m_index] - '0');
                ++m_index;
            }
            Emit(TokenType::Integer, start, m_index - start);
            m_tokens[m_count - 1].number = value;
            continue;
        }
        if (character == '"' || character == '\'') {
            const char quote = character;
            ++m_index;
            const std::size_t start = m_index;
            bool closed = false;
            while (m_index < m_source.Size()) {
                if (m_source[m_index] == '\\' && m_index + 1 < m_source.Size()) {
                    m_index += 2;
                    continue;
                }
                if (m_source[m_index] == quote) {
                    closed = true;
                    break;
                }
                if (m_source[m_index] == '\n') {
                    return Fail("chaine non terminee");
                }
                ++m_index;
            }
            if (!closed) {
                return Fail("chaine non terminee");
            }
            Emit(TokenType::String, start, m_index - start);
            ++m_index;
            continue;
        }

        // Operateurs, du plus long au plus court.
        const auto match = [&](const char* text, std::size_t length) {
            if (m_index + length > m_source.Size()) {
                return false;
            }
            for (std::size_t part = 0; part < length; ++part) {
                if (m_source[m_index + part] != text[part]) {
                    return false;
                }
            }
            return true;
        };

        if (match("==", 2)) { Emit(TokenType::Equal, m_index, 2); m_index += 2; continue; }
        if (match("!=", 2)) { Emit(TokenType::NotEqual, m_index, 2); m_index += 2; continue; }
        if (match("<=", 2)) { Emit(TokenType::LessEqual, m_index, 2); m_index += 2; continue; }
        if (match(">=", 2)) { Emit(TokenType::GreaterEqual, m_index, 2); m_index += 2; continue; }
        if (match("&&", 2)) { Emit(TokenType::AndBinary, m_index, 2); m_index += 2; continue; }
        if (match("||", 2)) { Emit(TokenType::OrBinary, m_index, 2); m_index += 2; continue; }
        if (match("..", 2)) { Emit(TokenType::Concat, m_index, 2); m_index += 2; continue; }
        if (match("+=", 2)) { Emit(TokenType::PlusAssign, m_index, 2); m_index += 2; continue; }
        if (match("-=", 2)) { Emit(TokenType::MinusAssign, m_index, 2); m_index += 2; continue; }
        if (match("*=", 2)) { Emit(TokenType::StarAssign, m_index, 2); m_index += 2; continue; }
        if (match("/=", 2)) { Emit(TokenType::SlashAssign, m_index, 2); m_index += 2; continue; }
        if (match("%=", 2)) { Emit(TokenType::PercentAssign, m_index, 2); m_index += 2; continue; }

        TokenType single = TokenType::End;
        switch (character) {
        case '(': single = TokenType::LeftParen; break;
        case ')': single = TokenType::RightParen; break;
        case '{': single = TokenType::LeftBrace; break;
        case '}': single = TokenType::RightBrace; break;
        case '[': single = TokenType::LeftBracket; break;
        case ']': single = TokenType::RightBracket; break;
        case ',': single = TokenType::Comma; break;
        case '.': single = TokenType::Dot; break;
        case ';': single = TokenType::Semicolon; break;
        case ':': single = TokenType::Colon; break;
        case '|': single = TokenType::Pipe; break;
        case '+': single = TokenType::Plus; break;
        case '-': single = TokenType::Minus; break;
        case '*': single = TokenType::Star; break;
        case '/': single = TokenType::Slash; break;
        case '%': single = TokenType::Percent; break;
        case '^': single = TokenType::PowBinary; break;
        case '=': single = TokenType::Assign; break;
        case '<': single = TokenType::Less; break;
        case '>': single = TokenType::Greater; break;
        case '!': single = TokenType::Not; break;
        default: break;
        }
        if (single == TokenType::End) {
            return Fail("caractere inattendu");
        }
        Emit(single, m_index, 1);
        ++m_index;
    }

    Emit(TokenType::End, m_index, 0);
    return !m_failed;
}

const Token& Lexer::At(std::size_t index) const {
    if (index >= m_count) {
        return m_tokens[m_count != 0 ? m_count - 1 : 0];
    }
    return m_tokens[index];
}

bool DecodeString(core::StringView raw, core::BasicText<256>& output) {
    output.Clear();
    for (std::size_t index = 0; index < raw.Size(); ++index) {
        const char character = raw[index];
        if (character != '\\') {
            output.Append(character);
            continue;
        }
        if (index + 1 >= raw.Size()) {
            output.Append('\\');
            break;
        }
        const char escaped = raw[++index];
        switch (escaped) {
        case 'n': output.Append('\n'); break;
        case 't': output.Append('\t'); break;
        case 'r': output.Append('\r'); break;
        case '\\': output.Append('\\'); break;
        case '"': output.Append('"'); break;
        case '\'': output.Append('\''); break;
        case '0': output.Append('\0'); break;
        default:
            output.Append('\\');
            output.Append(escaped);
            break;
        }
    }
    return true;
}

} /* namespace aura::shell::lang */
