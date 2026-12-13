#include "ui/code_syntax.hpp"

namespace aura::ui {

namespace {

    using aura::kernel::lib::StringView;
    using shell::SyntaxStyle;

    // Mots-cles communs au C et au C++ (C23 compris), hors types de base.
    constexpr const char* C_KEYWORDS[] = {
        "auto", "break", "case", "const", "continue", "default", "do", "else", "enum", "extern",
        "for", "goto", "if", "inline", "register", "restrict", "return", "sizeof", "static",
        "struct", "switch", "typedef", "union", "volatile", "while", "_Alignas", "_Alignof",
        "_Atomic", "_Generic", "_Noreturn", "_Static_assert", "_Thread_local", "alignas",
        "alignof", "constexpr", "static_assert", "thread_local", "typeof", "typeof_unqual",
    };

    constexpr const char* CPP_KEYWORDS[] = {
        "and", "and_eq", "asm", "bitand", "bitor", "catch", "class", "co_await", "co_return",
        "co_yield", "compl", "concept", "consteval", "constinit", "const_cast", "decltype",
        "delete", "dynamic_cast", "explicit", "export", "final", "friend", "import", "module",
        "mutable", "namespace", "new", "noexcept", "not", "not_eq", "operator", "or", "or_eq",
        "override", "private", "protected", "public", "reinterpret_cast", "requires",
        "static_cast", "template", "this", "throw", "try", "typeid", "typename", "using",
        "virtual", "xor", "xor_eq",
    };

    constexpr const char* C_TYPES[] = {
        "char", "double", "float", "int", "long", "short", "signed", "unsigned", "void", "bool",
        "_Bool", "_Complex", "_BitInt", "FILE",
    };

    constexpr const char* CPP_TYPES[] = {"wchar_t", "char8_t", "char16_t", "char32_t"};

    constexpr const char* C_LITERALS[] = {"true", "false", "nullptr", "NULL"};

    template <std::size_t N>
    [[nodiscard]] bool In(const char* const (&list)[N], StringView word) {
        for (const char* entry : list) {
            if (StringView{entry} == word) return true;
        }
        return false;
    }

    [[nodiscard]] bool IsIdentifierStart(char character) {
        return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
               character == '_' || (static_cast<unsigned char>(character) & 0x80u) != 0;
    }

    [[nodiscard]] bool IsDigit(char character) { return character >= '0' && character <= '9'; }

    [[nodiscard]] bool IsIdentifier(char character) { return IsIdentifierStart(character) || IsDigit(character); }

    [[nodiscard]] bool IsSpace(char character) {
        return character == ' ' || character == '\t' || character == '\r';
    }

    [[nodiscard]] bool EndsWith(StringView text, StringView suffix) {
        return text.Size() >= suffix.Size() && text.Sub(text.Size() - suffix.Size(), suffix.Size()) == suffix;
    }

    void Fill(SyntaxStyle* styles, std::size_t from, std::size_t to, SyntaxStyle style) {
        for (std::size_t index = from; index < to; ++index) styles[index] = style;
    }

    /// Fin d'une chaine ou d'un caractere ouvert en `start` par `quote`.
    /// @returns position apres la fermante, ou fin de ligne (`closed` faux).
    [[nodiscard]] std::size_t QuotedEnd(StringView source, std::size_t start, char quote, bool& closed) {
        std::size_t index = start + 1;
        closed = false;
        while (index < source.Size() && source[index] != '\n') {
            if (source[index] == '\\' && index + 1 < source.Size()) {
                index += 2;
                continue;
            }
            if (source[index] == quote) {
                closed = true;
                return index + 1;
            }
            ++index;
        }
        return index;
    }

