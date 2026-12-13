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

        // Contexte de type : apres `:` ou `->` (annotation), y compris apres
        // un mot de pointeur (`: own Point`), et entre les chevrons d'un
        // template (`max<T: comparable>`, `Boite<int>`).
        bool expect_type = false;
        std::size_t generic_depth = 0;

        std::size_t index = 0;
        while (index < source.Size()) {
            const char character = source[index];
            const bool blank = character == ' ' || character == '\t';
            if (!blank && !IsIdentifierStart(character)) {
                // Tout lexeme autre qu'un nom clot l'attente d'un type ; `:`
                // et `->` la rouvrent plus bas.
                expect_type = false;
            }
            if (character == '\n') generic_depth = 0;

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
                // Memes formes que le lexer : 0x2A, 0b101, 1_000, 1.5, 6.02e+23.
                const std::size_t start = index;
                const char prefix = index + 1 < source.Size() ? source[index + 1] : '\0';
                if (character == '0' && (prefix == 'x' || prefix == 'X' || prefix == 'b' || prefix == 'B')) {
                    index += 2;
                    while (index < source.Size() &&
                           (IsDigit(source[index]) || (source[index] >= 'a' && source[index] <= 'f') ||
                            (source[index] >= 'A' && source[index] <= 'F') || source[index] == '_')) {
                        ++index;
                    }
                } else {
                    while (index < source.Size() && (IsDigit(source[index]) || source[index] == '_')) ++index;
                    // `1..2` reste une concatenation : le point precede un chiffre.
                    if (index + 1 < source.Size() && source[index] == '.' && IsDigit(source[index + 1])) {
                        ++index;
                        while (index < source.Size() && (IsDigit(source[index]) || source[index] == '_')) ++index;
                    }
                    if (index < source.Size() && (source[index] == 'e' || source[index] == 'E')) {
                        std::size_t at = index + 1;
                        if (at < source.Size() && (source[at] == '+' || source[at] == '-')) ++at;
                        if (at < source.Size() && IsDigit(source[at])) {
                            index = at;
                            while (index < source.Size() && IsDigit(source[index])) ++index;
                        }
                    }
                }
                // Un nom colle a un nombre (`12ab`) est une erreur du lexer.
                const std::size_t end = index;
                if (index < source.Size() && IsIdentifierStart(source[index])) {
                    while (index < source.Size() && IsIdentifier(source[index])) ++index;
                }
                mark(start, end - start, SyntaxStyle::Number);
                if (index > end) mark(end, index - end, SyntaxStyle::Error);
                continue;
            }
            if (character == '@' && index + 1 < source.Size() && IsIdentifierStart(source[index + 1])) {
                // Attribut de declaration : @text.
                const std::size_t start = index++;
                while (index < source.Size() && IsIdentifier(source[index])) ++index;
                mark(start, index - start, SyntaxStyle::Keyword);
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
                const bool pointer_word = word == StringView{"own"} || word == StringView{"share"} ||
                                          word == StringView{"weak"} || word == StringView{"ref"};
                const bool type_context = expect_type || generic_depth > 0;
                SyntaxStyle style = SyntaxStyle::Plain;
                if (type_context && before != '.' && after != '(' &&
                    (IsTypeName(word) || IsConceptName(word))) {
                    // `fn` et `nil` sont aussi des types : `f: fn`, `-> nil`.
                    style = SyntaxStyle::Type;
                } else if (before != '.' && IsLiteralKeyword(word)) {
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
                // `: own Point` : le type suit le mot de pointeur.
                expect_type = expect_type && pointer_word;
                continue;
            }
            if (character == '-' && index + 1 < source.Size() && source[index + 1] == '>') {
                // Type de retour : `fn f() -> int`.
                mark(index, 2, SyntaxStyle::Operator);
                index += 2;
                expect_type = true;
                continue;
            }
            if (character == '<' && index > 0 && IsIdentifier(source[index - 1]) && index + 1 < source.Size() &&
                (IsIdentifierStart(source[index + 1]) || source[index + 1] == '>')) {
                // Chevron colle a un nom : parametres ou arguments de template.
                // `a < b` (avec blancs) reste une comparaison.
                ++generic_depth;
                mark(index, 1, SyntaxStyle::Bracket);
                ++index;
                continue;
            }
            if (character == '>' && generic_depth > 0) {
                --generic_depth;
                mark(index, 1, SyntaxStyle::Bracket);
                ++index;
                continue;
            }
            if (character == ':' && !(index + 1 < source.Size() && source[index + 1] == '=')) {
                mark(index, 1, SyntaxStyle::Operator);
                ++index;
                expect_type = true;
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
