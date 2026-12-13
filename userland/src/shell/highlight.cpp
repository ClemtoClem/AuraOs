#include "shell/highlight.hpp"

#include "shell/catalog.hpp"

namespace aura::shell {

namespace {

    using aura::kernel::lib::StringView;

    [[nodiscard]] bool IsIdentifierStart(char character) {
        return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
               character == '_';
    }

    [[nodiscard]] bool IsIdentifier(char character) {
        // Comme le lexer : `-` fait partie d'un identifiant (`list-files`).
        return IsIdentifierStart(character) || (character >= '0' && character <= '9') ||
               character == '-';
    }

    [[nodiscard]] bool IsDigit(char character) { return character >= '0' && character <= '9'; }

    [[nodiscard]] bool IsOperator(char character) {
        switch (character) {
        case '+': case '-': case '*': case '/': case '%': case '=': case '<': case '>':
        case '!': case '&': case '|': case '^': case '.': case ',': case ';': case ':':
            return true;
        default:
            return false;
        }
    }

    [[nodiscard]] bool IsOpening(char character) {
        return character == '(' || character == '[' || character == '{';
    }

    [[nodiscard]] bool IsClosing(char character) {
        return character == ')' || character == ']' || character == '}';
    }

    /// Premier caractere non blanc a partir de `index` (sur la meme ligne ou non).
    [[nodiscard]] char NextSignificant(StringView source, std::size_t index) {
        while (index < source.Size() && (source[index] == ' ' || source[index] == '\t')) ++index;
        return index < source.Size() ? source[index] : '\0';
    }

    /// Dernier caractere non blanc avant `index`.
    [[nodiscard]] char PreviousSignificant(StringView source, std::size_t index) {
        while (index > 0 && (source[index - 1] == ' ' || source[index - 1] == '\t')) --index;
        return index > 0 ? source[index - 1] : '\0';
    }

    /**
     * Balayage commun : appelle `mark(debut, longueur, style)` pour chaque
     * lexeme et tient la profondeur des blocs. `styles` peut etre nul.
     */
    SourceState Scan(StringView source, SyntaxStyle* styles) {
        SourceState state{};
        const auto mark = [&](std::size_t start, std::size_t length, SyntaxStyle style) {
            if (styles == nullptr) return;
            for (std::size_t index = start; index < start + length && index < source.Size(); ++index) {
                styles[index] = style;
            }
        };

        std::size_t index = 0;
        while (index < source.Size()) {
            const char character = source[index];

            if (character == '#' ||
                (character == '/' && index + 1 < source.Size() && source[index + 1] == '/')) {
                const std::size_t start = index;
                while (index < source.Size() && source[index] != '\n') ++index;
                mark(start, index - start, SyntaxStyle::Comment);
                continue;
            }
            if (character == '/' && index + 1 < source.Size() && source[index + 1] == '*') {
                const std::size_t start = index;
                index += 2;
                bool closed = false;
                while (index + 1 < source.Size()) {
                    if (source[index] == '*' && source[index + 1] == '/') {
                        index += 2;
                        closed = true;
                        break;
                    }
                    ++index;
                }
                if (!closed) {
                    index = source.Size();
                    state.block_comment = true;
                }
                mark(start, index - start, SyntaxStyle::Comment);
                continue;
            }
            if (character == '"' || character == '\'') {
                const std::size_t start = index++;
                bool closed = false;
                while (index < source.Size() && source[index] != '\n') {
                    if (source[index] == '\\' && index + 1 < source.Size() && source[index + 1] != '\n') {
                        index += 2;
                        continue;
                    }
                    if (source[index] == character) {
                        ++index;
                        closed = true;
                        break;
                    }
                    ++index;
                }
                mark(start, index - start, closed ? SyntaxStyle::String : SyntaxStyle::Error);
                continue;
            }
            if (IsDigit(character)) {
                const std::size_t start = index;
                if (character == '0' && index + 1 < source.Size() &&
                    (source[index + 1] == 'x' || source[index + 1] == 'X')) {
                    index += 2;
                }
                while (index < source.Size() &&
                       (IsDigit(source[index]) || (source[index] >= 'a' && source[index] <= 'f') ||
                        (source[index] >= 'A' && source[index] <= 'F'))) {
                    ++index;
                }
                mark(start, index - start, SyntaxStyle::Number);
                continue;
            }
            if (character == '$') {
                const std::size_t start = index++;
                while (index < source.Size() && IsIdentifier(source[index])) ++index;
                mark(start, index - start, SyntaxStyle::Variable);
                continue;
            }
            if (IsIdentifierStart(character)) {
                const std::size_t start = index;
                while (index < source.Size() && IsIdentifier(source[index])) ++index;
                const StringView word = source.Sub(start, index - start);
                const char after = NextSignificant(source, index);
                const char before = PreviousSignificant(source, start);
                SyntaxStyle style = SyntaxStyle::Plain;
                if (before != '.' && IsLiteralKeyword(word)) {
                    style = SyntaxStyle::Literal;
                } else if (before != '.' && IsKeyword(word)) {
                    style = SyntaxStyle::Keyword;
                } else if (before != '.' && after == '.' && IsNamespaceName(word)) {
                    style = SyntaxStyle::Namespace;
                } else if (after == '(') {
                    style = SyntaxStyle::Function;
                } else if (character >= 'A' && character <= 'Z') {
                    style = SyntaxStyle::Type;
                }
                mark(start, index - start, style);
                continue;
            }
            if (IsOpening(character)) {
                ++state.depth;
                mark(index, 1, SyntaxStyle::Bracket);
                ++index;
                continue;
            }
            if (IsClosing(character)) {
                if (state.depth == 0) {
                    state.unbalanced = true;
                    mark(index, 1, SyntaxStyle::Error);
                } else {
                    --state.depth;
                    mark(index, 1, SyntaxStyle::Bracket);
                }
                ++index;
                continue;
            }
            if (IsOperator(character)) {
                mark(index, 1, SyntaxStyle::Operator);
                ++index;
                continue;
            }
            // Blancs, retours a la ligne et octets UTF-8 hors chaine.
            mark(index, 1, SyntaxStyle::Plain);
            ++index;
        }
        return state;
    }

} /* namespace */

void Highlight(StringView source, SyntaxStyle* styles) {
    if (styles == nullptr) return;
    (void)Scan(source, styles);
}

SourceState Analyze(StringView source) { return Scan(source, nullptr); }

bool IsComplete(StringView source) {
    const SourceState state = Analyze(source);
    if (state.unbalanced) return true;
    return state.depth == 0 && !state.block_comment;
}

std::size_t IndentAfter(StringView before) {
    const SourceState state = Analyze(before);
    return state.depth * INDENT_WIDTH;
}

} /* namespace aura::shell */
