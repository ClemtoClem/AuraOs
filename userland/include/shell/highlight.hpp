#pragma once

/**
 * @file highlight.hpp
 * @brief Analyse legere d'une saisie Aura Shell : coloration, blocs ouverts,
 *        indentation.
 *
 * Le terminal colore la ligne a chaque frappe et doit savoir, quand on appuie
 * sur Entree, si la commande est terminee ou si un bloc reste ouvert (comme
 * l'invite `...` de Python). Le lexer de l'interpreteur ne convient pas : il
 * s'arrete a la premiere erreur, interne les noms et vit dans le service de
 * shell. Ce module refait un balayage tolerant, sans allocation, qui suit les
 * memes regles lexicales (identifiants avec `-`, chaines sur une ligne,
 * commentaires `#`, `//` et de bloc). Les types sont reconnus apres `:` et
 * `->` et entre les chevrons d'un template (`max<T: comparable>`).
 */

#include <cstddef>
#include <cstdint>

#include "lib/text.hpp"

namespace aura::shell {

    enum class SyntaxStyle : std::uint8_t {
        Plain,
        Keyword,    ///< let, fn, for...
        Literal,    ///< true, false, nil
        Number,
        String,
        Comment,
        Namespace,  ///< file, system... devant un point
        Function,   ///< nom suivi d'une parenthese : appel
        Type,       ///< nom en majuscule, type ou concept en position de type
        Variable,   ///< $nom
        Operator,
        Bracket,
        Error,      ///< chaine non terminee, parenthese fermante en trop
    };

    inline constexpr std::size_t SYNTAX_STYLE_COUNT = 13;

    /**
     * @brief Colore `source` octet par octet.
     * @param styles Tableau d'au moins `source.Size()` entrees.
     */
    void Highlight(aura::kernel::lib::StringView source, SyntaxStyle* styles);

    struct SourceState {
        std::size_t depth = 0;        ///< parentheses, crochets et accolades ouverts
        bool block_comment = false;   ///< `/*` sans `*/`
        bool unbalanced = false;      ///< fermante sans ouvrante
    };

    /// Etat a la fin de `source`.
    [[nodiscard]] SourceState Analyze(aura::kernel::lib::StringView source);

    /**
     * @brief Vrai si la saisie peut partir telle quelle.
     *
     * Faux tant qu'un bloc, une liste, un appel ou un commentaire de bloc
     * reste ouvert : Entree ajoute alors une ligne. Une fermante en trop rend
     * la saisie « complete » : l'interpreteur signalera l'erreur.
     */
    [[nodiscard]] bool IsComplete(aura::kernel::lib::StringView source);

    /// Largeur d'un niveau d'indentation automatique.
    inline constexpr std::size_t INDENT_WIDTH = 4;

    /**
     * @brief Indentation (en espaces) d'une nouvelle ligne inseree apres
     *        `before`, selon les blocs ouverts.
     */
    [[nodiscard]] std::size_t IndentAfter(aura::kernel::lib::StringView before);

} /* namespace aura::shell */
