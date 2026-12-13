/**
 * @file compiler.cpp
 * @brief AST -> IR, optimiseur, verificateur et desassembleur (compiler.hpp).
 */

#include "shell/lang/compiler.hpp"

#include "shell/lang/interpreter.hpp"
#include "shell/lang/number.hpp"
#include "shell/lang/sema.hpp"

namespace aura::shell::lang {

namespace {

    constexpr const char* OP_NAMES[] = {
        "Nop",       "LoadNil",    "LoadBool",   "LoadInt",     "LoadConst", "Move",       "LoadLocal",
        "StoreLocal", "LoadName",  "StoreName",  "Let",         "SetLast",   "Binary",     "Unary",
        "AddInt",    "SubInt",     "MulInt",     "AddIntImm",   "CompareInt", "Jump",      "JumpIfFalse",
        "JumpIfTrue", "BranchInt", "Call",       "IterPrepare", "IterNext",  "EvalNode",   "ExecNode",
        "Data",      "Return",     "ReturnNil",  "ToBool",
    };
    static_assert(sizeof(OP_NAMES) / sizeof(OP_NAMES[0]) == static_cast<std::size_t>(Op::Count_),
                  "OP_NAMES : une entree par operation");

    [[nodiscard]] bool IsComparison(TokenType op) {
        return op == TokenType::Less || op == TokenType::LessEqual || op == TokenType::Greater ||
               op == TokenType::GreaterEqual || op == TokenType::Equal || op == TokenType::NotEqual;
    }

    /// Noeud d'origine des instructions emises, restaure en sortie.
    class OriginScope {
    public:
        OriginScope(NodeId& slot, NodeId node) : m_slot(slot), m_saved(slot) { slot = node; }
        ~OriginScope() { m_slot = m_saved; }
        OriginScope(const OriginScope&) = delete;
        OriginScope& operator=(const OriginScope&) = delete;

    private:
        NodeId& m_slot;
        NodeId m_saved;
    };

    [[nodiscard]] const char* OperatorText(std::int32_t op) {
        switch (static_cast<TokenType>(op)) {
        case TokenType::Plus: return "+";
        case TokenType::Minus: return "-";
        case TokenType::Star: return "*";
        case TokenType::Slash: return "/";
        case TokenType::Percent: return "%";
        case TokenType::Equal: return "==";
        case TokenType::NotEqual: return "!=";
        case TokenType::Less: return "<";
        case TokenType::LessEqual: return "<=";
        case TokenType::Greater: return ">";
        case TokenType::GreaterEqual: return ">=";
        case TokenType::XorBinary: return "xor";
        case TokenType::PowBinary: return "^";
        case TokenType::Not: return "!";
        case TokenType::Is: return "is";
        case TokenType::As: return "as";
        case TokenType::Concat: return "..";
        default: return "?";
        }
    }

    [[nodiscard]] bool IsJump(Op op) {
        return op == Op::Jump || op == Op::JumpIfFalse || op == Op::JumpIfTrue || op == Op::BranchInt ||
               op == Op::IterNext;
    }

    /// Instruction de premier niveau evaluee par l'interpreteur.
    [[nodiscard]] bool IsStatementKind(NodeKind kind) {
        switch (kind) {
        case NodeKind::Expression:
        case NodeKind::Let:
        case NodeKind::Block:
        case NodeKind::If:
        case NodeKind::While:
        case NodeKind::ForIn:
        case NodeKind::DoWhile:
        case NodeKind::Break:
        case NodeKind::Continue:
        case NodeKind::Switch:
        case NodeKind::Case:
        case NodeKind::Return:
        case NodeKind::NamespaceDecl:
        case NodeKind::EnumDecl:
        case NodeKind::FunctionDecl:
        case NodeKind::ClassDecl:
        case NodeKind::Drop: return true;
        default: return false;
        }
    }

