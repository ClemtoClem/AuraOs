#include "shell/lang/parser.hpp"

#include "shell/catalog.hpp"
#include "shell/lang/numeric.hpp"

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

// help(own), help @text : un mot-cle ou un attribut n'est pas une valeur.
// En sujet d'aide, il devient un texte, comme `help("own")`.
bool Parser::IsHelpCallee(NodeId expression) const {
    if (expression == INVALID_NODE) return false;
    const Node& node = m_nodes.At(expression);
    return node.kind == NodeKind::Variable && m_names.At(node.name) == aura::kernel::lib::StringView{"help"};
}

std::size_t Parser::HelpTopicTokens(std::size_t offset, aura::kernel::lib::BasicText<48>& topic) const {
    topic.Clear();
    const Token& first = Peek(offset);
    const aura::kernel::lib::StringView source = m_lexer.Source();
    if (first.type == TokenType::At) {
        const Token& name = Peek(offset + 1);
        if (name.type != TokenType::Identifier) return 0;
        topic.Append('@');
        topic.Append(source.Sub(name.offset, name.length));
        return IsHelpTopic(topic.View()) ? 2 : 0;
    }
    // Un mot (mot-cle ou nom) : ni `$variable`, ni chaine, ni nombre.
    if (first.type == TokenType::Variable || first.length == 0) return 0;
    const char head = source[first.offset];
    if (!((head >= 'a' && head <= 'z') || (head >= 'A' && head <= 'Z') || head == '_')) return 0;
    const aura::kernel::lib::StringView word = source.Sub(first.offset, first.length);
    if (!IsHelpTopic(word)) return 0;
    topic.Append(word);
    return 1;
}

NodeId Parser::MakeHelpTopic(aura::kernel::lib::StringView topic, std::size_t tokens) {
    for (std::size_t index = 0; index < tokens; ++index) Advance();
    Value text;
    if (!m_values.MakeText(topic, text)) {
        (void)Fail("trop de chaines litterales");
        return INVALID_NODE;
    }
    const NodeId literal = Make(NodeKind::TextLiteral);
    if (literal == INVALID_NODE) return INVALID_NODE;
    m_nodes.At(literal).text = text.index;
    const NodeId argument = Make(NodeKind::Argument);
    if (argument == INVALID_NODE) return INVALID_NODE;
    m_nodes.At(argument).a = literal;
    return argument;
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
           kind == NodeKind::Index || kind == NodeKind::Deref;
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
    case TokenType::At: return ParseAttributes();
    case TokenType::Break: return ParseBreak(false);
    case TokenType::Continue: return ParseBreak(true);
    case TokenType::Return: return ParseReturn();
    case TokenType::Drop: return ParseDrop();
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
        return type == TokenType::String || type == TokenType::Integer || type == TokenType::Float ||
               type == TokenType::True || type == TokenType::False ||
               type == TokenType::Nil || type == TokenType::Answer || type == TokenType::Identifier ||
               type == TokenType::Variable || type == TokenType::LeftBracket;
    };
    if (IsHelpCallee(expression)) {
        // `help own`, `help @text` : forme commande d'un sujet qui n'est pas une valeur.
        aura::kernel::lib::BasicText<48> topic;
        const std::size_t tokens = HelpTopicTokens(0, topic);
        const TokenType after = tokens != 0 ? Peek(tokens).type : TokenType::End;
        if (tokens != 0 && (after == TokenType::Newline || after == TokenType::Semicolon ||
                            after == TokenType::End || after == TokenType::RightBrace)) {
            const NodeId argument = MakeHelpTopic(topic.View(), tokens);
            if (argument == INVALID_NODE) return INVALID_NODE;
            const NodeId call = Make(NodeKind::Call);
            if (call == INVALID_NODE) return INVALID_NODE;
            m_nodes.At(call).a = expression;
            m_nodes.At(call).b = argument;
            expression = call;
        }
    }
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
                aura::kernel::lib::BasicText<256> decoded;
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
    const bool is_var = Check(TokenType::Var);
    Advance(); // let / var / const
    if (!Check(TokenType::Identifier) && !Check(TokenType::Variable)) {
        (void)Fail("nom de variable attendu");
        return INVALID_NODE;
    }
    const Token name_token = Current();
    const aura::kernel::lib::StringView name_text =
        m_lexer.Source().Sub(name_token.offset, name_token.length);
    const NameId name = m_names.Intern(name_text);
    if (name == INVALID_NAME) {
        (void)Fail("trop de noms dans le programme");
        return INVALID_NODE;
    }
    Advance();
    NodeId type = INVALID_NODE;
    if (Match(TokenType::Colon)) {
        type = ParseType();
        if (type == INVALID_NODE) {
            return INVALID_NODE;
        }
    }
    NodeId value = INVALID_NODE;
    if (Match(TokenType::Assign)) {
        value = ParseExpression();
        if (value == INVALID_NODE) {
            return INVALID_NODE;
        }
    } else {
        if (constant) {
            (void)Fail("une constante doit etre initialisee");
            return INVALID_NODE;
        }
        // `let x: int` sans valeur : x n'est pas initialisee. L'analyse
        // refuse toute lecture avant la premiere affectation ; a
        // l'execution, la variable vaut nil.
        value = Make(NodeKind::NilLiteral);
        if (value == INVALID_NODE) {
            return INVALID_NODE;
        }
        m_nodes.At(value).number = UNINITIALIZED;
    }
    const NodeId node = Make(NodeKind::Let);
    if (node == INVALID_NODE) {
        return INVALID_NODE;
    }
    m_nodes.At(node).name = name;
    m_nodes.At(node).a = value;
    m_nodes.At(node).b = type;
    m_nodes.At(node).c = constant ? 1 : 0;
    m_nodes.At(node).d = is_var ? 1 : 0;
    return node;
}