    void HighlightC(StringView source, SyntaxStyle* styles, bool cpp) {
        const std::size_t size = source.Size();
        Fill(styles, 0, size, SyntaxStyle::Plain);
        bool line_start = true;     // seuls des blancs depuis le debut de ligne
        bool in_directive = false;  // ligne de preprocesseur
        bool include_path = false;  // apres #include : <...> est un chemin
        std::size_t index = 0;
        while (index < size) {
            const char character = source[index];
            if (character == '\n') {
                // Une directive se prolonge par une barre oblique inverse finale.
                const bool continued = index > 0 && source[index - 1] == '\\';
                if (!continued) {
                    in_directive = false;
                    include_path = false;
                }
                line_start = true;
                ++index;
                continue;
            }
            if (IsSpace(character)) {
                ++index;
                continue;
            }
            // Commentaires.
            if (character == '/' && index + 1 < size && source[index + 1] == '/') {
                std::size_t end = index;
                while (end < size && source[end] != '\n') ++end;
                Fill(styles, index, end, SyntaxStyle::Comment);
                index = end;
                continue;
            }
            if (character == '/' && index + 1 < size && source[index + 1] == '*') {
                std::size_t end = index + 2;
                while (end + 1 < size && !(source[end] == '*' && source[end + 1] == '/')) ++end;
                end = end + 1 < size ? end + 2 : size;
                Fill(styles, index, end, SyntaxStyle::Comment);
                index = end;
                continue;
            }
            const bool at_line_start = line_start;
            line_start = false;
            // Directive : `#`, blancs, nom.
            if (character == '#' && at_line_start) {
                std::size_t end = index + 1;
                while (end < size && IsSpace(source[end])) ++end;
                const std::size_t name = end;
                while (end < size && IsIdentifier(source[end])) ++end;
                Fill(styles, index, end, SyntaxStyle::Namespace);
                const StringView directive = source.Sub(name, end - name);
                in_directive = true;
                include_path = directive == StringView{"include"} || directive == StringView{"include_next"} ||
                               directive == StringView{"import"} || directive == StringView{"embed"};
                index = end;
                continue;
            }
            if (include_path && character == '<') {
                std::size_t end = index + 1;
                while (end < size && source[end] != '>' && source[end] != '\n') ++end;
                if (end < size && source[end] == '>') ++end;
                Fill(styles, index, end, SyntaxStyle::String);
                index = end;
                continue;
            }
            // Chaines et caracteres.
            if (character == '"' || character == '\'') {
                bool closed = false;
                const std::size_t end = QuotedEnd(source, index, character, closed);
                Fill(styles, index, end, closed ? SyntaxStyle::String : SyntaxStyle::Error);
                index = end;
                continue;
            }
            // Nombres : 42, 0x2A, 0b101, 1'000, 3.14e-2f, .5
            if (IsDigit(character) || (character == '.' && index + 1 < size && IsDigit(source[index + 1]))) {
                std::size_t end = index + 1;
                while (end < size) {
                    const char next = source[end];
                    const char previous = source[end - 1];
                    if (IsIdentifier(next) || next == '.') {
                        ++end;
                    } else if (cpp && next == '\'' && end + 1 < size && IsIdentifier(source[end + 1])) {
                        ++end;
                    } else if ((next == '+' || next == '-') &&
                               (previous == 'e' || previous == 'E' || previous == 'p' || previous == 'P') &&
                               !(source[index] == '0' && index + 1 < size &&
                                 (source[index + 1] == 'x' || source[index + 1] == 'X') &&
                                 (previous == 'e' || previous == 'E'))) {
                        ++end;
                    } else {
                        break;
                    }
                }
                Fill(styles, index, end, SyntaxStyle::Number);
                index = end;
                continue;
            }
            if (IsIdentifierStart(character)) {
                std::size_t end = index + 1;
                while (end < size && IsIdentifier(source[end])) ++end;
                const StringView word = source.Sub(index, end - index);
                // Chaine brute C++ : R"delim( ... )delim", avec prefixe u8R, LR...
                if (cpp && end < size && source[end] == '"' && word.Size() <= 3 && word[word.Size() - 1] == 'R') {
                    std::size_t open = end + 1;
                    while (open < size && source[open] != '(' && source[open] != '\n' && open - end <= 17) ++open;
                    if (open < size && source[open] == '(') {
                        const StringView delimiter = source.Sub(end + 1, open - end - 1);
                        std::size_t close = open + 1;
                        bool closed = false;
                        while (close < size) {
                            if (source[close] == ')' && close + 1 + delimiter.Size() < size &&
                                source.Sub(close + 1, delimiter.Size()) == delimiter &&
                                source[close + 1 + delimiter.Size()] == '"') {
                                close += delimiter.Size() + 2;
                                closed = true;
                                break;
                            }
                            ++close;
                        }
                        Fill(styles, index, close, closed ? SyntaxStyle::String : SyntaxStyle::Error);
                        index = close;
                        continue;
                    }
                }
                SyntaxStyle style = SyntaxStyle::Plain;
                if (in_directive && word == StringView{"defined"}) {
                    style = SyntaxStyle::Namespace;
                } else if (In(C_LITERALS, word)) {
                    style = SyntaxStyle::Literal;
                } else if (In(C_KEYWORDS, word) || (cpp && In(CPP_KEYWORDS, word))) {
                    style = SyntaxStyle::Keyword;
                } else if (In(C_TYPES, word) || (cpp && In(CPP_TYPES, word)) || EndsWith(word, StringView{"_t"})) {
                    style = SyntaxStyle::Type;
                } else {
                    std::size_t next = end;
                    while (next < size && IsSpace(source[next])) ++next;
                    if (next < size && source[next] == '(') {
                        style = SyntaxStyle::Function;
                    } else if (word[0] >= 'A' && word[0] <= 'Z') {
                        // Majuscule : type ou macro, selon l'usage courant.
                        style = SyntaxStyle::Type;
                    }
                }
                Fill(styles, index, end, style);
                index = end;
                continue;
            }
            if (character == '(' || character == ')' || character == '[' || character == ']' ||
                character == '{' || character == '}') {
                styles[index] = SyntaxStyle::Bracket;
            } else if (character != ';' && character != ',') {
                styles[index] = SyntaxStyle::Operator;
            }
            ++index;
        }
    }