    [[nodiscard]] bool IsFloatLiteral(const NodeArena& nodes, NodeId node) {
        if (node == INVALID_NODE) return false;
        const Node& value = nodes.At(node);
        if (value.kind == NodeKind::FloatLiteral) return true;
        return value.kind == NodeKind::Unary && value.a != INVALID_NODE &&
               nodes.At(value.a).kind == NodeKind::FloatLiteral;
    }

} /* namespace */

const char* OpName(Op op) {
    const auto index = static_cast<std::size_t>(op);
    return index < static_cast<std::size_t>(Op::Count_) ? OP_NAMES[index] : "?";
}

Unit::~Unit() { ReleaseExecutable(native.code, native.size); }

// ============================================================================
// TRADUCTION
// ============================================================================

Compiler::Compiler(Interpreter& vm, const Sema* sema, std::size_t instance)
    : m_vm(vm), m_sema(sema), m_instance(instance) {}

bool Compiler::Fail(const char* message) {
    if (m_error == nullptr) m_error = message;
    return false;
}

std::size_t Compiler::Emit(Op op, std::uint8_t a, std::uint8_t b, std::uint8_t c, std::int32_t imm) {
    Instruction instruction;
    instruction.op = op;
    instruction.a = a;
    instruction.b = b;
    instruction.c = c;
    instruction.imm = imm;
    m_unit->code.PushBack(instruction);
    m_unit->origins.PushBack(m_origin);
    return m_unit->code.GetSize() - 1;
}

void Compiler::Patch(std::size_t at, std::size_t target) {
    m_unit->code[at].imm = static_cast<std::int32_t>(target);
}

bool Compiler::AllocateTemp(std::uint8_t& reg) {
    if (m_top >= Unit::MAX_REGISTERS) return Fail("expression trop complexe (registres)");
    reg = m_top++;
    if (m_top > m_unit->registers) m_unit->registers = m_top;
    return true;
}

bool Compiler::Constant(Value value, std::int32_t& index) {
    for (std::size_t current = 0; current < m_unit->constants.GetSize(); ++current) {
        const Value& known = m_unit->constants[current];
        if (known.kind == value.kind && known.index == value.index && known.aux == value.aux &&
            known.number == value.number && known.high == value.high) {
            index = static_cast<std::int32_t>(current);
            return true;
        }
    }
    if (m_unit->constants.GetSize() >= 1024) return Fail("trop de constantes");
    m_unit->constants.PushBack(value);
    index = static_cast<std::int32_t>(m_unit->constants.GetSize() - 1);
    return true;
}

bool Compiler::NameIndex(NameId name, std::int32_t& index) {
    for (std::size_t current = 0; current < m_unit->names.GetSize(); ++current) {
        if (m_unit->names[current] == name) {
            index = static_cast<std::int32_t>(current);
            return true;
        }
    }
    if (m_unit->names.GetSize() >= 255) return Fail("trop de noms");
    m_unit->names.PushBack(name);
    index = static_cast<std::int32_t>(m_unit->names.GetSize() - 1);
    return true;
}

int Compiler::LocalIndex(NameId name) const {
    if (m_program) return -1;
    for (std::size_t index = 0; index < m_unit->locals.GetSize(); ++index) {
        if (m_unit->locals[index] == name) return static_cast<int>(index);
    }
    return -1;
}

bool Compiler::AddLocal(NameId name) {
    if (LocalIndex(name) >= 0) return true;
    // Marge pour this, super et les liaisons creees par l'interpreteur
    // (fonctions imbriquees, enum...).
    if (m_unit->locals.GetSize() + 8 >= Interpreter::MAX_BINDINGS) return Fail("trop de variables locales");
    m_unit->locals.PushBack(name);
    return true;
}

void Compiler::CollectLocals(NodeId first, std::uint8_t depth) {
    if (depth > 32) return;
    const NodeArena& nodes = m_vm.m_nodes;
    for (NodeId current = first; current != INVALID_NODE && nodes.Valid(current); current = nodes.At(current).next) {
        const Node& statement = nodes.At(current);
        switch (statement.kind) {
        case NodeKind::Let: (void)AddLocal(statement.name); break;
        case NodeKind::ForIn:
            (void)AddLocal(statement.name);
            CollectLocals(statement.b, static_cast<std::uint8_t>(depth + 1));
            break;
        case NodeKind::If:
            CollectLocals(statement.b, static_cast<std::uint8_t>(depth + 1));
            CollectLocals(statement.c, static_cast<std::uint8_t>(depth + 1));
            break;
        case NodeKind::While: CollectLocals(statement.b, static_cast<std::uint8_t>(depth + 1)); break;
        case NodeKind::DoWhile:
        case NodeKind::Block: CollectLocals(statement.a, static_cast<std::uint8_t>(depth + 1)); break;
        case NodeKind::Switch:
            for (NodeId item = statement.b; item != INVALID_NODE; item = nodes.At(item).next) {
                CollectLocals(nodes.At(item).b, static_cast<std::uint8_t>(depth + 1));
            }
            break;
        default: break;
        }
    }
}

bool Compiler::IsInt(NodeId node) const {
    // Operation entiere gardee : choisie sauf si l'analyse prouve que la
    // valeur n'est pas un int (texte, decimal, liste...). Le garde de l'IR
    // traite le reste, la semantique ne depend donc pas de l'analyse.
    if (m_sema == nullptr || node == INVALID_NODE) return true;
    const SKind kind = m_sema->TypeOf(m_instance, node).kind;
    return kind == SKind::Int64 || kind == SKind::Unknown || kind == SKind::Dependent;
}

bool Compiler::CompileFunction(NodeId function, Unit& unit) {
    m_unit = &unit;
    m_program = false;
    if (function == INVALID_NODE || !m_vm.m_nodes.Valid(function)) return Fail("fonction invalide");
    const Node& declaration = m_vm.m_nodes.At(function);
    if (declaration.kind != NodeKind::FunctionDecl && declaration.kind != NodeKind::Lambda) {
        return Fail("fonction attendue");
    }
    unit.function = function;
    for (NodeId parameter = declaration.a; parameter != INVALID_NODE; parameter = m_vm.m_nodes.At(parameter).next) {
        if (!AddLocal(m_vm.m_nodes.At(parameter).name)) return false;
    }
    CollectLocals(declaration.b, 0);
    if (m_error != nullptr) return false;
    m_origin = function;
    if (!Statements(declaration.b)) return false;
    (void)Emit(Op::ReturnNil);
    unit.source_size = static_cast<std::uint16_t>(unit.code.GetSize());
    return m_error == nullptr;
}

bool Compiler::CompileProgram(NodeId first, Unit& unit) {
    m_unit = &unit;
    m_program = true;
    unit.function = INVALID_NODE;
    if (!Statements(first)) return false;
    (void)Emit(Op::ReturnNil, 1);  // a = 1 : fin normale du programme
    unit.source_size = static_cast<std::uint16_t>(unit.code.GetSize());
    return m_error == nullptr;
}

bool Compiler::Statements(NodeId first) {
    for (NodeId current = first; current != INVALID_NODE && m_vm.m_nodes.Valid(current);
         current = m_vm.m_nodes.At(current).next) {
        const std::uint8_t base = m_top;
        if (!Statement(current)) return false;
        m_top = base;
    }
    return true;
}

bool Compiler::Fallback(NodeId node) {
    (void)Emit(Op::ExecNode, 0, 0, 0, static_cast<std::int32_t>(node));
    const std::size_t on_break = Emit(Op::Data, 0, 0, 0, -1);
    const std::size_t on_continue = Emit(Op::Data, 0, 0, 0, -1);
    if (m_loop_depth != 0) {
        m_loops[m_loop_depth - 1]->breaks.PushBack(on_break);
        m_loops[m_loop_depth - 1]->continues.PushBack(on_continue);
    }
    return true;
}

bool Compiler::Condition(NodeId node, std::size_t& jump) {
    const Node& test = m_vm.m_nodes.At(node);
    if (test.kind == NodeKind::Binary && IsComparison(static_cast<TokenType>(test.c)) && IsInt(test.a) &&
        IsInt(test.b)) {
        std::uint8_t left = 0;
        std::uint8_t right = 0;
        if (!AllocateTemp(left) || !Expression(test.a, left)) return false;
        if (!AllocateTemp(right) || !Expression(test.b, right)) return false;
        jump = Emit(Op::BranchInt, static_cast<std::uint8_t>(test.c), left, right, 0);
        return true;
    }
    std::uint8_t reg = 0;
    if (!AllocateTemp(reg) || !Expression(node, reg)) return false;
    jump = Emit(Op::JumpIfFalse, reg);
    return true;
}

bool Compiler::Statement(NodeId node) {
    const Node& statement = m_vm.m_nodes.At(node);
    const OriginScope origin(m_origin, node);
    switch (statement.kind) {
    case NodeKind::Expression: {
        std::uint8_t reg = 0;
        if (!AllocateTemp(reg) || !Expression(statement.a, reg)) return false;
        (void)Emit(Op::SetLast, reg);
        return true;
    }
    case NodeKind::Let: {
        // float128 annote : l'interpreteur garde le motif exact du litteral.
        if (statement.b != INVALID_NODE && IsFloatLiteral(m_vm.m_nodes, statement.a)) return Fallback(node);
        std::uint8_t reg = 0;
        if (!AllocateTemp(reg)) return false;
        const Node& initializer = m_vm.m_nodes.At(statement.a);
        if (initializer.kind == NodeKind::NilLiteral) {
            (void)Emit(Op::LoadNil, reg);
        } else if (!Expression(statement.a, reg)) {
            return false;
        }
        (void)Emit(Op::Let, reg, 0, 0, static_cast<std::int32_t>(node));
        return true;
    }
    case NodeKind::If: {
        std::size_t skip = 0;
        if (!Condition(statement.a, skip)) return false;
        if (!Statements(statement.b)) return false;
        if (statement.c != INVALID_NODE) {
            const std::size_t over = Emit(Op::Jump);
            Patch(skip, m_unit->code.GetSize());
            if (!Statements(statement.c)) return false;
            Patch(over, m_unit->code.GetSize());
        } else {
            Patch(skip, m_unit->code.GetSize());
        }
        return true;
    }
    case NodeKind::While:
    case NodeKind::DoWhile:
    case NodeKind::ForIn: {
        if (m_loop_depth >= 16) return Fallback(node);
        Loop loop;
        m_loops[m_loop_depth++] = &loop;
        bool ok = true;
        std::size_t exit_jump = 0;
        std::size_t continue_target = 0;
        const std::size_t start = m_unit->code.GetSize();
        if (statement.kind == NodeKind::While) {
            continue_target = start;
            ok = Condition(statement.a, exit_jump) && Statements(statement.b);
            if (ok) (void)Emit(Op::Jump, 0, 0, 0, static_cast<std::int32_t>(start));
        } else if (statement.kind == NodeKind::DoWhile) {
            ok = Statements(statement.a);
            continue_target = m_unit->code.GetSize();
            std::uint8_t reg = 0;
            ok = ok && AllocateTemp(reg) && Expression(statement.b, reg);
            if (ok) (void)Emit(Op::JumpIfTrue, reg, 0, 0, static_cast<std::int32_t>(start));
        } else {
            std::uint8_t base = 0;
            std::uint8_t count = 0;
            std::uint8_t index = 0;
            std::int32_t name = 0;
            ok = AllocateTemp(base) && AllocateTemp(count) && AllocateTemp(index) &&
                 Expression(statement.a, base) && NameIndex(statement.name, name);
            (void)count;
            (void)index;
            if (ok) {
                (void)Emit(Op::IterPrepare, base);
                continue_target = m_unit->code.GetSize();
                exit_jump = Emit(Op::IterNext, base, static_cast<std::uint8_t>(name));
                ok = Statements(statement.b);
                if (ok) (void)Emit(Op::Jump, 0, 0, 0, static_cast<std::int32_t>(continue_target));
            }
        }
        --m_loop_depth;
        if (!ok) return false;
        const std::size_t exit = m_unit->code.GetSize();
        if (statement.kind != NodeKind::DoWhile) Patch(exit_jump, exit);
        for (std::size_t index = 0; index < loop.breaks.GetSize(); ++index) Patch(loop.breaks[index], exit);
        for (std::size_t index = 0; index < loop.continues.GetSize(); ++index) {
            Patch(loop.continues[index], continue_target);
        }
        return true;
    }
    case NodeKind::Break:
    case NodeKind::Continue: {
        if (m_loop_depth == 0) return Fallback(node);
        const std::size_t jump = Emit(Op::Jump);
        Loop& loop = *m_loops[m_loop_depth - 1];
        if (statement.kind == NodeKind::Break) {
            loop.breaks.PushBack(jump);
        } else {
            loop.continues.PushBack(jump);
        }
        return true;
    }
    case NodeKind::Return: {
        std::uint8_t reg = 0;
        if (!AllocateTemp(reg)) return false;
        if (statement.a == INVALID_NODE) {
            (void)Emit(Op::LoadNil, reg);
        } else if (!Expression(statement.a, reg)) {
            return false;
        }
        (void)Emit(Op::Return, reg);
        return true;
    }
    case NodeKind::Block: return Statements(statement.a);
    default: return Fallback(node);
    }
}

bool Compiler::Expression(NodeId node, std::uint8_t target) {
    if (node == INVALID_NODE || !m_vm.m_nodes.Valid(node)) return Fail("expression invalide");
    const Node& expression = m_vm.m_nodes.At(node);
    const OriginScope origin(m_origin, node);
    const auto evaluate = [&]() {
        (void)Emit(Op::EvalNode, target, 0, 0, static_cast<std::int32_t>(node));
        return true;
    };
    switch (expression.kind) {
    case NodeKind::NilLiteral: (void)Emit(Op::LoadNil, target); return true;
    case NodeKind::BoolLiteral: (void)Emit(Op::LoadBool, target, 0, 0, expression.number != 0 ? 1 : 0); return true;
    case NodeKind::IntLiteral: {
        const Value value = m_vm.IntegerLiteral(node, false);
        if (value.kind == ValueKind::Int && value.number >= INT32_MIN && value.number <= INT32_MAX) {
            (void)Emit(Op::LoadInt, target, 0, 0, static_cast<std::int32_t>(value.number));
            return true;
        }
        std::int32_t index = 0;
        if (!Constant(value, index)) return false;
        (void)Emit(Op::LoadConst, target, 0, 0, index);
        return true;
    }
    case NodeKind::FloatLiteral:
    case NodeKind::TextLiteral: {
        const Value value = expression.kind == NodeKind::TextLiteral
                                ? Value::Text(expression.text)
                                : Value::Make(ValueKind::Float64, 0, 0, expression.number);
        std::int32_t index = 0;
        if (!Constant(value, index)) return false;
        (void)Emit(Op::LoadConst, target, 0, 0, index);
        return true;
    }
    case NodeKind::Variable: {
        const int local = LocalIndex(expression.name);
        if (local >= 0) {
            (void)Emit(Op::LoadLocal, target, static_cast<std::uint8_t>(local));
            return true;
        }
        std::int32_t name = 0;
        if (!NameIndex(expression.name, name)) return false;
        (void)Emit(Op::LoadName, target, 0, 0, name);
        return true;
    }
    case NodeKind::Unary: {
        const auto op = static_cast<TokenType>(expression.c);
        if (op == TokenType::Minus && m_vm.m_nodes.At(expression.a).kind == NodeKind::IntLiteral) {
            const Value value = m_vm.IntegerLiteral(expression.a, true);
            if (value.kind == ValueKind::Nil) return evaluate();  // trop grand : erreur a l'execution
            std::int32_t index = 0;
            if (value.kind == ValueKind::Int && value.number >= INT32_MIN && value.number <= INT32_MAX) {
                (void)Emit(Op::LoadInt, target, 0, 0, static_cast<std::int32_t>(value.number));
                return true;
            }
            if (!Constant(value, index)) return false;
            (void)Emit(Op::LoadConst, target, 0, 0, index);
            return true;
        }
        if (!Expression(expression.a, target)) return false;
        (void)Emit(Op::Unary, target, target, 0, static_cast<std::int32_t>(op));
        return true;
    }
    case NodeKind::Binary: {
        const auto op = static_cast<TokenType>(expression.c);
        if (op == TokenType::Pipe) return evaluate();
        if (op == TokenType::AndBinary || op == TokenType::OrBinary) {
            const bool is_and = op == TokenType::AndBinary;
            if (!Expression(expression.a, target)) return false;
            const std::size_t shortcut = Emit(is_and ? Op::JumpIfFalse : Op::JumpIfTrue, target);
            if (!Expression(expression.b, target)) return false;
            (void)Emit(Op::ToBool, target, target);
            const std::size_t over = Emit(Op::Jump);
            Patch(shortcut, m_unit->code.GetSize());
            (void)Emit(Op::LoadBool, target, 0, 0, is_and ? 0 : 1);
            Patch(over, m_unit->code.GetSize());
            return true;
        }
        std::uint8_t right = 0;
        if (!Expression(expression.a, target) || !AllocateTemp(right) || !Expression(expression.b, right)) {
            return false;
        }
        const bool ints = IsInt(expression.a) && IsInt(expression.b);
        if (ints && op == TokenType::Plus) {
            (void)Emit(Op::AddInt, target, target, right);
        } else if (ints && op == TokenType::Minus) {
            (void)Emit(Op::SubInt, target, target, right);
        } else if (ints && op == TokenType::Star) {
            (void)Emit(Op::MulInt, target, target, right);
        } else if (ints && IsComparison(op)) {
            (void)Emit(Op::CompareInt, target, target, right, static_cast<std::int32_t>(op));
        } else {
            (void)Emit(Op::Binary, target, target, right, static_cast<std::int32_t>(op));
        }
        return true;
    }
    case NodeKind::Assign: {
        const Node& destination = m_vm.m_nodes.At(expression.a);
        if (destination.kind != NodeKind::Variable || IsFloatLiteral(m_vm.m_nodes, expression.b)) return evaluate();
        if (!Expression(expression.b, target)) return false;
        const int local = LocalIndex(destination.name);
        if (local >= 0) {
            (void)Emit(Op::StoreLocal, target, static_cast<std::uint8_t>(local));
            return true;
        }
        std::int32_t name = 0;
        if (!NameIndex(destination.name, name)) return false;
        (void)Emit(Op::StoreName, target, 0, 0, name);
        return true;
    }
    case NodeKind::Call: {
        const Node& callee = m_vm.m_nodes.At(expression.a);
        if (callee.kind != NodeKind::Variable) return evaluate();
        std::uint8_t count = 0;
        for (NodeId argument = expression.b; argument != INVALID_NODE; argument = m_vm.m_nodes.At(argument).next) {
            ++count;
        }
        if (count > Interpreter::MAX_PARAMS) return evaluate();  // erreur de l'interpreteur
        // Arguments contigus : registres reserves avant d'evaluer (un appel
        // imbrique prend ses temporaires au-dessus).
        const std::uint8_t base = m_top;
        for (std::uint8_t index = 0; index < count; ++index) {
            std::uint8_t reg = 0;
            if (!AllocateTemp(reg)) return false;
        }
        std::uint8_t reg = base;
        for (NodeId argument = expression.b; argument != INVALID_NODE; argument = m_vm.m_nodes.At(argument).next) {
            if (!Expression(m_vm.m_nodes.At(argument).a, reg++)) return false;
        }
        std::uint8_t function = 0;
        if (!AllocateTemp(function) || !Expression(expression.a, function)) return false;
        (void)Emit(Op::Call, target, function, count, base);
        return true;
    }
    default: return evaluate();
    }
}

// ============================================================================
// OPTIMISEUR
// ============================================================================

namespace {

