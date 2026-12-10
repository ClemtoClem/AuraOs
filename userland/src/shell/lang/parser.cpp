#include "shell/lang/parser.hpp"

namespace aura::shell::lang {

Parser::Parser(Lexer& lexer, NodeArena& nodes, NamePool& names, ValueArena& values)
    : m_lexer(lexer), m_nodes(nodes), m_names(names), m_values(values) {}

const Token& Parser::Current() const {
    return m_lexer.At(m_index);
}

const Token& Parser::Peek(std::size_t offset) const {
    return m_lexer.At(m_index + offset);
}

void Parser::Advance() {
    if (Current().type != TokenType::End) {
        ++m_index;
    }
}

bool Parser::Check(TokenType type) const {
    return Current().type == type;
}

bool Parser::Match(TokenType type) {
    if (Check(type)) {
        Advance();
        return true;
    }
    return false;
}

bool Parser::Expect(TokenType type, const char* message) {
    if (Match(type)) {
        return true;
    }
    return Fail(message);
}

bool Parser::Fail(const char* message) {
    if (!m_failed) {
        m_failed = true;
        m_error.Assign(message);
        m_error_line = Current().line;
    }
    return false;
}

void Parser::SkipSeparators() {
    while (Check(TokenType::Newline) || Check(TokenType::Semicolon)) {
        Advance();
    }
}

NodeId Parser::Make(NodeKind kind) {
    const NodeId id = m_nodes.Allocate(kind, Current().line);
    if (id == INVALID_NODE) {
        (void)Fail("programme trop long : arbre syntaxique plein");
    }
    return id;
}

bool Parser::IsTerminator(TokenType terminator) const {
    return Current().type == terminator || Current().type == TokenType::End;
}

bool Parser::IsAssignmentTarget(NodeId node) const {
    if (node == INVALID_NODE) {
        return false;
    }
    const NodeKind kind = m_nodes.At(node).kind;
    return kind == NodeKind::Variable || kind == NodeKind::Member ||
           kind == NodeKind::Index;
}

// ============================================================================
// PROGRAMME ET INSTRUCTIONS
// ============================================================================

bool Parser::Parse(NodeId& program) {
    program = INVALID_NODE;
    SkipSeparators();

    NodeId first = INVALID_NODE;
    NodeId last = INVALID_NODE;
    while (!Check(TokenType::End)) {
        const NodeId statement = ParseStatement();
        if (statement == INVALID_NODE) {
            return false;
        }
        if (first == INVALID_NODE) {
            first = statement;
        } else {
            m_nodes.At(last).next = statement;
        }
        last = statement;
        SkipSeparators();
    }
    program = first;
    return !m_failed;
}

NodeId Parser::ParseStatementList(TokenType terminator, bool& closed) {
    NodeId first = INVALID_NODE;
    NodeId last = INVALID_NODE;
    closed = false;
    SkipSeparators();

    while (!IsTerminator(terminator)) {
        if (Check(TokenType::RightBrace) && terminator != TokenType::RightBrace) {
            (void)Fail("accolade fermante inattendue");
            return INVALID_NODE;
        }
        const NodeId statement = ParseStatement();
        if (statement == INVALID_NODE) {
            return INVALID_NODE;
        }
        if (first == INVALID_NODE) {
            first = statement;
        } else {
            m_nodes.At(last).next = statement;
        }
        last = statement;
        SkipSeparators();
    }

    if (Check(terminator)) {
        Advance();
        closed = true;
    } else {
        (void)Fail("fin de bloc attendue");
    }
    return first;
}

NodeId Parser::ParseBlock() {
    if (!Expect(TokenType::LeftBrace, "accolade ouvrante attendue")) {
        return INVALID_NODE;
    }
    bool closed = false;
    return ParseStatementList(TokenType::RightBrace, closed);
}

NodeId Parser::ParseStatement() {
    SkipSeparators();
    switch (Current().type) {
    case TokenType::Let:
    case TokenType::Var: return ParseBinding(false);
    case TokenType::Const: return ParseBinding(true);
    case TokenType::Fn: return ParseFunction();
    case TokenType::Class: return ParseClass(false);
    case TokenType::Abstract: {
        Advance();
        if (!Check(TokenType::Class)) {
            (void)Fail("'class' attendu apres abstract");
            return INVALID_NODE;
        }
        return ParseClass(true);
    }
    case TokenType::If: return ParseIf();
    case TokenType::While: return ParseWhile();
    case TokenType::For: return ParseFor();
    case TokenType::Do: return ParseDoWhile();
    case TokenType::Switch: return ParseSwitch();
    case TokenType::Namespace: return ParseNamespace();
    case TokenType::Enum: return ParseEnum();
    case TokenType::Break: return ParseBreak(false);
    case TokenType::Continue: return ParseBreak(true);
    case TokenType::Return: return ParseReturn();
    case TokenType::RightBrace:
        (void)Fail("instruction attendue");
        return INVALID_NODE;
    default: break;
    }

    NodeId expression = ParseExpression();
    if (expression == INVALID_NODE) {
        return INVALID_NODE;
    }

    // Forme PowerShell : `echo bonjour`, `file.read /etc/version`.
    // Une juxtaposition d'une cible appelable et d'une expression est un
    // appel. La forme parenthee reste disponible — et obligatoire pour un
    // appel sans argument.
    const auto is_argument_start = [](TokenType type) {
        return type == TokenType::String || type == TokenType::Integer ||
               type == TokenType::True || type == TokenType::False ||
               type == TokenType::Nil || type == TokenType::Identifier ||
               type == TokenType::Variable || type == TokenType::LeftBracket;
    };
    const NodeKind expression_kind = m_nodes.At(expression).kind;
    if (is_argument_start(Current().type) &&
        (expression_kind == NodeKind::Variable || expression_kind == NodeKind::Member ||
         expression_kind == NodeKind::Call || expression_kind == NodeKind::Index)) {
        NodeId arguments_first = INVALID_NODE;
        NodeId arguments_last = INVALID_NODE;
        while (is_argument_start(Current().type)) {
            NodeId value = INVALID_NODE;
            const bool bare_word =
                Check(TokenType::Identifier) &&
                Peek(1).type != TokenType::Dot &&
                Peek(1).type != TokenType::LeftParen &&
                Peek(1).type != TokenType::LeftBracket;
            if (bare_word) {
                const Token word = Current();
                core::BasicText<256> decoded;
                decoded.Assign(m_lexer.Source().Sub(word.offset, word.length));
                Value text;
                if (!m_values.MakeText(decoded.View(), text)) {
                    (void)Fail("trop de chaines litterales");
                    return INVALID_NODE;
                }
                Advance();
                value = Make(NodeKind::TextLiteral);
                if (value == INVALID_NODE) {
                    return INVALID_NODE;
                }
                m_nodes.At(value).text = text.index;
            } else {
                value = ParseExpression();
                if (value == INVALID_NODE) {
                    return INVALID_NODE;
                }
            }
            const NodeId argument = Make(NodeKind::Argument);
            if (argument == INVALID_NODE) {
                return INVALID_NODE;
            }
            m_nodes.At(argument).a = value;
            if (arguments_first == INVALID_NODE) {
                arguments_first = argument;
            } else {
                m_nodes.At(arguments_last).next = argument;
            }
            arguments_last = argument;
        }
        const NodeId call = Make(NodeKind::Call);
        if (call == INVALID_NODE) {
            return INVALID_NODE;
        }
        m_nodes.At(call).a = expression;
        m_nodes.At(call).b = arguments_first;
        expression = call;
    }

    const NodeId statement = Make(NodeKind::Expression);
    if (statement == INVALID_NODE) {
        return INVALID_NODE;
    }
    m_nodes.At(statement).a = expression;
    return statement;
}

NodeId Parser::ParseLet() {
    return ParseBinding(false);
}

NodeId Parser::ParseBinding(bool constant) {
    Advance(); // let / var / const
    if (!Check(TokenType::Identifier) && !Check(TokenType::Variable)) {
        (void)Fail("nom de variable attendu");
        return INVALID_NODE;
    }
    const Token name_token = Current();
    const core::StringView name_text =
        m_lexer.Source().Sub(name_token.offset, name_token.length);
    const NameId name = m_names.Intern(name_text);
    if (name == INVALID_NAME) {
        (void)Fail("trop de noms dans le programme");
        return INVALID_NODE;
    }
    Advance();
    NodeId value = INVALID_NODE;
    if (Match(TokenType::Assign)) {
        value = ParseExpression();
        if (value == INVALID_NODE) {
            return INVALID_NODE;
        }
    } else {
        value = Make(NodeKind::NilLiteral);
        if (value == INVALID_NODE) {
            return INVALID_NODE;
        }
    }
    const NodeId node = Make(NodeKind::Let);
    if (node == INVALID_NODE) {
        return INVALID_NODE;
    }
    m_nodes.At(node).name = name;
    m_nodes.At(node).a = value;
    m_nodes.At(node).c = constant ? 1 : 0;
    return node;
}

NodeId Parser::ParseLambda() {
    Advance(); // fn
    if (!Expect(TokenType::LeftParen, "'(' attendue apres fn")) {
        return INVALID_NODE;
    }
    NodeId params_first = INVALID_NODE;
    NodeId params_last = INVALID_NODE;
    std::uint16_t count = 0;
    while (!Check(TokenType::RightParen)) {
        if (!Check(TokenType::Identifier) && !Check(TokenType::Variable)) {
            (void)Fail("nom de parametre attendu");
            return INVALID_NODE;
        }
        const Token param = Current();
        const NameId param_name = m_names.Intern(
            m_lexer.Source().Sub(param.offset, param.length));
        Advance();
        const NodeId parameter = Make(NodeKind::Parameter);
        if (parameter == INVALID_NODE) {
            return INVALID_NODE;
        }
        m_nodes.At(parameter).name = param_name;
        if (params_first == INVALID_NODE) {
            params_first = parameter;
        } else {
            m_nodes.At(params_last).next = parameter;
        }
        params_last = parameter;
        ++count;
        if (!Match(TokenType::Comma)) {
            break;
        }
    }
    if (!Expect(TokenType::RightParen, "')' attendue apres les parametres")) {
        return INVALID_NODE;
    }
    if (!Check(TokenType::LeftBrace)) {
        (void)Fail("corps de lambda attendu");
        return INVALID_NODE;
    }
    const std::uint16_t outer_loop_depth = m_loop_depth;
    m_loop_depth = 0;
    const NodeId body = ParseBlock();
    m_loop_depth = outer_loop_depth;
    if (body == INVALID_NODE && m_failed) {
        return INVALID_NODE;
    }
    const NodeId node = Make(NodeKind::Lambda);
    if (node == INVALID_NODE) {
        return INVALID_NODE;
    }
    m_nodes.At(node).a = params_first;
    m_nodes.At(node).b = body;
    m_nodes.At(node).count = count;
    return node;
}

NodeId Parser::ParseFunction() {
    Advance(); // fn
    if (!Check(TokenType::Identifier)) {
        (void)Fail("nom de fonction attendu");
        return INVALID_NODE;
    }
    const Token name_token = Current();
    const NameId name = m_names.Intern(
        m_lexer.Source().Sub(name_token.offset, name_token.length));
    Advance();

    if (!Expect(TokenType::LeftParen, "'(' attendu apres le nom de fonction")) {
        return INVALID_NODE;
    }

    NodeId params_first = INVALID_NODE;
    NodeId params_last = INVALID_NODE;
    std::uint16_t count = 0;
    while (!Check(TokenType::RightParen)) {
        if (!Check(TokenType::Identifier) && !Check(TokenType::Variable)) {
            (void)Fail("nom de parametre attendu");
            return INVALID_NODE;
        }
        const Token param = Current();
        const NameId param_name = m_names.Intern(
            m_lexer.Source().Sub(param.offset, param.length));
        Advance();
        const NodeId parameter = Make(NodeKind::Parameter);
        if (parameter == INVALID_NODE) {
            return INVALID_NODE;
        }
        m_nodes.At(parameter).name = param_name;
        if (params_first == INVALID_NODE) {
            params_first = parameter;
        } else {
            m_nodes.At(params_last).next = parameter;
        }
        params_last = parameter;
        ++count;
        if (!Match(TokenType::Comma)) {
            break;
        }
    }
    if (!Expect(TokenType::RightParen, "')' attendue apres les parametres")) {
        return INVALID_NODE;
    }

    if (!Check(TokenType::LeftBrace)) {
        (void)Fail("corps de fonction attendu");
        return INVALID_NODE;
    }
    const std::uint16_t outer_loop_depth = m_loop_depth;
    m_loop_depth = 0;
    const NodeId body = ParseBlock();
    m_loop_depth = outer_loop_depth;
    if (body == INVALID_NODE && m_failed) {
        return INVALID_NODE;
    }

    const NodeId node = Make(NodeKind::FunctionDecl);
    if (node == INVALID_NODE) {
        return INVALID_NODE;
    }
    m_nodes.At(node).name = name;
    m_nodes.At(node).a = params_first;
    m_nodes.At(node).b = body;
    m_nodes.At(node).count = count;
    return node;
}

NodeId Parser::ParseClass(bool abstract) {
    Advance(); // class
    if (!Check(TokenType::Identifier)) {
        (void)Fail("nom de classe attendu");
        return INVALID_NODE;
    }
    const Token name_token = Current();
    const NameId name = m_names.Intern(
        m_lexer.Source().Sub(name_token.offset, name_token.length));
    Advance();

    NameId parent = INVALID_NAME;
    if (Match(TokenType::Extends)) {
        if (!Check(TokenType::Identifier)) {
            (void)Fail("nom de classe parente attendu");
            return INVALID_NODE;
        }
        const Token parent_token = Current();
        parent = m_names.Intern(
            m_lexer.Source().Sub(parent_token.offset, parent_token.length));
        Advance();
        // Les bases multiples (natives) ne sont pas disponibles dans AuraOS.
        if (Match(TokenType::Comma)) {
            (void)Fail("une seule classe parente est supportee");
            return INVALID_NODE;
        }
    }
    if (Match(TokenType::Implements)) {
        // Syntaxe acceptee ; les interfaces ne sont pas encore verifiees.
        do {
            if (!Check(TokenType::Identifier)) {
                (void)Fail("nom d'interface attendu");
                return INVALID_NODE;
            }
            Advance();
        } while (Match(TokenType::Comma));
    }

    if (!Expect(TokenType::LeftBrace, "accolade ouvrante attendue pour la classe")) {
        return INVALID_NODE;
    }

    SkipSeparators();
    NodeId members_first = INVALID_NODE;
    NodeId members_last = INVALID_NODE;
    std::uint16_t count = 0;
    while (!Check(TokenType::RightBrace)) {
        NodeId member = INVALID_NODE;
        bool is_static = false;
        for (;;) {
            if (Match(TokenType::Static) || Match(TokenType::Factory)) {
                is_static = true;
            } else if (Match(TokenType::Export) || Match(TokenType::Override) ||
                       Match(TokenType::Abstract)) {
                // Modificateur accepte ; l'export et les interfaces seront
                // exploites par l'hote dans une version ulterieure.
            } else {
                break;
            }
            SkipSeparators();
        }
        if (Check(TokenType::Let) || Check(TokenType::Var) ||
            Check(TokenType::Const)) {
            member = ParseBinding(Check(TokenType::Const));
        } else if (Check(TokenType::Fn)) {
            member = ParseFunction();
        } else if (Check(TokenType::End)) {
            (void)Fail("classe non terminee");
            return INVALID_NODE;
        } else {
            (void)Fail("membre de classe attendu (let ou fn)");
            return INVALID_NODE;
        }
        if (member == INVALID_NODE) {
            return INVALID_NODE;
        }
        m_nodes.At(member).number = is_static ? 1 : 0;
        if (members_first == INVALID_NODE) {
            members_first = member;
        } else {
            m_nodes.At(members_last).next = member;
        }
        members_last = member;
        ++count;
        SkipSeparators();
    }
    Advance(); // }

    const NodeId node = Make(NodeKind::ClassDecl);
    if (node == INVALID_NODE) {
        return INVALID_NODE;
    }
    m_nodes.At(node).name = name;
    m_nodes.At(node).d = parent;
    m_nodes.At(node).a = members_first;
    m_nodes.At(node).count = count;
    m_nodes.At(node).b = abstract ? 1 : 0;
    return node;
}

NodeId Parser::ParseIf() {
    Advance(); // if
    const NodeId condition = ParseExpression();
    if (condition == INVALID_NODE) {
        return INVALID_NODE;
    }
    const NodeId then_branch = ParseBlock();
    if (then_branch == INVALID_NODE && m_failed) {
        return INVALID_NODE;
    }

    NodeId else_branch = INVALID_NODE;
    SkipSeparators();
    if (Match(TokenType::Else)) {
        SkipSeparators();
        if (Check(TokenType::If)) {
            else_branch = ParseIf();
        } else {
            else_branch = ParseBlock();
        }
        if (else_branch == INVALID_NODE && m_failed) {
            return INVALID_NODE;
        }
    }

    const NodeId node = Make(NodeKind::If);
    if (node == INVALID_NODE) {
        return INVALID_NODE;
    }
    m_nodes.At(node).a = condition;
    m_nodes.At(node).b = then_branch;
    m_nodes.At(node).c = else_branch;
    return node;
}

NodeId Parser::ParseWhile() {
    Advance(); // while
    const NodeId condition = ParseExpression();
    if (condition == INVALID_NODE) {
        return INVALID_NODE;
    }
    ++m_loop_depth;
    const NodeId body = ParseBlock();
    --m_loop_depth;
    if (body == INVALID_NODE && m_failed) {
        return INVALID_NODE;
    }
    const NodeId node = Make(NodeKind::While);
    if (node == INVALID_NODE) {
        return INVALID_NODE;
    }
    m_nodes.At(node).a = condition;
    m_nodes.At(node).b = body;
    return node;
}

NodeId Parser::ParseFor() {
    Advance(); // for
    const bool parentheses = Match(TokenType::LeftParen);
    if (!Check(TokenType::Identifier) && !Check(TokenType::Variable)) {
        (void)Fail("nom de variable attendu apres for");
        return INVALID_NODE;
    }
    const Token name_token = Current();
    const NameId name = m_names.Intern(
        m_lexer.Source().Sub(name_token.offset, name_token.length));
    if (name == INVALID_NAME) {
        (void)Fail("trop de noms dans le programme");
        return INVALID_NODE;
    }
    Advance();
    if (!Expect(TokenType::In, "'in' attendu apres le nom de boucle")) {
        return INVALID_NODE;
    }
    const NodeId iterable = ParseExpression();
    if (iterable == INVALID_NODE) {
        return INVALID_NODE;
    }
    if (parentheses && !Expect(TokenType::RightParen, "')' attendue apres for")) {
        return INVALID_NODE;
    }
    ++m_loop_depth;
    const NodeId body = ParseBlock();
    --m_loop_depth;
    if (body == INVALID_NODE && m_failed) {
        return INVALID_NODE;
    }
    const NodeId node = Make(NodeKind::ForIn);
    if (node == INVALID_NODE) {
        return INVALID_NODE;
    }
    m_nodes.At(node).name = name;
    m_nodes.At(node).a = iterable;
    m_nodes.At(node).b = body;
    return node;
}

NodeId Parser::ParseDoWhile() {
    Advance(); // do
    ++m_loop_depth;
    const NodeId body = ParseBlock();
    --m_loop_depth;
    if (body == INVALID_NODE && m_failed) {
        return INVALID_NODE;
    }
    SkipSeparators();
    if (!Expect(TokenType::While, "'while' attendu apres do")) {
        return INVALID_NODE;
    }
    const NodeId condition = ParseExpression();
    if (condition == INVALID_NODE) {
        return INVALID_NODE;
    }
    const NodeId node = Make(NodeKind::DoWhile);
    if (node == INVALID_NODE) {
        return INVALID_NODE;
    }
    m_nodes.At(node).a = body;
    m_nodes.At(node).b = condition;
    return node;
}

NodeId Parser::ParseSwitch() {
    Advance(); // switch
    const NodeId subject = ParseExpression();
    if (subject == INVALID_NODE) {
        return INVALID_NODE;
    }
    if (!Expect(TokenType::LeftBrace, "accolade ouvrante attendue apres switch")) {
        return INVALID_NODE;
    }
    SkipSeparators();
    NodeId first = INVALID_NODE;
    NodeId last = INVALID_NODE;
    std::uint16_t count = 0;
    while (!Check(TokenType::RightBrace)) {
        if (!Expect(TokenType::Case, "'case' attendu dans un switch")) {
            return INVALID_NODE;
        }
        const NodeId value = ParseExpression();
        if (value == INVALID_NODE) {
            return INVALID_NODE;
        }
        const NodeId body = ParseBlock();
        if (body == INVALID_NODE && m_failed) {
            return INVALID_NODE;
        }
        const NodeId item = Make(NodeKind::Case);
        if (item == INVALID_NODE) {
            return INVALID_NODE;
        }
        m_nodes.At(item).a = value;
        m_nodes.At(item).b = body;
        if (first == INVALID_NODE) {
            first = item;
        } else {
            m_nodes.At(last).next = item;
        }
        last = item;
        ++count;
        SkipSeparators();
    }
    Advance(); // }

    const NodeId node = Make(NodeKind::Switch);
    if (node == INVALID_NODE) {
        return INVALID_NODE;
    }
    m_nodes.At(node).a = subject;
    m_nodes.At(node).b = first;
    m_nodes.At(node).count = count;
    return node;
}

NodeId Parser::ParseNamespace() {
    Advance(); // namespace
    if (!Check(TokenType::Identifier)) {
        (void)Fail("nom de namespace attendu");
        return INVALID_NODE;
    }
    const Token name_token = Current();
    const NameId name = m_names.Intern(
        m_lexer.Source().Sub(name_token.offset, name_token.length));
    Advance();
    const NodeId body = ParseBlock();
    if (body == INVALID_NODE && m_failed) {
        return INVALID_NODE;
    }
    const NodeId node = Make(NodeKind::NamespaceDecl);
    if (node == INVALID_NODE) {
        return INVALID_NODE;
    }
    m_nodes.At(node).name = name;
    m_nodes.At(node).a = body;
    return node;
}

NodeId Parser::ParseEnum() {
    Advance(); // enum
    if (!Check(TokenType::Identifier)) {
        (void)Fail("nom d'enum attendu");
        return INVALID_NODE;
    }
    const Token name_token = Current();
    const NameId name = m_names.Intern(
        m_lexer.Source().Sub(name_token.offset, name_token.length));
    Advance();
    if (!Expect(TokenType::LeftBrace, "accolade ouvrante attendue pour enum")) {
        return INVALID_NODE;
    }
    SkipSeparators();
    NodeId first = INVALID_NODE;
    NodeId last = INVALID_NODE;
    std::uint16_t count = 0;
    while (!Check(TokenType::RightBrace)) {
        if (!Check(TokenType::Identifier)) {
            (void)Fail("nom de valeur d'enum attendu");
            return INVALID_NODE;
        }
        const Token item_token = Current();
        const NameId item_name = m_names.Intern(
            m_lexer.Source().Sub(item_token.offset, item_token.length));
        Advance();
        NodeId value = INVALID_NODE;
        if (Match(TokenType::Assign)) {
            value = ParseExpression();
            if (value == INVALID_NODE) {
                return INVALID_NODE;
            }
        }
        const NodeId item = Make(NodeKind::EnumItem);
        if (item == INVALID_NODE) {
            return INVALID_NODE;
        }
        m_nodes.At(item).name = item_name;
        m_nodes.At(item).a = value;
        if (first == INVALID_NODE) {
            first = item;
        } else {
            m_nodes.At(last).next = item;
        }
        last = item;
        ++count;
        SkipSeparators();
        if (Match(TokenType::Comma) || Match(TokenType::Semicolon)) {
            SkipSeparators();
        }
    }
    Advance(); // }
    const NodeId node = Make(NodeKind::EnumDecl);
    if (node == INVALID_NODE) {
        return INVALID_NODE;
    }
    m_nodes.At(node).name = name;
    m_nodes.At(node).a = first;
    m_nodes.At(node).count = count;
    return node;
}

NodeId Parser::ParseBreak(bool is_continue) {
    Advance(); // break / continue
    if (m_loop_depth == 0) {
        (void)Fail(is_continue ? "continue hors d'une boucle"
                               : "break hors d'une boucle");
        return INVALID_NODE;
    }
    return Make(is_continue ? NodeKind::Continue : NodeKind::Break);
}

NodeId Parser::ParseReturn() {
    Advance(); // return
    NodeId value = INVALID_NODE;
    if (!Check(TokenType::Newline) && !Check(TokenType::Semicolon) &&
        !Check(TokenType::RightBrace) && !Check(TokenType::End)) {
        value = ParseExpression();
        if (value == INVALID_NODE) {
            return INVALID_NODE;
        }
    }
    const NodeId node = Make(NodeKind::Return);
    if (node == INVALID_NODE) {
        return INVALID_NODE;
    }
    m_nodes.At(node).a = value;
    return node;
}

// ============================================================================
// EXPRESSIONS
// ============================================================================

NodeId Parser::ParseExpression() {
    return ParseAssignment();
}

NodeId Parser::ParseAssignment() {
    const NodeId left = ParsePipeline();
    if (left == INVALID_NODE) {
        return INVALID_NODE;
    }
    TokenType assignment = TokenType::End;
    if (Match(TokenType::Assign)) assignment = TokenType::Assign;
    else if (Match(TokenType::PlusAssign)) assignment = TokenType::Plus;
    else if (Match(TokenType::MinusAssign)) assignment = TokenType::Minus;
    else if (Match(TokenType::StarAssign)) assignment = TokenType::Star;
    else if (Match(TokenType::SlashAssign)) assignment = TokenType::Slash;
    else if (Match(TokenType::PercentAssign)) assignment = TokenType::Percent;

    if (assignment != TokenType::End) {
        if (!IsAssignmentTarget(left)) {
            (void)Fail("cible d'affectation invalide");
            return INVALID_NODE;
        }
        const NodeId right = ParseAssignment();
        if (right == INVALID_NODE) {
            return INVALID_NODE;
        }
        NodeId value = right;
        if (assignment != TokenType::Assign) {
            value = Make(NodeKind::Binary);
            if (value == INVALID_NODE) {
                return INVALID_NODE;
            }
            m_nodes.At(value).a = left;
            m_nodes.At(value).b = right;
            m_nodes.At(value).c = static_cast<std::uint16_t>(assignment);
        }
        const NodeId node = Make(NodeKind::Assign);
        if (node == INVALID_NODE) {
            return INVALID_NODE;
        }
        m_nodes.At(node).a = left;
        m_nodes.At(node).b = value;
        return node;
    }
    return left;
}

NodeId Parser::ParsePipeline() {
    NodeId left = ParseOr();
    if (left == INVALID_NODE) {
        return INVALID_NODE;
    }
    while (Match(TokenType::Pipe)) {
        const NodeId right = ParseOr();
        if (right == INVALID_NODE) {
            return INVALID_NODE;
        }
        const NodeId node = Make(NodeKind::Binary);
        if (node == INVALID_NODE) {
            return INVALID_NODE;
        }
        m_nodes.At(node).a = left;
        m_nodes.At(node).b = right;
        m_nodes.At(node).c = static_cast<std::uint16_t>(TokenType::Pipe);
        left = node;
    }
    return left;
}

NodeId Parser::ParseOr() {
    NodeId left = ParseXor();
    while (!m_failed && Match(TokenType::OrBinary)) {
        const NodeId right = ParseXor();
        if (right == INVALID_NODE) return INVALID_NODE;
        const NodeId node = Make(NodeKind::Binary);
        if (node == INVALID_NODE) return INVALID_NODE;
        m_nodes.At(node).a = left;
        m_nodes.At(node).b = right;
        m_nodes.At(node).c = static_cast<std::uint16_t>(TokenType::OrBinary);
        left = node;
    }
    return left;
}

NodeId Parser::ParseXor() {
    NodeId left = ParseAnd();
    while (!m_failed && Match(TokenType::XorBinary)) {
        const NodeId right = ParseAnd();
        if (right == INVALID_NODE) return INVALID_NODE;
        const NodeId node = Make(NodeKind::Binary);
        if (node == INVALID_NODE) return INVALID_NODE;
        m_nodes.At(node).a = left;
        m_nodes.At(node).b = right;
        m_nodes.At(node).c = static_cast<std::uint16_t>(TokenType::XorBinary);
        left = node;
    }
    return left;
}

NodeId Parser::ParseAnd() {
    NodeId left = ParseEquality();
    while (!m_failed && Match(TokenType::AndBinary)) {
        const NodeId right = ParseEquality();
        if (right == INVALID_NODE) return INVALID_NODE;
        const NodeId node = Make(NodeKind::Binary);
        if (node == INVALID_NODE) return INVALID_NODE;
        m_nodes.At(node).a = left;
        m_nodes.At(node).b = right;
        m_nodes.At(node).c = static_cast<std::uint16_t>(TokenType::AndBinary);
        left = node;
    }
    return left;
}

NodeId Parser::ParseEquality() {
    NodeId left = ParseComparison();
    while (!m_failed && (Check(TokenType::Equal) || Check(TokenType::NotEqual))) {
        const TokenType op = Current().type;
        Advance();
        const NodeId right = ParseComparison();
        if (right == INVALID_NODE) return INVALID_NODE;
        const NodeId node = Make(NodeKind::Binary);
        if (node == INVALID_NODE) return INVALID_NODE;
        m_nodes.At(node).a = left;
        m_nodes.At(node).b = right;
        m_nodes.At(node).c = static_cast<std::uint16_t>(op);
        left = node;
    }
    return left;
}

NodeId Parser::ParseComparison() {
    NodeId left = ParseConcat();
    while (!m_failed && (Check(TokenType::Less) || Check(TokenType::LessEqual) ||
                         Check(TokenType::Greater) || Check(TokenType::GreaterEqual) ||
                         Check(TokenType::Is) || Check(TokenType::As))) {
        const TokenType op = Current().type;
        Advance();
        const NodeId right = ParseConcat();
        if (right == INVALID_NODE) return INVALID_NODE;
        const NodeId node = Make(NodeKind::Binary);
        if (node == INVALID_NODE) return INVALID_NODE;
        m_nodes.At(node).a = left;
        m_nodes.At(node).b = right;
        m_nodes.At(node).c = static_cast<std::uint16_t>(op);
        left = node;
    }
    return left;
}

NodeId Parser::ParseConcat() {
    NodeId left = ParseAdditive();
    while (!m_failed && Match(TokenType::Concat)) {
        const NodeId right = ParseAdditive();
        if (right == INVALID_NODE) return INVALID_NODE;
        const NodeId node = Make(NodeKind::Binary);
        if (node == INVALID_NODE) return INVALID_NODE;
        m_nodes.At(node).a = left;
        m_nodes.At(node).b = right;
        m_nodes.At(node).c = static_cast<std::uint16_t>(TokenType::Concat);
        left = node;
    }
    return left;
}

NodeId Parser::ParseAdditive() {
    NodeId left = ParseMultiplicative();
    while (!m_failed && (Check(TokenType::Plus) || Check(TokenType::Minus))) {
        const TokenType op = Current().type;
        Advance();
        const NodeId right = ParseMultiplicative();
        if (right == INVALID_NODE) return INVALID_NODE;
        const NodeId node = Make(NodeKind::Binary);
        if (node == INVALID_NODE) return INVALID_NODE;
        m_nodes.At(node).a = left;
        m_nodes.At(node).b = right;
        m_nodes.At(node).c = static_cast<std::uint16_t>(op);
        left = node;
    }
    return left;
}

NodeId Parser::ParseMultiplicative() {
    NodeId left = ParseUnary();
    while (!m_failed && (Check(TokenType::Star) || Check(TokenType::Slash) ||
                         Check(TokenType::Percent))) {
        const TokenType op = Current().type;
        Advance();
        const NodeId right = ParseUnary();
        if (right == INVALID_NODE) return INVALID_NODE;
        const NodeId node = Make(NodeKind::Binary);
        if (node == INVALID_NODE) return INVALID_NODE;
        m_nodes.At(node).a = left;
        m_nodes.At(node).b = right;
        m_nodes.At(node).c = static_cast<std::uint16_t>(op);
        left = node;
    }
    return left;
}

NodeId Parser::ParseUnary() {
    if (Check(TokenType::Not) || Check(TokenType::Minus) || Check(TokenType::Plus)) {
        const TokenType op = Current().type;
        Advance();
        const NodeId operand = ParseUnary();
        if (operand == INVALID_NODE) return INVALID_NODE;
        const NodeId node = Make(NodeKind::Unary);
        if (node == INVALID_NODE) return INVALID_NODE;
        m_nodes.At(node).a = operand;
        m_nodes.At(node).c = static_cast<std::uint16_t>(op);
        return node;
    }
    return ParsePower();
}

NodeId Parser::ParsePower() {
    NodeId base = ParsePostfix();
    if (base == INVALID_NODE) {
        return INVALID_NODE;
    }
    while (!m_failed && Match(TokenType::PowBinary)) {
        const NodeId exponent = ParseUnary();
        if (exponent == INVALID_NODE) return INVALID_NODE;
        const NodeId node = Make(NodeKind::Binary);
        if (node == INVALID_NODE) return INVALID_NODE;
        m_nodes.At(node).a = base;
        m_nodes.At(node).b = exponent;
        m_nodes.At(node).c = static_cast<std::uint16_t>(TokenType::PowBinary);
        base = node;
    }
    return base;
}

NodeId Parser::ParsePostfix() {
    NodeId expression = ParsePrimary();
    if (expression == INVALID_NODE) {
        return INVALID_NODE;
    }

    for (;;) {
        if (Check(TokenType::LeftParen)) {
            const NodeId arguments = ParseArguments();
            if (arguments == INVALID_NODE && m_failed) {
                return INVALID_NODE;
            }
            const NodeId call = Make(NodeKind::Call);
            if (call == INVALID_NODE) return INVALID_NODE;
            m_nodes.At(call).a = expression;
            m_nodes.At(call).b = arguments;
            expression = call;
            continue;
        }
        if (Match(TokenType::Dot)) {
            if (!Check(TokenType::Identifier)) {
                (void)Fail("nom de membre attendu apres '.'");
                return INVALID_NODE;
            }
            const Token member = Current();
            const NameId name = m_names.Intern(
                m_lexer.Source().Sub(member.offset, member.length));
            Advance();
            const NodeId node = Make(NodeKind::Member);
            if (node == INVALID_NODE) return INVALID_NODE;
            m_nodes.At(node).a = expression;
            m_nodes.At(node).name = name;
            expression = node;
            continue;
        }
        if (Match(TokenType::LeftBracket)) {
            const NodeId index = ParseExpression();
            if (index == INVALID_NODE) return INVALID_NODE;
            if (!Expect(TokenType::RightBracket, "']' attendu")) {
                return INVALID_NODE;
            }
            const NodeId node = Make(NodeKind::Index);
            if (node == INVALID_NODE) return INVALID_NODE;
            m_nodes.At(node).a = expression;
            m_nodes.At(node).b = index;
            expression = node;
            continue;
        }
        break;
    }
    return expression;
}

NodeId Parser::ParseArguments() {
    if (!Expect(TokenType::LeftParen, "'(' attendu")) {
        return INVALID_NODE;
    }
    NodeId first = INVALID_NODE;
    NodeId last = INVALID_NODE;
    if (!Check(TokenType::RightParen)) {
        for (;;) {
            const NodeId expression = ParseExpression();
            if (expression == INVALID_NODE) {
                return INVALID_NODE;
            }
            const NodeId argument = Make(NodeKind::Argument);
            if (argument == INVALID_NODE) return INVALID_NODE;
            m_nodes.At(argument).a = expression;
            if (first == INVALID_NODE) {
                first = argument;
            } else {
                m_nodes.At(last).next = argument;
            }
            last = argument;
            if (!Match(TokenType::Comma)) {
                break;
            }
        }
    }
    if (!Expect(TokenType::RightParen, "')' attendue")) {
        return INVALID_NODE;
    }
    return first;
}

NodeId Parser::ParseList() {
    if (!Expect(TokenType::LeftBracket, "'[' attendu")) {
        return INVALID_NODE;
    }
    NodeId first = INVALID_NODE;
    NodeId last = INVALID_NODE;
    std::uint16_t count = 0;
    if (!Check(TokenType::RightBracket)) {
        for (;;) {
            const NodeId expression = ParseExpression();
            if (expression == INVALID_NODE) {
                return INVALID_NODE;
            }
            const NodeId item = Make(NodeKind::ListItem);
            if (item == INVALID_NODE) return INVALID_NODE;
            m_nodes.At(item).a = expression;
            if (first == INVALID_NODE) {
                first = item;
            } else {
                m_nodes.At(last).next = item;
            }
            last = item;
            ++count;
            if (!Match(TokenType::Comma)) {
                break;
            }
        }
    }
    if (!Expect(TokenType::RightBracket, "']' attendue")) {
        return INVALID_NODE;
    }
    const NodeId node = Make(NodeKind::ListLiteral);
    if (node == INVALID_NODE) return INVALID_NODE;
    m_nodes.At(node).a = first;
    m_nodes.At(node).count = count;
    return node;
}

NodeId Parser::ParsePrimary() {
    const Token token = Current();

    switch (token.type) {
    case TokenType::Integer: {
        Advance();
        const NodeId node = Make(NodeKind::IntLiteral);
        if (node == INVALID_NODE) return INVALID_NODE;
        m_nodes.At(node).number = token.number;
        return node;
    }
    case TokenType::String: {
        Advance();
        core::BasicText<256> decoded;
        (void)DecodeString(
            m_lexer.Source().Sub(token.offset, token.length), decoded);
        Value text;
        if (!m_values.MakeText(decoded.View(), text)) {
            (void)Fail("trop de chaines litterales");
            return INVALID_NODE;
        }
        const NodeId node = Make(NodeKind::TextLiteral);
        if (node == INVALID_NODE) return INVALID_NODE;
        m_nodes.At(node).text = text.index;
        return node;
    }
    case TokenType::True:
    case TokenType::False: {
        const bool value = token.type == TokenType::True;
        Advance();
        const NodeId node = Make(NodeKind::BoolLiteral);
        if (node == INVALID_NODE) return INVALID_NODE;
        m_nodes.At(node).number = value ? 1 : 0;
        return node;
    }
    case TokenType::Nil: {
        Advance();
        return Make(NodeKind::NilLiteral);
    }
    case TokenType::This: {
        Advance();
        const NameId name = m_names.Intern("this");
        const NodeId node = Make(NodeKind::Variable);
        if (node == INVALID_NODE) return INVALID_NODE;
        m_nodes.At(node).name = name;
        return node;
    }
    case TokenType::Super: {
        Advance();
        const NameId name = m_names.Intern("super");
        const NodeId node = Make(NodeKind::Variable);
        if (node == INVALID_NODE) return INVALID_NODE;
        m_nodes.At(node).name = name;
        return node;
    }
    case TokenType::Identifier:
    case TokenType::Variable: {
        Advance();
        const NameId name = m_names.Intern(
            m_lexer.Source().Sub(token.offset, token.length));
        if (name == INVALID_NAME) {
            (void)Fail("trop de noms dans le programme");
            return INVALID_NODE;
        }
        const NodeId node = Make(NodeKind::Variable);
        if (node == INVALID_NODE) return INVALID_NODE;
        m_nodes.At(node).name = name;
        return node;
    }
    case TokenType::LeftParen: {
        Advance();
        const NodeId expression = ParseExpression();
        if (expression == INVALID_NODE) return INVALID_NODE;
        if (!Expect(TokenType::RightParen, "')' attendue")) {
            return INVALID_NODE;
        }
        return expression;
    }
    case TokenType::LeftBracket:
        return ParseList();
    case TokenType::LeftBrace: {
        Advance();
        NodeId first = INVALID_NODE;
        NodeId last = INVALID_NODE;
        std::uint16_t count = 0;
        while (!Check(TokenType::RightBrace)) {
            core::BasicText<256> key_text;
            if (Check(TokenType::Identifier) || Check(TokenType::String)) {
                if (Check(TokenType::String)) {
                    const Token key = Current();
                    (void)DecodeString(
                        m_lexer.Source().Sub(key.offset, key.length),
                        key_text);
                } else {
                    key_text.Assign(m_lexer.Source().Sub(
                        Current().offset, Current().length));
                }
                Advance();
            } else if (Check(TokenType::Integer)) {
                key_text.AppendSigned(Current().number);
                Advance();
            } else {
                (void)Fail("cle de table attendue");
                return INVALID_NODE;
            }
            const NameId key = m_names.Intern(key_text.View());
            if (key == INVALID_NAME) {
                (void)Fail("trop de cles de table");
                return INVALID_NODE;
            }
            if (!Match(TokenType::Colon) && !Match(TokenType::Assign)) {
                (void)Fail("':' attendu apres la cle de table");
                return INVALID_NODE;
            }
            const NodeId value = ParseExpression();
            if (value == INVALID_NODE) {
                return INVALID_NODE;
            }
            const NodeId item = Make(NodeKind::TableItem);
            if (item == INVALID_NODE) {
                return INVALID_NODE;
            }
            m_nodes.At(item).name = key;
            m_nodes.At(item).a = value;
            if (first == INVALID_NODE) {
                first = item;
            } else {
                m_nodes.At(last).next = item;
            }
            last = item;
            ++count;
            if (!Match(TokenType::Comma)) {
                break;
            }
        }
        if (!Expect(TokenType::RightBrace, "'}' attendue apres la table")) {
            return INVALID_NODE;
        }
        const NodeId node = Make(NodeKind::TableLiteral);
        if (node == INVALID_NODE) return INVALID_NODE;
        m_nodes.At(node).a = first;
        m_nodes.At(node).count = count;
        return node;
    }
    case TokenType::New: {
        Advance();
        if (!Check(TokenType::Identifier)) {
            (void)Fail("nom de classe attendu apres 'new'");
            return INVALID_NODE;
        }
        const Token class_token = Current();
        const NameId name = m_names.Intern(
            m_lexer.Source().Sub(class_token.offset, class_token.length));
        Advance();
        NodeId arguments = INVALID_NODE;
        if (Check(TokenType::LeftParen)) {
            arguments = ParseArguments();
            if (arguments == INVALID_NODE && m_failed) {
                return INVALID_NODE;
            }
        }
        const NodeId node = Make(NodeKind::NewClass);
        if (node == INVALID_NODE) return INVALID_NODE;
        m_nodes.At(node).name = name;
        m_nodes.At(node).b = arguments;
        return node;
    }
    case TokenType::Fn:
        return ParseLambda();
    default:
        break;
    }

    (void)Fail("expression attendue");
    return INVALID_NODE;
}

} /* namespace aura::shell::lang */