    /// Indentation de la ligne qui contient la fin de `before`.
    [[nodiscard]] std::size_t CurrentIndent(StringView before) {
        std::size_t start = before.Size();
        while (start > 0 && before[start - 1] != '\n') --start;
        std::size_t indent = 0;
        while (start + indent < before.Size() && before[start + indent] == ' ') ++indent;
        return indent;
    }

} /* namespace */

const char* LanguageName(CodeLanguage language) {
    switch (language) {
    case CodeLanguage::AuraShell: return "Aura Shell";
    case CodeLanguage::C: return "C";
    case CodeLanguage::Cpp: return "C++";
    case CodeLanguage::Text: break;
    }
    return "Texte";
}

const char* LanguageId(CodeLanguage language) {
    switch (language) {
    case CodeLanguage::AuraShell: return "aura";
    case CodeLanguage::C: return "c";
    case CodeLanguage::Cpp: return "cpp";
    case CodeLanguage::Text: break;
    }
    return "text";
}

CodeLanguage LanguageFromId(StringView id) {
    if (id == StringView{"aura"} || id == StringView{"aurash"} || id == StringView{"shell"}) return CodeLanguage::AuraShell;
    if (id == StringView{"c"}) return CodeLanguage::C;
    if (id == StringView{"cpp"} || id == StringView{"c++"} || id == StringView{"cxx"}) return CodeLanguage::Cpp;
    return CodeLanguage::Text;
}

CodeLanguage LanguageFromPath(StringView path) {
    std::size_t dot = path.Size();
    while (dot > 0 && path[dot - 1] != '.' && path[dot - 1] != '/') --dot;
    if (dot == 0 || path[dot - 1] != '.') return CodeLanguage::Text;
    const StringView extension = path.Sub(dot, path.Size() - dot);
    constexpr const char* AURA[] = {"aura", "ash", "sh"};
    constexpr const char* C[] = {"c", "h"};
    constexpr const char* CPP[] = {"cpp", "cc", "cxx", "c++", "hpp", "hh", "hxx", "h++", "inl", "ipp", "tpp"};
    if (In(AURA, extension)) return CodeLanguage::AuraShell;
    if (In(C, extension)) return CodeLanguage::C;
    if (In(CPP, extension)) return CodeLanguage::Cpp;
    return CodeLanguage::Text;
}

StringView CommentPrefix(CodeLanguage language) {
    switch (language) {
    case CodeLanguage::AuraShell: return StringView{"#"};
    case CodeLanguage::C:
    case CodeLanguage::Cpp: return StringView{"//"};
    case CodeLanguage::Text: break;
    }
    return StringView{};
}

void HighlightCode(CodeLanguage language, StringView source, SyntaxStyle* styles) {
    switch (language) {
    case CodeLanguage::AuraShell: shell::Highlight(source, styles); return;
    case CodeLanguage::C: HighlightC(source, styles, false); return;
    case CodeLanguage::Cpp: HighlightC(source, styles, true); return;
    case CodeLanguage::Text: break;
    }
    Fill(styles, 0, source.Size(), SyntaxStyle::Plain);
}

std::size_t CodeIndentAfter(CodeLanguage language, StringView before) {
    if (language == CodeLanguage::AuraShell) return shell::IndentAfter(before);
    const std::size_t indent = CurrentIndent(before);
    if (language == CodeLanguage::Text) return indent;
    // C, C++ : un niveau de plus apres une ouvrante en fin de ligne
    // (commentaire de fin de ligne ignore).
    std::size_t start = before.Size();
    while (start > 0 && before[start - 1] != '\n') --start;
    StringView line = before.Sub(start, before.Size() - start);
    for (std::size_t index = 0; index + 1 < line.Size(); ++index) {
        if (line[index] == '/' && line[index + 1] == '/') {
            line = line.Sub(0, index);
            break;
        }
    }
    std::size_t end = line.Size();
    while (end > 0 && IsSpace(line[end - 1])) --end;
    if (end == 0) return indent;
    const char last = line[end - 1];
    if (last == '{' || last == '(' || last == '[') return indent + shell::INDENT_WIDTH;
    // `case x:`, `public:`, `default:`
    if (last == ':' && language == CodeLanguage::Cpp) {
        const StringView trimmed = line.Sub(indent, end - indent);
        if (trimmed.StartsWith(StringView{"case "}) || trimmed == StringView{"default:"} ||
            trimmed == StringView{"public:"} || trimmed == StringView{"private:"} ||
            trimmed == StringView{"protected:"}) {
            return indent + shell::INDENT_WIDTH;
        }
    }
    return indent;
}

bool IsCodeKeyword(CodeLanguage language, StringView word) {
    switch (language) {
    case CodeLanguage::C: return In(C_KEYWORDS, word);
    case CodeLanguage::Cpp: return In(C_KEYWORDS, word) || In(CPP_KEYWORDS, word);
    case CodeLanguage::AuraShell:
    case CodeLanguage::Text: break;
    }
    return false;
}

} /* namespace aura::ui */
