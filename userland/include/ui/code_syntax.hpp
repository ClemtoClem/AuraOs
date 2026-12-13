#pragma once

/**
 * @file code_syntax.hpp
 * @brief Langages de l'editeur de code : coloration, commentaires, indentation.
 *
 * Un langage connu de l'editeur se resume a trois choses : la coloration
 * (un `shell::SyntaxStyle` par octet, comme le terminal), la marque de
 * commentaire de ligne et la regle d'indentation apres un retour a la ligne.
 *
 * | Langage | Extensions                      | Commentaire | Coloration               |
 * | ------- | ------------------------------- | ----------- | ------------------------ |
 * | Text    | (autres)                        | aucun       | aucune                   |
 * | Aura    | .aura .ash .sh                  | `#`         | `shell::Highlight`       |
 * | C       | .c .h                           | `//`        | mots-cles C11/C23        |
 * | Cpp     | .cpp .cc .cxx .hpp .hh .hxx .inl| `//`        | mots-cles C++23          |
 *
 * Coloration C/C++ : directives du preprocesseur (style `Namespace`),
 * commentaires `//` et `/` `*`...`*` `/` sur plusieurs lignes, chaines
 * (y compris brutes `R"(...)"` en C++), caracteres, nombres (hexadecimal,
 * binaire, suffixes, separateur `'`), types de base, litteraux (`true`,
 * `nullptr`, `NULL`), appels de fonction, operateurs et parentheses.
 */

#include <cstddef>
#include <cstdint>

#include "lib/text.hpp"
#include "shell/highlight.hpp"

namespace aura::ui {

    enum class CodeLanguage : std::uint8_t { Text, AuraShell, C, Cpp };

    inline constexpr std::size_t CODE_LANGUAGE_COUNT = 4;

    /// Nom affiche : « Texte », « Aura Shell », « C », « C++ ».
    [[nodiscard]] const char* LanguageName(CodeLanguage language);
    /// Identifiant court : text, aura, c, cpp.
    [[nodiscard]] const char* LanguageId(CodeLanguage language);
    /// Langage d'apres l'identifiant court (`aura`, `aurash`, `c`, `cpp`, `c++`...).
    [[nodiscard]] CodeLanguage LanguageFromId(aura::kernel::lib::StringView id);
    /// Langage d'apres l'extension du chemin ; Text par defaut.
    [[nodiscard]] CodeLanguage LanguageFromPath(aura::kernel::lib::StringView path);
    /// Marque de commentaire de ligne ; vide pour le texte.
    [[nodiscard]] aura::kernel::lib::StringView CommentPrefix(CodeLanguage language);

    /**
     * @brief Colore `source` octet par octet.
     * @param styles Tableau d'au moins `source.Size()` entrees. Pour Text,
     *        tout est `Plain`.
     */
    void HighlightCode(CodeLanguage language, aura::kernel::lib::StringView source, shell::SyntaxStyle* styles);

    /// Indentation (en espaces) d'une ligne inseree apres `before`.
    [[nodiscard]] std::size_t CodeIndentAfter(CodeLanguage language, aura::kernel::lib::StringView before);

    /// Vrai si `word` est un mot-cle (hors types) du langage.
    [[nodiscard]] bool IsCodeKeyword(CodeLanguage language, aura::kernel::lib::StringView word);

} /* namespace aura::ui */
