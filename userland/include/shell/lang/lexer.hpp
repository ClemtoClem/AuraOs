#pragma once

/**
 * @file lexer.hpp
 * @brief Analyse lexicale du langage Aura Shell.
 *
 * La syntaxe emprunte a PowerShell ses noms de cmdlets (`system-info`,
 * `file-read`) et a un langage a classes ses declarations (`let`, `fn`,
 * `class`, `extends`). Le lexer n'a pas besoin de savoir laquelle des deux
 * traditions gagne : un identifiant peut contenir un tiret, un point reste un
 * operateur d'acces.
 */

#include <cstddef>
#include <cstdint>

#include "lib/text.hpp"
#include "shell/lang/value.hpp"

namespace aura::shell::lang {

    enum class TokenType : std::uint8_t {
        End,
        Newline,
        Identifier,
        Variable,
        Integer,
        String,

        Import,
        Export,
        Namespace,
        Let,
        Var,
        Const,
        Static,
        Fn,
        Class,
        Extends,
        Abstract,
        Interface,
        Implements,
        Factory,
        Override,
        Async,
        Await,
        If,
        Else,
        While,
        Do,// do { ... } while (...)
        For,
        In,
        Return,
        Break,
        Continue,
        New,
        True,
        False,
        Nil,
        Answer,// answer : resultat de la commande precedente
        // Pointeurs RAII (voir docs/COMPILER.md) :
        Own,    // own expr   : pointeur unique, detruit avec son proprietaire
        Share,  // share expr : pointeur partage, compte de references
        Weak,   // weak p     : pointeur faible, ne retient pas l'objet
        Ref,    // ref p      : emprunt, ne possede rien
        Move,   // move p     : transfert de propriete
        Drop,   // drop p     : liberation anticipee
        This,
        Super,
        Enum,
        Switch,
        Case,

        LeftParen,
        RightParen,
        LeftBrace,
        RightBrace,
        LeftBracket,
        RightBracket,
        Comma,
        Dot,
        Semicolon,
        Colon,
        Pipe,
        Concat,

        Plus,
        Minus,
        Star,
        Slash,
        Percent,
        Assign,
        PlusAssign,
        MinusAssign,
        StarAssign,
        SlashAssign,
        PercentAssign,
        Equal,
        NotEqual,
        Less,
        LessEqual,
        Greater,
        GreaterEqual,
        AndBinary,
        OrBinary,
        XorBinary,
        PowBinary,
        Not,
        Is,
        As,
        // Ajoutes en fin d'enumeration : les valeurs sont stockees dans les
        // fichiers .auc et ne doivent pas changer.
        Arrow,  // -> type de retour
        Float,  // litteral decimal : 1.5, 2e10, 6.02e+23
        At,     // @attribut devant une declaration : @text enum Couleur { ... }
    };

    struct Token {
        TokenType type = TokenType::End;
        std::uint32_t offset = 0;
        std::uint16_t length = 0;
        std::uint16_t line = 1;
        std::int64_t number = 0;
    };

    inline constexpr std::size_t MAX_TOKENS = 4096;

    class Lexer {
    public:
        Lexer(aura::kernel::lib::StringView source, NamePool& names);

        /// Reutilise l'instance pour une nouvelle commande.
        void Reset(aura::kernel::lib::StringView source);

        bool Scan();
        [[nodiscard]] const Token& At(std::size_t index) const;
        [[nodiscard]] std::size_t Count() const { return m_count; }
        [[nodiscard]] const aura::kernel::lib::BasicText<192>& Error() const { return m_error; }
        [[nodiscard]] std::uint16_t ErrorLine() const { return m_error_line; }
        [[nodiscard]] aura::kernel::lib::StringView Source() const { return m_source; }

    private:
        void Emit(TokenType type, std::size_t offset, std::size_t length);
        bool Fail(const char* message);
        [[nodiscard]] static bool IsIdentifierStart(char character);
        [[nodiscard]] static bool IsIdentifier(char character);
        static TokenType Keyword(aura::kernel::lib::StringView text);

        aura::kernel::lib::StringView m_source;
        NamePool& m_names;
        Token m_tokens[MAX_TOKENS]{};
        std::size_t m_count = 0;
        std::size_t m_index = 0;
        std::uint16_t m_line = 1;
        aura::kernel::lib::BasicText<192> m_error{};
        std::uint16_t m_error_line = 1;
        bool m_failed = false;
    };

    /// Decode les echappements d'un litteral de chaine.
    [[nodiscard]] bool DecodeString(aura::kernel::lib::StringView raw, aura::kernel::lib::BasicText<256>& output);

} /* namespace aura::shell::lang */
