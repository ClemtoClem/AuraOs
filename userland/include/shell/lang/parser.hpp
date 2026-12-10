#pragma once

/**
 * @file parser.hpp
 * @brief Grammaire du langage Aura Shell.
 *
 * ```text
 * programme   := instruction*
 * instruction := let nom = expression
 *              | var nom = expression
 *              | const nom = expression
 *              | fn nom(parametres) bloc
 *              | class nom [extends nom] { membre* }
 *              | if expression bloc [else (if | bloc)]
 *              | while expression bloc
 *              | for nom in expression bloc
 *              | do bloc while expression
 *              | switch expression { (case expression bloc)* }
 *              | break | continue
 *              | return [expression]
 *              | expression
 * expression  := affectation ('|' affectation)*
 * affectation := logique [ '=' affectation ]
 * logique     := et ['||' et] ; et := xor ['&&' xor] ; xor := ...
 * ```
 *
 * L'affectation est a droite, la priorite classique s'applique. Le tube (`|`)
 * passe la valeur de gauche a l'appel de droite : c'est la seule concession
 * syntaxique a PowerShell, et elle suffit a composer des commandes.
 */

#include "core/text.hpp"
#include "shell/lang/ast.hpp"
#include "shell/lang/lexer.hpp"

namespace aura::shell::lang {

    class Parser {
    public:
        Parser(Lexer& lexer, NodeArena& nodes, NamePool& names, ValueArena& values);

        [[nodiscard]] bool Parse(NodeId& program);
        [[nodiscard]] const core::BasicText<192>& Error() const { return m_error; }
        [[nodiscard]] std::uint16_t ErrorLine() const { return m_error_line; }

    private:
        // --- Jetons ---
        [[nodiscard]] const Token& Current() const;
        [[nodiscard]] const Token& Peek(std::size_t offset = 1) const;
        void Advance();
        [[nodiscard]] bool Check(TokenType type) const;
        bool Match(TokenType type);
        bool Expect(TokenType type, const char* message);
        void SkipSeparators();

        [[nodiscard]] NodeId Make(NodeKind kind);
        bool Fail(const char* message);

        // --- Instructions ---
        [[nodiscard]] NodeId ParseStatement();
        [[nodiscard]] NodeId ParseStatementList(TokenType terminator, bool& closed);
        [[nodiscard]] NodeId ParseLet();
        [[nodiscard]] NodeId ParseBinding(bool constant);
        [[nodiscard]] NodeId ParseFunction();
        [[nodiscard]] NodeId ParseLambda();
        [[nodiscard]] NodeId ParseClass(bool abstract = false);
        [[nodiscard]] NodeId ParseIf();
        [[nodiscard]] NodeId ParseWhile();
        [[nodiscard]] NodeId ParseFor();
        [[nodiscard]] NodeId ParseDoWhile();
        [[nodiscard]] NodeId ParseSwitch();
        [[nodiscard]] NodeId ParseNamespace();
        [[nodiscard]] NodeId ParseEnum();
        [[nodiscard]] NodeId ParseBreak(bool is_continue);
        [[nodiscard]] NodeId ParseReturn();
        [[nodiscard]] NodeId ParseBlock();

        // --- Expressions ---
        [[nodiscard]] NodeId ParseExpression();
        [[nodiscard]] NodeId ParseAssignment();
        [[nodiscard]] NodeId ParsePipeline();
        [[nodiscard]] NodeId ParseOr();
        [[nodiscard]] NodeId ParseXor();
        [[nodiscard]] NodeId ParseAnd();
        [[nodiscard]] NodeId ParseEquality();
        [[nodiscard]] NodeId ParseComparison();
        [[nodiscard]] NodeId ParseConcat();
        [[nodiscard]] NodeId ParseAdditive();
        [[nodiscard]] NodeId ParseMultiplicative();
        [[nodiscard]] NodeId ParseUnary();
        [[nodiscard]] NodeId ParsePower();
        [[nodiscard]] NodeId ParsePostfix();
        [[nodiscard]] NodeId ParsePrimary();
        [[nodiscard]] NodeId ParseArguments();
        [[nodiscard]] NodeId ParseList();

        [[nodiscard]] bool IsAssignmentTarget(NodeId node) const;
        [[nodiscard]] bool IsTerminator(TokenType terminator) const;

        Lexer& m_lexer;
        NodeArena& m_nodes;
        NamePool& m_names;
        ValueArena& m_values;
        std::size_t m_index = 0;
        std::uint16_t m_loop_depth = 0;
        core::BasicText<192> m_error{};
        std::uint16_t m_error_line = 0;
        bool m_failed = false;
    };

} /* namespace aura::shell::lang */