NodeId Parser::ParseLambda() {
    Advance(); // fn
    NodeId params_first = INVALID_NODE;
    std::uint16_t count = 0;
    NodeId return_type = INVALID_NODE;
    if (!ParseParameters(params_first, count, return_type)) {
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
    m_nodes.At(node).c = return_type;
    m_nodes.At(node).count = count;
    return node;
}

NodeId Parser::ParseType() {
    NodeId type = INVALID_NODE;
    std::uint16_t pointer = 0;
    if (Check(TokenType::Own) || Check(TokenType::Share) || Check(TokenType::Weak) || Check(TokenType::Ref)) {
        const TokenType flavour = Current().type;
        Advance();
        const NodeId inner = ParseType();
        if (inner == INVALID_NODE) return INVALID_NODE;
        if (m_nodes.At(inner).c != 0) {
            (void)Fail("pointeur de pointeur : type non supporte");
            return INVALID_NODE;
        }
        PointerKind kind = PointerKind::Own;
        if (flavour == TokenType::Share) kind = PointerKind::Share;
        else if (flavour == TokenType::Weak) kind = PointerKind::Weak;
        else if (flavour == TokenType::Ref) kind = PointerKind::Ref;
        pointer = static_cast<std::uint16_t>(static_cast<std::uint16_t>(kind) + 1);
        m_nodes.At(inner).c = pointer;
        return inner;
    }
    // Les mots-cles `fn` et `nil` designent aussi des types.
    if (!Check(TokenType::Identifier) && !Check(TokenType::Fn) && !Check(TokenType::Nil)) {
        (void)Fail("nom de type attendu");
        return INVALID_NODE;
    }
    const Token token = Current();
    const NameId name = m_names.Intern(m_lexer.Source().Sub(token.offset, token.length));
    if (name == INVALID_NAME) {
        (void)Fail("trop de noms dans le programme");
        return INVALID_NODE;
    }
    Advance();
    type = Make(NodeKind::TypeRef);
    if (type == INVALID_NODE) return INVALID_NODE;
    m_nodes.At(type).name = name;
    m_nodes.At(type).c = pointer;
    if (Match(TokenType::Less)) {
        NodeId first = INVALID_NODE;
        NodeId last = INVALID_NODE;
        std::uint16_t count = 0;
        for (;;) {
            const NodeId argument = ParseType();
            if (argument == INVALID_NODE) return INVALID_NODE;
            if (first == INVALID_NODE) first = argument;
            else m_nodes.At(last).next = argument;
            last = argument;
            ++count;
            if (!Match(TokenType::Comma)) break;
        }
        if (!Expect(TokenType::Greater, "'>' attendu apres les arguments de type")) return INVALID_NODE;
        m_nodes.At(type).a = first;
        m_nodes.At(type).count = count;
    }
    return type;
}

bool Parser::ParseTypeParameters(NodeId& first) {
    first = INVALID_NODE;
    if (!Match(TokenType::Less)) return true;
    NodeId last = INVALID_NODE;
    for (;;) {
        if (!Check(TokenType::Identifier)) return Fail("nom de parametre de template attendu");
        const Token token = Current();
        const NameId name = m_names.Intern(m_lexer.Source().Sub(token.offset, token.length));
        Advance();
        NameId constraint = INVALID_NAME;
        if (Match(TokenType::Colon)) {
            if (!Check(TokenType::Identifier)) return Fail("concept ou classe attendu apres ':'");
            const Token bound = Current();
            constraint = m_names.Intern(m_lexer.Source().Sub(bound.offset, bound.length));
            Advance();
        }
        const NodeId parameter = Make(NodeKind::TypeParam);
        if (parameter == INVALID_NODE) return false;
        m_nodes.At(parameter).name = name;
        m_nodes.At(parameter).d = constraint;
        if (first == INVALID_NODE) first = parameter;
        else m_nodes.At(last).next = parameter;
        last = parameter;
        if (!Match(TokenType::Comma)) break;
    }
    return Expect(TokenType::Greater, "'>' attendu apres les parametres de template");
}

bool Parser::ParseParameters(NodeId& first, std::uint16_t& count, NodeId& return_type) {
    first = INVALID_NODE;
    count = 0;
    return_type = INVALID_NODE;
    if (!Expect(TokenType::LeftParen, "'(' attendue avant les parametres")) {
        return false;
    }
    NodeId last = INVALID_NODE;
    while (!Check(TokenType::RightParen)) {
        if (!Check(TokenType::Identifier) && !Check(TokenType::Variable)) {
            return Fail("nom de parametre attendu");
        }
        const Token param = Current();
        const NameId param_name = m_names.Intern(m_lexer.Source().Sub(param.offset, param.length));
        Advance();
        NodeId type = INVALID_NODE;
        if (Match(TokenType::Colon)) {
            type = ParseType();
            if (type == INVALID_NODE) return false;
        }
        const NodeId parameter = Make(NodeKind::Parameter);
        if (parameter == INVALID_NODE) {
            return false;
        }
        m_nodes.At(parameter).name = param_name;
        m_nodes.At(parameter).b = type;
        if (first == INVALID_NODE) {
            first = parameter;
        } else {
            m_nodes.At(last).next = parameter;
        }
        last = parameter;
        ++count;
        if (!Match(TokenType::Comma)) {
            break;
        }
    }
    if (!Expect(TokenType::RightParen, "')' attendue apres les parametres")) {
        return false;
    }
    if (Match(TokenType::Arrow)) {
        return_type = ParseType();
        if (return_type == INVALID_NODE) return false;
    }
    return true;
}

NodeId Parser::ParseFunction() {
    Advance(); // fn
    // `fn drop()` : le destructeur d'une classe porte le nom du mot-cle.
    if (!Check(TokenType::Identifier) && !Check(TokenType::Drop)) {
        (void)Fail("nom de fonction attendu");
        return INVALID_NODE;
    }
    const Token name_token = Current();
    const NameId name = m_names.Intern(
        m_lexer.Source().Sub(name_token.offset, name_token.length));
    Advance();

    NodeId type_params = INVALID_NODE;
    if (!ParseTypeParameters(type_params)) {
        return INVALID_NODE;
    }
    NodeId params_first = INVALID_NODE;
    std::uint16_t count = 0;
    NodeId return_type = INVALID_NODE;
    if (!ParseParameters(params_first, count, return_type)) {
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
    m_nodes.At(node).c = return_type;
    m_nodes.At(node).d = type_params;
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
    NodeId type_params = INVALID_NODE;
    if (!ParseTypeParameters(type_params)) {
        return INVALID_NODE;
    }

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
    m_nodes.At(node).c = type_params;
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

/**
 * Attributs : `@nom` ou `@nom(arguments)`, un ou plusieurs, devant une
 * declaration. Ils ne changent pas la grammaire de la declaration : un
 * attribut inconnu ou mal place est une erreur, jamais ignore.
 *
 * | attribut | s'applique a | effet                                      |
 * |----------|--------------|--------------------------------------------|
 * | @text    | enum         | valeur <-> nom : str(), ==, Enum.from(nom) |
 */
NodeId Parser::ParseAttributes() {
    std::int64_t enum_flags = 0;
    while (Match(TokenType::At)) {
        if (!Check(TokenType::Identifier)) {
            (void)Fail("nom d'attribut attendu apres @");
            return INVALID_NODE;
        }
        const Token name_token = Current();
        const aura::kernel::lib::StringView name = m_lexer.Source().Sub(name_token.offset, name_token.length);
        Advance();
        if (Check(TokenType::LeftParen)) {
            // Reserve aux attributs a arguments ; aucun n'en prend encore.
            aura::kernel::lib::BasicText<96> message;
            message.Append("@");
            message.Append(name);
            message.Append(" n'accepte pas d'argument");
            (void)Fail(message.CStr());
            return INVALID_NODE;
        }
        if (name == aura::kernel::lib::StringView{"text"}) {
            if ((enum_flags & ENUM_TEXT) != 0) {
                (void)Fail("attribut @text repete");
                return INVALID_NODE;
            }
            enum_flags |= ENUM_TEXT;
        } else {
            aura::kernel::lib::BasicText<96> message;
            message.Append("attribut inconnu : @");
            message.Append(name);
            message.Append(" (connus : @text)");
            (void)Fail(message.CStr());
            return INVALID_NODE;
        }
        SkipSeparators();
    }
    if (!Check(TokenType::Enum)) {
        (void)Fail("@text s'applique a une declaration enum");
        return INVALID_NODE;
    }
    const NodeId node = ParseEnum();
    if (node != INVALID_NODE) m_nodes.At(node).number = enum_flags;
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

NodeId Parser::ParseDrop() {
    Advance(); // drop
    const NodeId target = ParsePostfix();
    if (target == INVALID_NODE) return INVALID_NODE;
    const NodeKind kind = m_nodes.At(target).kind;
    if (kind != NodeKind::Variable && kind != NodeKind::Member) {
        (void)Fail("drop attend une variable ou un champ");
        return INVALID_NODE;
    }
    const NodeId node = Make(NodeKind::Drop);
    if (node == INVALID_NODE) return INVALID_NODE;
    m_nodes.At(node).a = target;
    return node;
}

NodeId Parser::ParsePointer() {
    const TokenType type = Current().type;
    Advance();
    const NodeId operand = ParseUnary();
    if (operand == INVALID_NODE) return INVALID_NODE;
    NodeKind kind = NodeKind::PointerNew;
    std::uint16_t flavour = 0;
    switch (type) {
    case TokenType::Own: flavour = static_cast<std::uint16_t>(PointerKind::Own); break;
    case TokenType::Share: flavour = static_cast<std::uint16_t>(PointerKind::Share); break;
    case TokenType::Weak: kind = NodeKind::PointerWeak; break;
    case TokenType::Ref: kind = NodeKind::PointerRef; break;
    case TokenType::Move: {
        kind = NodeKind::Move;
        const NodeKind target = m_nodes.At(operand).kind;
        if (target != NodeKind::Variable && target != NodeKind::Member) {
            (void)Fail("move attend une variable ou un champ");
            return INVALID_NODE;
        }
        break;
    }
    default: kind = NodeKind::Deref; break;
    }
    const NodeId node = Make(kind);
    if (node == INVALID_NODE) return INVALID_NODE;
    m_nodes.At(node).a = operand;
    m_nodes.At(node).c = flavour;
    return node;
}

NodeId Parser::ParseUnary() {
    if (Check(TokenType::Own) || Check(TokenType::Share) || Check(TokenType::Weak) ||
        Check(TokenType::Ref) || Check(TokenType::Move) || Check(TokenType::Star)) {
        return ParsePointer();
    }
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
            NodeId arguments = INVALID_NODE;
            aura::kernel::lib::BasicText<48> topic;
            const std::size_t tokens = IsHelpCallee(expression) ? HelpTopicTokens(1, topic) : 0;
            if (tokens != 0 && Peek(1 + tokens).type == TokenType::RightParen) {
                Advance();  // (
                arguments = MakeHelpTopic(topic.View(), tokens);
                if (arguments == INVALID_NODE) return INVALID_NODE;
                Advance();  // )
            } else {
                arguments = ParseArguments();
            }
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
            // Apres un point, un mot-cle redevient un nom : `history.export`,
            // `objet.new`. Seuls les mots (lettre ou `_` en tete) sont admis.
            const Token member = Current();
            const char first = member.length != 0 ? m_lexer.Source()[member.offset] : '\0';
            const bool word = (first >= 'a' && first <= 'z') || (first >= 'A' && first <= 'Z') || first == '_';
            if (!Check(TokenType::Identifier) && !word) {
                (void)Fail("nom de membre attendu apres '.'");
                return INVALID_NODE;
            }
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
        num::Uint128 value = 0;
        const aura::kernel::lib::StringView text = m_lexer.Source().Sub(token.offset, token.length);
        (void)num::ParseUnsigned(text.Data(), text.Size(), value);
        m_nodes.At(node).number = static_cast<std::int64_t>(static_cast<std::uint64_t>(value));
        if (value > static_cast<num::Uint128>(INT64_MAX)) {
            // Entier large : les 64 bits hauts dans un noeud porteur.
            const NodeId high = Make(NodeKind::IntLiteral);
            if (high == INVALID_NODE) return INVALID_NODE;
            m_nodes.At(high).number = static_cast<std::int64_t>(static_cast<std::uint64_t>(value >> 64));
            m_nodes.At(node).count = 1;
            m_nodes.At(node).a = high;
        }
        return node;
    }
    case TokenType::Float: {
        Advance();
        const aura::kernel::lib::StringView text = m_lexer.Source().Sub(token.offset, token.length);
        num::Uint128 f64 = 0;
        num::Uint128 f128 = 0;
        if (!num::Parse(num::Float::F64, text.Data(), text.Size(), f64) ||
            !num::Parse(num::Float::F128, text.Data(), text.Size(), f128)) {
            (void)Fail("nombre decimal invalide");
            return INVALID_NODE;
        }
        // Le motif float128 est garde a part : `let x: float128 = 0.1` est
        // exact, sans passer par l'arrondi float64.
        const NodeId low = Make(NodeKind::IntLiteral);
        const NodeId high = Make(NodeKind::IntLiteral);
        const NodeId node = Make(NodeKind::FloatLiteral);
        if (low == INVALID_NODE || high == INVALID_NODE || node == INVALID_NODE) return INVALID_NODE;
        m_nodes.At(low).number = static_cast<std::int64_t>(static_cast<std::uint64_t>(f128));
        m_nodes.At(high).number = static_cast<std::int64_t>(static_cast<std::uint64_t>(f128 >> 64));
        m_nodes.At(node).number = static_cast<std::int64_t>(static_cast<std::uint64_t>(f64));
        m_nodes.At(node).a = low;
        m_nodes.At(node).b = high;
        return node;
    }
    case TokenType::String: {
        Advance();
        aura::kernel::lib::BasicText<256> decoded;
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
    case TokenType::Answer: {
        Advance();
        return Make(NodeKind::Answer);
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
            aura::kernel::lib::BasicText<256> key_text;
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
        NodeId type_arguments = INVALID_NODE;
        if (Match(TokenType::Less)) {
            NodeId last = INVALID_NODE;
            for (;;) {
                const NodeId argument = ParseType();
                if (argument == INVALID_NODE) return INVALID_NODE;
                if (type_arguments == INVALID_NODE) type_arguments = argument;
                else m_nodes.At(last).next = argument;
                last = argument;
                if (!Match(TokenType::Comma)) break;
            }
            if (!Expect(TokenType::Greater, "'>' attendu apres les arguments de template")) {
                return INVALID_NODE;
            }
        }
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
        m_nodes.At(node).c = type_arguments;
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