    [[nodiscard]] bool Target(const Instruction& instruction, std::size_t& target) {
        if (!IsJump(instruction.op) && instruction.op != Op::Data) return false;
        if (instruction.imm < 0) return false;
        target = static_cast<std::size_t>(instruction.imm);
        return true;
    }

    /// Supprime les Nop et recalcule les cibles.
    void Compact(Unit& unit) {
        const std::size_t size = unit.code.GetSize();
        aura::kernel::lib::Vector<std::uint32_t> remap;
        remap.Reserve(size + 1);
        std::uint32_t next = 0;
        for (std::size_t index = 0; index < size; ++index) {
            remap.PushBack(next);
            if (unit.code[index].op != Op::Nop) ++next;
        }
        remap.PushBack(next);
        std::size_t write = 0;
        for (std::size_t index = 0; index < size; ++index) {
            Instruction instruction = unit.code[index];
            if (instruction.op == Op::Nop) continue;
            std::size_t target = 0;
            if (Target(instruction, target)) {
                instruction.imm = static_cast<std::int32_t>(remap[target < size ? target : size]);
            }
            unit.code[write] = instruction;
            unit.origins[write] = unit.origins[index];
            ++write;
        }
        while (unit.code.GetSize() > write) {
            unit.code.PopBack();
            unit.origins.PopBack();
        }
    }

} /* namespace */

void Optimize(Unit& unit) {
    for (int pass = 0; pass < 4; ++pass) {
        const std::size_t size = unit.code.GetSize();
        if (size == 0) return;
        bool changed = false;
        aura::kernel::lib::Vector<bool> label;
        label.Reserve(size);
        for (std::size_t index = 0; index < size; ++index) label.PushBack(false);
        for (std::size_t index = 0; index < size; ++index) {
            std::size_t target = 0;
            if (Target(unit.code[index], target) && target < size) label[target] = true;
        }

        // Sauts enchaines : une cible qui est un Jump est suivie.
        for (std::size_t index = 0; index < size; ++index) {
            Instruction& instruction = unit.code[index];
            std::size_t target = 0;
            if (!Target(instruction, target)) continue;
            for (int guard = 0; guard < 8 && target < size && unit.code[target].op == Op::Jump &&
                                static_cast<std::size_t>(unit.code[target].imm) != target;
                 ++guard) {
                target = static_cast<std::size_t>(unit.code[target].imm);
            }
            if (static_cast<std::int32_t>(target) != instruction.imm) {
                instruction.imm = static_cast<std::int32_t>(target);
                changed = true;
            }
        }

        // Peepholes sur des sequences sans etiquette interne.
        for (std::size_t index = 0; index + 1 < size; ++index) {
            Instruction& first = unit.code[index];
            Instruction& second = unit.code[index + 1];
            if (label[index + 1]) continue;
            // LoadInt rc, k ; AddInt/SubInt ra, rb, rc  ->  AddIntImm ra, rb, +-k
            if (first.op == Op::LoadInt && (second.op == Op::AddInt || second.op == Op::SubInt) &&
                second.c == first.a && second.b != first.a && first.a > second.a &&
                !(second.op == Op::SubInt && first.imm == INT32_MIN)) {
                const std::int32_t constant = second.op == Op::SubInt ? -first.imm : first.imm;
                second.c = second.op == Op::SubInt ? 1 : 0;  // repli generique : x - k
                second.op = Op::AddIntImm;
                second.imm = constant;
                first.op = Op::Nop;
                changed = true;
                continue;
            }
            // LoadInt ra, x ; LoadInt rc, y ; AddInt ra, ra, rc  ->  LoadInt ra, x op y
            if (index + 2 < size && !label[index + 2] && first.op == Op::LoadInt && second.op == Op::LoadInt) {
                Instruction& third = unit.code[index + 2];
                if ((third.op == Op::AddInt || third.op == Op::SubInt || third.op == Op::MulInt) &&
                    third.a == first.a && third.b == first.a && third.c == second.a && second.a > first.a) {
                    std::int64_t value = 0;
                    const std::int64_t left = first.imm;
                    const std::int64_t right = second.imm;
                    bool overflow = false;
                    if (third.op == Op::AddInt) overflow = __builtin_add_overflow(left, right, &value);
                    if (third.op == Op::SubInt) overflow = __builtin_sub_overflow(left, right, &value);
                    if (third.op == Op::MulInt) overflow = __builtin_mul_overflow(left, right, &value);
                    if (!overflow && value >= INT32_MIN && value <= INT32_MAX) {
                        first.imm = static_cast<std::int32_t>(value);
                        second.op = Op::Nop;
                        third.op = Op::Nop;
                        changed = true;
                        continue;
                    }
                }
            }
            // Move ra, ra
            if (first.op == Op::Move && first.a == first.b) {
                first.op = Op::Nop;
                changed = true;
            }
        }

        // Code inaccessible.
        aura::kernel::lib::Vector<bool> reached;
        reached.Reserve(size);
        for (std::size_t index = 0; index < size; ++index) reached.PushBack(false);
        aura::kernel::lib::Vector<std::uint32_t> pending;
        pending.PushBack(0);
        while (pending.GetSize() != 0) {
            const std::size_t pc = pending[pending.GetSize() - 1];
            pending.PopBack();
            if (pc >= size || reached[pc]) continue;
            reached[pc] = true;
            const Instruction& instruction = unit.code[pc];
            std::size_t target = 0;
            switch (instruction.op) {
            case Op::Jump:
                if (Target(instruction, target)) pending.PushBack(static_cast<std::uint32_t>(target));
                break;
            case Op::Return:
            case Op::ReturnNil: break;
            case Op::ExecNode:
                // Ses deux Data suivent toujours ; leurs cibles sont des successeurs.
                pending.PushBack(static_cast<std::uint32_t>(pc + 1));
                break;
            case Op::Data:
                if (Target(instruction, target)) pending.PushBack(static_cast<std::uint32_t>(target));
                pending.PushBack(static_cast<std::uint32_t>(pc + 1));
                break;
            default:
                if (Target(instruction, target)) pending.PushBack(static_cast<std::uint32_t>(target));
                pending.PushBack(static_cast<std::uint32_t>(pc + 1));
                break;
            }
        }
        for (std::size_t index = 0; index < size; ++index) {
            if (!reached[index] && unit.code[index].op != Op::Nop) {
                unit.code[index].op = Op::Nop;
                changed = true;
            }
        }
        // Saut vers l'instruction suivante.
        for (std::size_t index = 0; index + 1 < size; ++index) {
            const Instruction& instruction = unit.code[index];
            if (instruction.op != Op::Jump) continue;
            std::size_t next = index + 1;
            while (next < size && unit.code[next].op == Op::Nop) ++next;
            if (static_cast<std::size_t>(instruction.imm) == next) {
                unit.code[index].op = Op::Nop;
                changed = true;
            }
        }
        Compact(unit);
        if (!changed) return;
    }
}

// ============================================================================
// VERIFICATEUR
// ============================================================================

bool Verify(const Unit& unit, const NodeArena& nodes, aura::kernel::lib::BasicText<96>& error) {
    const std::size_t size = unit.code.GetSize();
    const auto fail = [&error](std::size_t pc, const char* message) {
        error.Clear();
        error.Append("instruction ");
        error.AppendUnsigned(pc);
        error.Append(" : ");
        error.Append(message);
        return false;
    };
    if (size == 0 || size > 32768) return fail(0, "unite vide ou trop longue");
    if (unit.origins.GetSize() != size) return fail(0, "table des origines incoherente");
    if (unit.registers > Unit::MAX_REGISTERS) return fail(0, "trop de registres");
    if (unit.argument_count > 8) return fail(0, "trop d'arguments");
    const Op last = unit.code[size - 1].op;
    if (last != Op::Return && last != Op::ReturnNil && last != Op::Jump) return fail(size - 1, "fin sans retour");
    for (std::size_t index = 0; index < unit.constants.GetSize(); ++index) {
        const ValueKind kind = unit.constants[index].kind;
        if (!IsNumberKind(kind) && kind != ValueKind::Text && kind != ValueKind::Bool && kind != ValueKind::Nil) {
            return fail(0, "constante invalide");
        }
    }
    const std::size_t registers = unit.registers;
    for (std::size_t pc = 0; pc < size; ++pc) {
        const Instruction& instruction = unit.code[pc];
        if (static_cast<std::size_t>(instruction.op) >= static_cast<std::size_t>(Op::Count_)) {
            return fail(pc, "operation inconnue");
        }
        const auto reg = [registers](std::uint8_t value) { return value < registers; };
        const auto target = [size](std::int32_t value) { return value >= 0 && static_cast<std::size_t>(value) < size; };
        const auto node_of = [&nodes](std::int32_t value) {
            return value >= 0 && value < 0xFFFF && nodes.Valid(static_cast<NodeId>(value));
        };
        switch (instruction.op) {
        case Op::Nop:
        case Op::ReturnNil: break;
        case Op::LoadNil:
        case Op::LoadBool:
        case Op::LoadInt:
        case Op::SetLast:
        case Op::Return:
            if (!reg(instruction.a)) return fail(pc, "registre hors limites");
            break;
        case Op::LoadConst:
            if (!reg(instruction.a) || instruction.imm < 0 ||
                static_cast<std::size_t>(instruction.imm) >= unit.constants.GetSize()) {
                return fail(pc, "constante hors limites");
            }
            break;
        case Op::Move:
        case Op::Unary:
        case Op::AddIntImm:
        case Op::ToBool:
            if (!reg(instruction.a) || !reg(instruction.b)) return fail(pc, "registre hors limites");
            break;
        case Op::LoadLocal:
        case Op::StoreLocal:
            if (!reg(instruction.a) || instruction.b >= unit.locals.GetSize()) return fail(pc, "locale hors limites");
            break;
        case Op::LoadName:
        case Op::StoreName:
            if (!reg(instruction.a) || instruction.imm < 0 ||
                static_cast<std::size_t>(instruction.imm) >= unit.names.GetSize()) {
                return fail(pc, "nom hors limites");
            }
            break;
        case Op::Let:
            if (!reg(instruction.a) || !node_of(instruction.imm) ||
                nodes.At(static_cast<NodeId>(instruction.imm)).kind != NodeKind::Let) {
                return fail(pc, "declaration invalide");
            }
            break;
        case Op::Binary:
        case Op::AddInt:
        case Op::SubInt:
        case Op::MulInt:
        case Op::CompareInt:
            if (!reg(instruction.a) || !reg(instruction.b) || !reg(instruction.c)) {
                return fail(pc, "registre hors limites");
            }
            if (instruction.op == Op::CompareInt && !IsComparison(static_cast<TokenType>(instruction.imm))) {
                return fail(pc, "comparaison invalide");
            }
            break;
        case Op::Jump:
            if (!target(instruction.imm)) return fail(pc, "cible hors limites");
            break;
        case Op::JumpIfFalse:
        case Op::JumpIfTrue:
            if (!reg(instruction.a) || !target(instruction.imm)) return fail(pc, "saut invalide");
            break;
        case Op::BranchInt:
            if (!IsComparison(static_cast<TokenType>(instruction.a)) || !reg(instruction.b) || !reg(instruction.c) ||
                !target(instruction.imm)) {
                return fail(pc, "branchement invalide");
            }
            break;
        case Op::Call:
            if (!reg(instruction.a) || !reg(instruction.b) || instruction.c > 8 || instruction.imm < 0 ||
                static_cast<std::size_t>(instruction.imm) + instruction.c > registers) {
                return fail(pc, "appel invalide");
            }
            break;
        case Op::IterPrepare:
            if (static_cast<std::size_t>(instruction.a) + 2 >= registers) return fail(pc, "iteration invalide");
            break;
        case Op::IterNext:
            if (static_cast<std::size_t>(instruction.a) + 2 >= registers || instruction.b >= unit.names.GetSize() ||
                !target(instruction.imm)) {
                return fail(pc, "iteration invalide");
            }
            break;
        case Op::EvalNode:
            if (!reg(instruction.a) || !node_of(instruction.imm) ||
                IsStatementKind(nodes.At(static_cast<NodeId>(instruction.imm)).kind)) {
                return fail(pc, "expression invalide");
            }
            break;
        case Op::ExecNode:
            if (!node_of(instruction.imm) || !IsStatementKind(nodes.At(static_cast<NodeId>(instruction.imm)).kind) ||
                pc + 2 >= size || unit.code[pc + 1].op != Op::Data || unit.code[pc + 2].op != Op::Data) {
                return fail(pc, "instruction deleguee invalide");
            }
            break;
        case Op::Data:
            if (pc == 0 || !(unit.code[pc - 1].op == Op::ExecNode ||
                             (pc >= 2 && unit.code[pc - 1].op == Op::Data && unit.code[pc - 2].op == Op::ExecNode))) {
                return fail(pc, "donnee isolee");
            }
            if (instruction.imm != -1 && !target(instruction.imm)) return fail(pc, "cible hors limites");
            break;
        case Op::Count_: return fail(pc, "operation inconnue");
        }
    }
    return true;
}

// ============================================================================
// DESASSEMBLEUR
// ============================================================================

void Disassemble(const Unit& unit, const NamePool& names, const ValueArena& values,
                 aura::kernel::lib::String& output) {
    aura::kernel::lib::BasicText<256> line;
    for (std::size_t pc = 0; pc < unit.code.GetSize(); ++pc) {
        const Instruction& instruction = unit.code[pc];
        line.Clear();
        if (pc < 1000) line.Append(' ');
        if (pc < 100) line.Append(' ');
        if (pc < 10) line.Append(' ');
        line.AppendUnsigned(pc);
        line.Append("  ");
        line.AppendPadded(OpName(instruction.op), 12);
        const auto reg = [&line](std::uint8_t value) {
            line.Append('r');
            line.AppendUnsigned(value);
        };
        switch (instruction.op) {
        case Op::LoadNil:
        case Op::SetLast:
        case Op::Return: reg(instruction.a); break;
        case Op::LoadBool:
        case Op::LoadInt:
            reg(instruction.a);
            line.Append(", ");
            line.AppendSigned(instruction.imm);
            break;
        case Op::LoadConst: {
            reg(instruction.a);
            line.Append(", ");
            aura::kernel::lib::BasicText<256> text;
            const Value constant = unit.constants[static_cast<std::size_t>(instruction.imm)];
            (void)Describe(values, names, constant, text);
            if (constant.kind == ValueKind::Text) line.Append('"');
            line.Append(text.View().Sub(0, 40));
            if (constant.kind == ValueKind::Text) line.Append('"');
            break;
        }
        case Op::Move:
        case Op::ToBool:
            reg(instruction.a);
            line.Append(", ");
            reg(instruction.b);
            break;
        case Op::LoadLocal:
            reg(instruction.a);
            line.Append(", ");
            line.Append(names.At(unit.locals[instruction.b]));
            break;
        case Op::StoreLocal:
            line.Append(names.At(unit.locals[instruction.b]));
            line.Append(", ");
            reg(instruction.a);
            break;
        case Op::LoadName:
            reg(instruction.a);
            line.Append(", $");
            line.Append(names.At(unit.names[static_cast<std::size_t>(instruction.imm)]));
            break;
        case Op::StoreName:
            line.Append('$');
            line.Append(names.At(unit.names[static_cast<std::size_t>(instruction.imm)]));
            line.Append(", ");
            reg(instruction.a);
            break;
        case Op::Let:
            reg(instruction.a);
            line.Append(", noeud ");
            line.AppendSigned(instruction.imm);
            break;
        case Op::Binary:
        case Op::CompareInt:
        case Op::AddInt:
        case Op::SubInt:
        case Op::MulInt:
            reg(instruction.a);
            line.Append(", ");
            reg(instruction.b);
            line.Append(", ");
            reg(instruction.c);
            if (instruction.op == Op::Binary || instruction.op == Op::CompareInt) {
                line.Append(", ");
                line.Append(OperatorText(instruction.imm));
            }
            break;
        case Op::Unary:
            reg(instruction.a);
            line.Append(", ");
            line.Append(OperatorText(instruction.imm));
            reg(instruction.b);
            break;
        case Op::AddIntImm:
            reg(instruction.a);
            line.Append(", ");
            reg(instruction.b);
            line.Append(", ");
            line.AppendSigned(instruction.imm);
            break;
        case Op::Jump:
        case Op::Data: line.AppendSigned(instruction.imm); break;
        case Op::JumpIfFalse:
        case Op::JumpIfTrue:
            reg(instruction.a);
            line.Append(", ");
            line.AppendSigned(instruction.imm);
            break;
        case Op::BranchInt:
            reg(instruction.b);
            line.Append(", ");
            reg(instruction.c);
            line.Append(", ");
            line.Append(OperatorText(instruction.a));
            line.Append(" sinon -> ");
            line.AppendSigned(instruction.imm);
            break;
        case Op::Call:
            reg(instruction.a);
            line.Append(", ");
            reg(instruction.b);
            line.Append("(");
            for (std::uint8_t index = 0; index < instruction.c; ++index) {
                if (index != 0) line.Append(", ");
                reg(static_cast<std::uint8_t>(instruction.imm + index));
            }
            line.Append(")");
            break;
        case Op::IterPrepare: reg(instruction.a); break;
        case Op::IterNext:
            reg(instruction.a);
            line.Append(", ");
            line.Append(names.At(unit.names[instruction.b]));
            line.Append(" -> ");
            line.AppendSigned(instruction.imm);
            break;
        case Op::EvalNode:
            reg(instruction.a);
            line.Append(", noeud ");
            line.AppendSigned(instruction.imm);
            break;
        case Op::ExecNode:
            line.Append("noeud ");
            line.AppendSigned(instruction.imm);
            break;
        default: break;
        }
        line.Append('\n');
        output.Append(line.View());
    }
}

} /* namespace aura::shell::lang */
