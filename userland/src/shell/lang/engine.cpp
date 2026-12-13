/**
 * @file engine.cpp
 * @brief Moteur compile d'Aura Shell : unites retenues, machine a registres
 *        qui execute l'IR, builtins compile(), disasm() et engine().
 *
 * Le moteur partage l'etat de l'interpreteur (portees, valeurs, budget) :
 * une unite s'execute dans la portee que `InvokeFunction` vient d'ouvrir,
 * ses variables locales sont des liaisons reservees de cette portee.
 */

#include <cstdint>

#include "shell/lang/compiler.hpp"
#include "shell/lang/interpreter.hpp"
#include "shell/lang/number.hpp"
#include "shell/lang/parser.hpp"
#include "shell/lang/sema.hpp"

namespace aura::shell::lang {

namespace {

    using aura::kernel::lib::BasicText;
    using aura::kernel::lib::String;
    using aura::kernel::lib::StringView;

    /// ValueKind attendu pour un type statique, Unit::ANY si quelconque.
    [[nodiscard]] std::uint8_t SignatureKind(const SType& type) {
        ValueKind kind = ValueKind::Nil;
        switch (type.kind) {
        case SKind::Bool: kind = ValueKind::Bool; break;
        case SKind::Int8: kind = ValueKind::Int8; break;
        case SKind::Int16: kind = ValueKind::Int16; break;
        case SKind::Int32: kind = ValueKind::Int32; break;
        case SKind::Int64: kind = ValueKind::Int; break;
        case SKind::Int128: kind = ValueKind::Int128; break;
        case SKind::Uint8: kind = ValueKind::Uint8; break;
        case SKind::Uint16: kind = ValueKind::Uint16; break;
        case SKind::Uint32: kind = ValueKind::Uint32; break;
        case SKind::Uint64: kind = ValueKind::Uint64; break;
        case SKind::Uint128: kind = ValueKind::Uint128; break;
        case SKind::Float8: kind = ValueKind::Float8; break;
        case SKind::Float16: kind = ValueKind::Float16; break;
        case SKind::Float32: kind = ValueKind::Float32; break;
        case SKind::Float64: kind = ValueKind::Float64; break;
        case SKind::Float128: kind = ValueKind::Float128; break;
        case SKind::Text: kind = ValueKind::Text; break;
        default: return Unit::ANY;
        }
        return static_cast<std::uint8_t>(kind);
    }

    [[nodiscard]] bool SameSignature(const Unit& left, const Unit& right) {
        if (left.argument_count != right.argument_count) return false;
        for (std::uint8_t index = 0; index < left.argument_count; ++index) {
            if (left.signature[index] != right.signature[index]) return false;
        }
        return true;
    }

    [[nodiscard]] bool SameCode(const Unit& left, const Unit& right) {
        if (left.code.GetSize() != right.code.GetSize() || left.constants.GetSize() != right.constants.GetSize()) {
            return false;
        }
        for (std::size_t index = 0; index < left.code.GetSize(); ++index) {
            const Instruction& a = left.code[index];
            const Instruction& b = right.code[index];
            if (a.op != b.op || a.a != b.a || a.b != b.b || a.c != b.c || a.imm != b.imm) return false;
        }
        return true;
    }

    [[nodiscard]] bool CompareInts(TokenType op, std::int64_t left, std::int64_t right) {
        switch (op) {
        case TokenType::Less: return left < right;
        case TokenType::LessEqual: return left <= right;
        case TokenType::Greater: return left > right;
        case TokenType::GreaterEqual: return left >= right;
        case TokenType::Equal: return left == right;
        default: return left != right;
        }
    }

    [[nodiscard]] const char* EngineName(ExecutionEngine engine) {
        switch (engine) {
        case ExecutionEngine::Native: return "natif";
        case ExecutionEngine::Bytecode: return "bytecode";
        default: return "arbre";
        }
    }

} /* namespace */

// ============================================================================
// UNITES
// ============================================================================

Interpreter::~Interpreter() {
    ClearUnits(0);
    delete m_pending_program;
    delete[] m_registers;
}

bool Interpreter::SetEngine(ExecutionEngine engine) {
    if (engine == ExecutionEngine::Native && NativeArchitecture() == nullptr) return false;
    if (engine != m_engine) {
        // Les unites deja produites restent valides pour le bytecode ; le
        // code machine est regenere a la demande.
        m_engine = engine;
    }
    return true;
}

void Interpreter::ClearUnits(NodeId from) {
    std::size_t kept = 0;
    for (std::size_t index = 0; index < m_units.GetSize(); ++index) {
        Unit* unit = m_units[index];
        if (unit->function != INVALID_NODE && unit->function >= from) {
            delete unit;
            continue;
        }
        m_units[kept++] = unit;
    }
    while (m_units.GetSize() > kept) m_units.PopBack();
}

void Interpreter::RelocateUnits() {
    for (std::size_t index = 0; index < m_units.GetSize(); ++index) {
        Unit& unit = *m_units[index];
        for (std::size_t constant = 0; constant < unit.constants.GetSize(); ++constant) {
            if (unit.constants[constant].kind == ValueKind::Text) {
                unit.constants[constant] = m_values.Relocate(unit.constants[constant]);
            }
        }
    }
}

void Interpreter::CompileUnits(const Sema& sema) {
    if (m_engine == ExecutionEngine::Tree) return;
    const auto finish = [this](Unit* unit) {
        Optimize(*unit);
        BasicText<96> error;
        if (!Verify(*unit, m_nodes, error)) {
            delete unit;
            return static_cast<Unit*>(nullptr);
        }
        if (m_engine == ExecutionEngine::Native) (void)NativeCompile(*unit, Helpers());
        return unit;
    };

    for (std::size_t index = 0; index < sema.InstanceCount(); ++index) {
        const SemaInstance& instance = sema.InstanceAt(index);
        if (instance.function == INVALID_NODE) {
            if (m_pending_program != nullptr) continue;
            auto* unit = new Unit();
            if (unit == nullptr) continue;
            Compiler compiler(*this, &sema, index);
            if (!compiler.CompileProgram(sema.ProgramNode(), *unit)) {
                delete unit;
                continue;
            }
            m_pending_program = finish(unit);
            continue;
        }
        if (m_units.GetSize() >= MAX_UNITS || !m_nodes.Valid(instance.function)) continue;

        // Deux unites par fonction : celle des types observes (chemins
        // rapides prouves par l'analyse) et la generique, qui accepte tout.
        bool specialized_is_generic = false;
        Unit* specialized = nullptr;
        for (int pass = 0; pass < 2 && !specialized_is_generic; ++pass) {
            auto* unit = new Unit();
            if (unit == nullptr) break;
            unit->argument_count = instance.argument_count > 8 ? 8 : instance.argument_count;
            bool any = true;
            for (std::uint8_t argument = 0; argument < unit->argument_count; ++argument) {
                unit->signature[argument] = pass == 0 ? SignatureKind(instance.arguments[argument]) : Unit::ANY;
                if (unit->signature[argument] != Unit::ANY) any = false;
            }
            unit->generic = any;
            if (pass == 0 && any && !instance.generic) {
                // Signature quelconque : l'unite typee sert aussi de generique
                // si l'analyse n'a rien suppose des arguments.
                specialized_is_generic = true;
            }
            bool known = false;
            for (std::size_t current = 0; current < m_units.GetSize() && !known; ++current) {
                known = m_units[current]->function == instance.function && SameSignature(*m_units[current], *unit);
            }
            if (known || m_units.GetSize() >= MAX_UNITS) {
                delete unit;
                continue;
            }
            Compiler compiler(*this, pass == 0 ? &sema : nullptr, index);
            if (!compiler.CompileFunction(instance.function, *unit)) {
                delete unit;
                break;
            }
            unit = finish(unit);
            if (unit == nullptr) break;
            bool covered = false;
            for (std::size_t current = 0; current < m_units.GetSize() && !covered; ++current) {
                const Unit& other = *m_units[current];
                covered = other.function == instance.function && other.generic && SameCode(other, *unit);
            }
            if (covered) {
                // La generique existante fait deja exactement la meme chose.
                delete unit;
                continue;
            }
            if (pass == 1 && specialized != nullptr && SameCode(*specialized, *unit)) {
                // Les types n'ont rien change au code : une seule unite,
                // generique, suffit.
                for (std::uint8_t argument = 0; argument < specialized->argument_count; ++argument) {
                    specialized->signature[argument] = Unit::ANY;
                }
                specialized->generic = true;
                delete unit;
                break;
            }
            m_units.PushBack(unit);
            if (pass == 0) specialized = unit;
        }
    }
}

// ============================================================================
// EXECUTION
// ============================================================================

bool Interpreter::RunCompiledBody(std::uint16_t function_index, Flow& flow, bool& ran) {
    ran = false;
    if (m_engine == ExecutionEngine::Tree || m_frame_count == 0) return true;
    const NodeId declaration = m_functions[function_index].declaration;
    const Unit* sample = nullptr;
    for (std::size_t index = 0; index < m_units.GetSize(); ++index) {
        if (m_units[index]->function == declaration) {
            sample = m_units[index];
            break;
        }
    }
    if (sample == nullptr) return true;

    // Liaisons des variables locales : parametres deja lies par
    // BindParameters, les autres reservees (invisibles jusqu'a leur `let`).
    Frame& frame = m_frames[m_frame_count - 1];
    const std::size_t locals = sample->locals.GetSize();
    std::size_t missing = 0;
    for (std::size_t local = 0; local < locals; ++local) {
        bool found = false;
        for (std::uint8_t index = 0; index < frame.count; ++index) {
            if (frame.bindings[index].name == sample->locals[local]) {
                found = true;
                break;
            }
        }
        if (!found) ++missing;
    }
    if (frame.count + missing + 4 > MAX_BINDINGS) return true;
    Binding* slots[MAX_BINDINGS]{};
    for (std::size_t local = 0; local < locals; ++local) {
        const NameId name = sample->locals[local];
        for (std::uint8_t index = 0; index < frame.count; ++index) {
            if (frame.bindings[index].name == name) {
                slots[local] = &frame.bindings[index];
                break;
            }
        }
        if (slots[local] == nullptr) {
            Binding& reserved = frame.bindings[frame.count++];
            reserved = Binding{name, Value::Nil(), false, false};
            slots[local] = &reserved;
        }
    }

    // Unite dont la signature correspond aux arguments recus.
    const Unit* chosen = nullptr;
    for (std::size_t index = 0; index < m_units.GetSize() && chosen == nullptr; ++index) {
        const Unit& unit = *m_units[index];
        if (unit.function != declaration) continue;
        bool match = true;
        for (std::uint8_t argument = 0; argument < unit.argument_count && match; ++argument) {
            if (unit.signature[argument] == Unit::ANY) continue;
            match = argument < locals &&
                    static_cast<std::uint8_t>(slots[argument]->value.kind) == unit.signature[argument];
        }
        if (match) chosen = &unit;
    }
    if (chosen == nullptr || m_register_top + chosen->registers > REGISTER_STACK) return true;
    ran = true;
    return RunUnit(*chosen, slots, flow);
}

bool Interpreter::RunProgramUnit(Unit& unit, Flow& flow, bool& ran) {
    ran = false;
    if (m_engine == ExecutionEngine::Tree || m_register_top + unit.registers > REGISTER_STACK) return true;
    ran = true;
    return RunUnit(unit, nullptr, flow);
}

bool Interpreter::RunUnit(const Unit& unit, Binding* const* slots, Flow& flow) {
    if (m_registers == nullptr) {
        m_registers = new Value[REGISTER_STACK];
        if (m_registers == nullptr) return Fail("memoire insuffisante (registres)");
    }
    if (slots == nullptr && unit.locals.GetSize() != 0) return Fail("unite invalide : locales sans portee");
    if (!Step()) return false;
    ++m_compiled_runs;
    Value* const r = m_registers + m_register_top;
    for (std::size_t index = 0; index < unit.registers; ++index) r[index] = Value::Nil();
    m_register_top += unit.registers;
    struct RegisterGuard {
        std::size_t& top;
        std::size_t count;
        ~RegisterGuard() { top -= count; }
    } guard{m_register_top, unit.registers};

    const std::size_t size = unit.code.GetSize();
    std::size_t pc = 0;
    if (m_engine == ExecutionEngine::Native && !unit.native.tried) (void)NativeCompile(unit, Helpers());
    if (m_engine == ExecutionEngine::Native && unit.native.code != nullptr) {
        // Code machine : chemins rapides en ligne, le reste par ExecuteOne.
        NativeFrame frame;
        frame.registers = r;
        frame.vm = this;
        frame.unit = &unit;
        frame.slots = slots;
        frame.last = &m_last_result;
        frame.constants = unit.constants.GetData();
        frame.flow = static_cast<std::uint8_t>(flow);
        PrepareNativeCall(unit.native);
        const auto entry = reinterpret_cast<NativeEntry>(reinterpret_cast<std::uintptr_t>(unit.native.code));
        const bool ok = entry(&frame) != 0;
        flow = static_cast<Flow>(frame.flow);
        return ok && !m_failed;
    }
    while (pc < size) {
        const std::int64_t next = ExecuteOne(unit, slots, r, pc, flow);
        if (next < 0) return next == STOP && !m_failed;
        pc = static_cast<std::size_t>(next);
    }
    return !m_failed;
}

std::int64_t Interpreter::ExecuteOne(const Unit& unit, Binding* const* slots, Value* r, std::size_t pc, Flow& flow) {
    const auto failed = [](bool) { return FAILED; };
    const Instruction* const code = unit.code.GetData();
    const auto origin = [&unit](std::size_t at) { return unit.origins[at]; };
    const auto load = [&](NameId name, NodeId node, Value& value) {
        if (!Lookup(name, value)) {
            BasicText<120> message;
            message.Append("variable inconnue : ");
            message.Append(m_names.At(name));
            return Fail(node, message.CStr());
        }
        return value.IsMark() ? FailMark(value, name, node) : true;
    };
    const auto assign = [&](NameId name, Value value, NodeId node) {
        if (IsConstant(name)) return Fail(node, "affectation d'une constante");
        return Assign(name, value) ? true : Fail(node, "trop de variables");
    };

    const Instruction& instruction = code[pc];
    switch (instruction.op) {
    case Op::Nop:
    case Op::Data: break;
    case Op::LoadNil: r[instruction.a] = Value::Nil(); break;
    case Op::LoadBool: r[instruction.a] = Value::Bool(instruction.imm != 0); break;
    case Op::LoadInt: r[instruction.a] = Value::Int(instruction.imm); break;
    case Op::LoadConst: r[instruction.a] = unit.constants[static_cast<std::size_t>(instruction.imm)]; break;
    case Op::Move: r[instruction.a] = r[instruction.b]; break;
    case Op::LoadLocal: {
        const Binding& slot = *slots[instruction.b];
        if (slot.bound) {
            if (slot.value.IsMark()) return failed(FailMark(slot.value, slot.name, origin(pc)));
            r[instruction.a] = slot.value;
        } else if (!load(slot.name, origin(pc), r[instruction.a])) {
            return FAILED;
        }
        break;
    }
    case Op::StoreLocal: {
        Binding& slot = *slots[instruction.b];
        if (!slot.bound) {
            if (!assign(slot.name, r[instruction.a], origin(pc))) return FAILED;
            break;
        }
        if (slot.constant) return failed(Fail(origin(pc), "affectation d'une constante"));
        if (!Store(slot.value, r[instruction.a], &slot.type, slot.name)) {
            return failed(Fail(origin(pc), "trop de variables"));
        }
        break;
    }
    case Op::LoadName:
        if (!load(unit.names[static_cast<std::size_t>(instruction.imm)], origin(pc), r[instruction.a])) {
            return FAILED;
        }
        break;
    case Op::StoreName:
        if (!assign(unit.names[static_cast<std::size_t>(instruction.imm)], r[instruction.a], origin(pc))) {
            return FAILED;
        }
        break;
    case Op::Let: {
        const auto node = static_cast<NodeId>(instruction.imm);
        const Node& statement = m_nodes.At(node);
        TypeTag type{};
        if (statement.b != INVALID_NODE && !ResolveType(statement.b, type)) return FAILED;
        const Node& initializer = m_nodes.At(statement.a);
        const bool uninitialized =
            initializer.kind == NodeKind::NilLiteral && initializer.number == UNINITIALIZED;
        if (!Bind(statement.name, r[instruction.a], statement.c != 0, &type, !uninitialized)) {
            return failed(Fail(node, statement.c != 0 ? "constante deja definie ou trop de variables"
                                               : "trop de variables locales"));
        }
        break;
    }
    case Op::SetLast: m_last_result = r[instruction.a]; break;
    case Op::Binary:
        if (!BinaryValues(origin(pc), static_cast<TokenType>(instruction.imm), r[instruction.b], r[instruction.c],
                          r[instruction.a])) {
            return FAILED;
        }
        break;
    case Op::Unary:
        if (!UnaryValue(origin(pc), static_cast<TokenType>(instruction.imm), r[instruction.b], r[instruction.a])) {
            return FAILED;
        }
        break;
    case Op::ToBool: r[instruction.a] = Value::Bool(Truthy(m_values, r[instruction.b])); break;
    case Op::AddInt:
    case Op::SubInt:
    case Op::MulInt: {
        const Value left = r[instruction.b];
        const Value right = r[instruction.c];
        const TokenType op = instruction.op == Op::AddInt   ? TokenType::Plus
                             : instruction.op == Op::SubInt ? TokenType::Minus
                                                            : TokenType::Star;
        if (left.kind == ValueKind::Int && right.kind == ValueKind::Int) {
            std::int64_t result = 0;
            bool overflow = false;
            if (op == TokenType::Plus) overflow = __builtin_add_overflow(left.number, right.number, &result);
            if (op == TokenType::Minus) overflow = __builtin_sub_overflow(left.number, right.number, &result);
            if (op == TokenType::Star) overflow = __builtin_mul_overflow(left.number, right.number, &result);
            if (overflow) return failed(Fail(origin(pc), "depassement d'entier (int64)"));
            r[instruction.a] = Value::Int(result);
        } else if (!BinaryValues(origin(pc), op, left, right, r[instruction.a])) {
            return FAILED;
        }
        break;
    }
    case Op::AddIntImm: {
        const Value left = r[instruction.b];
        if (left.kind == ValueKind::Int) {
            std::int64_t result = 0;
            if (__builtin_add_overflow(left.number, static_cast<std::int64_t>(instruction.imm), &result)) {
                return failed(Fail(origin(pc), "depassement d'entier (int64)"));
            }
            r[instruction.a] = Value::Int(result);
            break;
        }
        // c = 1 : soustraction d'origine (x - k), rejouee telle quelle.
        const bool minus = instruction.c != 0;
        const Value constant = Value::Int(minus ? -static_cast<std::int64_t>(instruction.imm) : instruction.imm);
        if (!BinaryValues(origin(pc), minus ? TokenType::Minus : TokenType::Plus, left, constant,
                          r[instruction.a])) {
            return FAILED;
        }
        break;
    }
    case Op::CompareInt: {
        const Value left = r[instruction.b];
        const Value right = r[instruction.c];
        const auto op = static_cast<TokenType>(instruction.imm);
        if (left.kind == ValueKind::Int && right.kind == ValueKind::Int) {
            r[instruction.a] = Value::Bool(CompareInts(op, left.number, right.number));
        } else if (!BinaryValues(origin(pc), op, left, right, r[instruction.a])) {
            return FAILED;
        }
        break;
    }
    case Op::Jump:
        if (static_cast<std::size_t>(instruction.imm) <= pc && !Step()) return FAILED;
        return static_cast<std::int64_t>(instruction.imm);
    case Op::JumpIfFalse:
    case Op::JumpIfTrue:
        if (Truthy(m_values, r[instruction.a]) == (instruction.op == Op::JumpIfTrue)) {
            if (static_cast<std::size_t>(instruction.imm) <= pc && !Step()) return FAILED;
            return static_cast<std::int64_t>(instruction.imm);
        }
        break;
    case Op::BranchInt: {
        const Value left = r[instruction.b];
        const Value right = r[instruction.c];
        const auto op = static_cast<TokenType>(instruction.a);
        bool taken = false;
        if (left.kind == ValueKind::Int && right.kind == ValueKind::Int) {
            taken = CompareInts(op, left.number, right.number);
        } else {
            Value result;
            if (!BinaryValues(origin(pc), op, left, right, result)) return FAILED;
            taken = Truthy(m_values, result);
        }
        if (!taken) {
            return static_cast<std::int64_t>(instruction.imm);
        }
        break;
    }
    case Op::Call: {
        if (!Step()) return FAILED;
        Value result;
        if (!CallValue(r[instruction.b], r + instruction.imm, instruction.c, result)) return FAILED;
        r[instruction.a] = result;
        break;
    }
    case Op::IterPrepare: {
        const Value iterable = r[instruction.a];
        std::size_t count = 0;
        if (iterable.kind == ValueKind::List) {
            count = m_values.Count(iterable);
        } else if (iterable.kind == ValueKind::Text) {
            count = m_values.Text(iterable).Size();
        } else if (iterable.kind != ValueKind::Nil) {
            return failed(Fail(origin(pc), "for attend une liste ou un texte"));
        }
        r[instruction.a + 1] = Value::Int(static_cast<std::int64_t>(count));
        r[instruction.a + 2] = Value::Int(0);
        break;
    }
    case Op::IterNext: {
        const Value iterable = r[instruction.a];
        const std::int64_t position = r[instruction.a + 2].number;
        // Nombre fixe au depart (comme l'arbre), borne par la taille
        // reelle : un IR charge d'un fichier ne lit jamais hors limites.
        std::int64_t available = 0;
        if (iterable.kind == ValueKind::List) {
            available = static_cast<std::int64_t>(m_values.Count(iterable));
        } else if (iterable.kind == ValueKind::Text) {
            available = static_cast<std::int64_t>(m_values.Text(iterable).Size());
        }
        if (r[instruction.a + 1].number < available) available = r[instruction.a + 1].number;
        if (position < 0 || position >= available) {
            return static_cast<std::int64_t>(instruction.imm);
        }
        Value item;
        const auto at = static_cast<std::size_t>(position);
        if (iterable.kind == ValueKind::List) {
            item = m_values.At(iterable, at);
        } else if (!MakeText(m_values.Text(iterable).Sub(at, 1), item)) {
            return failed(Fail(origin(pc), "arena de textes pleine"));
        }
        if (!Bind(unit.names[instruction.b], item)) return failed(Fail(origin(pc), "variable de boucle impossible"));
        r[instruction.a + 2] = Value::Int(position + 1);
        break;
    }
    case Op::EvalNode: {
        Value value;
        if (!Evaluate(static_cast<NodeId>(instruction.imm), value)) return FAILED;
        r[instruction.a] = value;
        break;
    }
    case Op::ExecNode: {
        Flow inner = Flow::Normal;
        if (!ExecuteNode(static_cast<NodeId>(instruction.imm), inner)) return FAILED;
        if (m_failed) return FAILED;
        if (inner == Flow::Return) {
            flow = Flow::Return;
            return STOP;
        }
        if (inner == Flow::Break || inner == Flow::Continue) {
            const std::int32_t target = code[pc + (inner == Flow::Break ? 1 : 2)].imm;
            if (target < 0) {
                flow = inner;
                return STOP;
            }
            if (static_cast<std::size_t>(target) <= pc && !Step()) return FAILED;
            return target;
        }
        return static_cast<std::int64_t>(pc + 3);
    }
    case Op::Return:
        m_return_value = r[instruction.a];
        flow = Flow::Return;
        return m_failed ? FAILED : STOP;
    case Op::ReturnNil: return m_failed ? FAILED : STOP;
    case Op::Count_: return failed(Fail("instruction invalide"));
    }
    return static_cast<std::int64_t>(pc + 1);
}

std::int64_t Interpreter::NativeExecute(NativeFrame* frame, std::uint64_t pc) {
    auto flow = static_cast<Flow>(frame->flow);
    const std::int64_t next = frame->vm->ExecuteOne(*frame->unit, static_cast<Binding* const*>(frame->slots),
                                                    frame->registers, static_cast<std::size_t>(pc), flow);
    frame->flow = static_cast<std::uint8_t>(flow);
    return next;
}

std::int64_t Interpreter::NativeTick(NativeFrame* frame) { return frame->vm->Step() ? 1 : 0; }

// ============================================================================
// BUILTINS
// ============================================================================

void Interpreter::DisassembleFunction(NodeId declaration, String& output) const {
    for (std::size_t index = 0; index < m_units.GetSize(); ++index) {
        const Unit& unit = *m_units[index];
        if (unit.function != declaration) continue;
        BasicText<160> header;
        header.Append("unite ");
        const Node& node = m_nodes.At(declaration);
        header.Append(node.name != INVALID_NAME ? m_names.At(node.name) : StringView{"<lambda>"});
        header.Append('(');
        for (std::uint8_t argument = 0; argument < unit.argument_count; ++argument) {
            if (argument != 0) header.Append(", ");
            header.Append(unit.signature[argument] == Unit::ANY
                              ? "any"
                              : KindName(static_cast<ValueKind>(unit.signature[argument])));
        }
        header.Append(") : ");
        header.AppendUnsigned(unit.code.GetSize());
        header.Append(" instructions (");
        header.AppendUnsigned(unit.source_size);
        header.Append(" avant optimisation), ");
        header.AppendUnsigned(unit.registers);
        header.Append(" registres, ");
        header.AppendUnsigned(unit.locals.GetSize());
        header.Append(" locales");
        if (unit.native.code != nullptr) {
            header.Append(", natif ");
            header.AppendUnsigned(unit.native.size);
            header.Append(" octets");
        }
        header.Append('\n');
        AppendOutput(output, header.View());
        String listing;
        Disassemble(unit, m_names, m_values, listing);
        AppendOutput(output, listing.View());
    }
}

bool Interpreter::CompileReport(StringView path, StringView output_path, Value& result) {
    result = Value::Bool(false);
    if (m_host == nullptr) return Fail("aucun hote systeme lie");
    if (IsCompiledPath(path)) return Fail("compile : le source est deja compile (.auc)");
    if (!output_path.Empty() && !IsCompiledPath(output_path)) {
        return Fail("compile : le fichier produit doit finir par .auc");
    }
    String source;
    aura::kernel::lib::Text error;
    if (!m_host->ReadScript(path, source, error)) {
        return Fail(error.Empty() ? "compile : fichier illisible" : error.CStr());
    }
    if (source.GetLength() > MAX_SCRIPT_BYTES) return Fail("compile : fichier trop long");

    String report;
    const auto line_prefix = [&report, path](std::uint16_t line) {
        report.Append(path);
        report.Append(":");
        BasicText<8> number;
        number.AppendUnsigned(line);
        report.Append(number.View());
        report.Append(": ");
    };

    m_lexer.Reset(source.View());
    if (!m_lexer.Scan()) {
        line_prefix(m_lexer.ErrorLine());
        report.Append("erreur: ");
        report.Append(m_lexer.Error().View());
        report.Append("\n");
        if (m_output != nullptr) AppendOutput(*m_output, report.View());
        return true;
    }
    const std::size_t start = m_nodes.Count();
    NodeId program = INVALID_NODE;
    {
        Parser parser(m_lexer, m_nodes, m_names, m_values);
        if (!parser.Parse(program)) {
            m_nodes.Rewind(start);
            line_prefix(parser.ErrorLine());
            report.Append("erreur: ");
            report.Append(parser.Error().View());
            report.Append("\n");
            if (m_output != nullptr) AppendOutput(*m_output, report.View());
            return true;
        }
    }

    // Compilation : analyse stricte (tout type doit etre connu), toutes les
    // instances, puis l'IR de chacune.
    auto* sema = new Sema(*this, SemaMode::Strict);
    if (sema == nullptr) {
        m_nodes.Rewind(start);
        return Fail("memoire insuffisante");
    }
    const bool ok = sema->Analyze(program, static_cast<NodeId>(start), static_cast<NodeId>(m_nodes.Count()));
    std::size_t errors = 0;
    std::size_t warnings = 0;
    for (std::size_t index = 0; index < sema->DiagnosticCount(); ++index) {
        const Diagnostic& diagnostic = sema->DiagnosticAt(index);
        line_prefix(diagnostic.line);
        report.Append(diagnostic.error ? "erreur: " : "avertissement: ");
        report.Append(diagnostic.message.View());
        report.Append("\n");
        if (diagnostic.error) {
            ++errors;
        } else {
            ++warnings;
        }
    }

    std::size_t units = 0;
    std::size_t instructions = 0;
    std::size_t before = 0;
    std::size_t natives = 0;
    bool written = true;
    if (ok) {
        // Unites temporaires : elles designent des noeuds rendus a la fin.
        aura::kernel::lib::Vector<Unit*> saved = static_cast<aura::kernel::lib::Vector<Unit*>&&>(m_units);
        m_units = aura::kernel::lib::Vector<Unit*>{};
        Unit* const saved_program = m_pending_program;
        m_pending_program = nullptr;
        const ExecutionEngine engine = m_engine;
        if (m_engine == ExecutionEngine::Tree) m_engine = ExecutionEngine::Bytecode;
        CompileUnits(*sema);
        m_engine = engine;

        String listing;
        if (m_pending_program != nullptr) {
            const Unit& unit = *m_pending_program;
            ++units;
            instructions += unit.code.GetSize();
            before += unit.source_size;
            BasicText<96> header;
            header.Append("programme : ");
            header.AppendUnsigned(unit.code.GetSize());
            header.Append(" instructions, ");
            header.AppendUnsigned(unit.registers);
            header.Append(" registres\n");
            listing.Append(header.View());
            Disassemble(unit, m_names, m_values, listing);
        }
        NodeId listed[MAX_UNITS]{};
        std::size_t listed_count = 0;
        for (std::size_t index = 0; index < m_units.GetSize(); ++index) {
            const Unit& unit = *m_units[index];
            ++units;
            instructions += unit.code.GetSize();
            before += unit.source_size;
            if (unit.native.code != nullptr) ++natives;
            bool seen = false;
            for (std::size_t known = 0; known < listed_count; ++known) seen = seen || listed[known] == unit.function;
            if (seen) continue;
            listed[listed_count++] = unit.function;
            DisassembleFunction(unit.function, listing);
        }
        BasicText<192> summary;
        summary.Append(path);
        summary.Append(" : ");
        summary.AppendUnsigned(units);
        summary.Append(" unites, ");
        summary.AppendUnsigned(instructions);
        summary.Append(" instructions (");
        summary.AppendUnsigned(before);
        summary.Append(" avant optimisation), ");
        summary.AppendUnsigned(errors);
        summary.Append(errors > 1 ? " erreurs, " : " erreur, ");
        summary.AppendUnsigned(warnings);
        summary.Append(warnings > 1 ? " avertissements" : " avertissement");
        if (natives != 0) {
            summary.Append(", ");
            summary.AppendUnsigned(natives);
            summary.Append(" en code natif ");
            summary.Append(NativeArchitecture());
        }
        summary.Append("\n");
        report.Append(summary.View());
        if (!output_path.Empty()) {
            aura::kernel::lib::Text failure;
            if (WriteCompiled(output_path, source.View(), program, static_cast<NodeId>(start),
                              static_cast<NodeId>(m_nodes.Count()), failure)) {
                report.Append("ecrit : ");
                report.Append(output_path);
                report.Append("\n");
            } else {
                report.Append("erreur: ");
                report.Append(failure.View());
                report.Append("\n");
                written = false;
            }
        }
        // Avec un fichier produit, le rapport reste court : disasm() le detaille.
        if (output_path.Empty()) report.Append(listing.View());

        ClearUnits(0);
        m_units = static_cast<aura::kernel::lib::Vector<Unit*>&&>(saved);
        delete m_pending_program;
        m_pending_program = saved_program;
    } else {
        BasicText<128> summary;
        summary.Append(path);
        summary.Append(" : compilation refusee, ");
        summary.AppendUnsigned(errors);
        summary.Append(errors > 1 ? " erreurs\n" : " erreur\n");
        report.Append(summary.View());
    }
    delete sema;
    m_nodes.Rewind(start);
    if (m_output != nullptr) AppendOutput(*m_output, report.View());
    result = Value::Bool(ok && written);
    return true;
}

bool Interpreter::CompilerBuiltin(Builtin builtin, const Value* arguments, std::size_t count, Value& result) {
    result = Value::Nil();
    switch (builtin) {
    case Builtin::Engine: {
        if (count > 1 || (count == 1 && arguments[0].kind != ValueKind::Text)) {
            return Fail("engine attend un nom : natif, bytecode ou arbre");
        }
        if (count == 1) {
            const StringView name = m_values.Text(arguments[0]);
            ExecutionEngine wanted = ExecutionEngine::Tree;
            if (name == StringView{"natif"}) {
                wanted = ExecutionEngine::Native;
            } else if (name == StringView{"bytecode"}) {
                wanted = ExecutionEngine::Bytecode;
            } else if (name != StringView{"arbre"}) {
                return Fail("engine attend un nom : natif, bytecode ou arbre");
            }
            if (!SetEngine(wanted)) return Fail("moteur natif indisponible sur cette architecture");
        }
        return MakeText(StringView{EngineName(m_engine)}, result) ? true : Fail("arena de textes pleine");
    }
    case Builtin::Disasm: {
        if (count != 1 || arguments[0].kind != ValueKind::Function || arguments[0].index >= m_function_count) {
            return Fail("disasm attend une fonction");
        }
        const NodeId declaration = m_functions[arguments[0].index].declaration;
        String listing;
        DisassembleFunction(declaration, listing);
        if (listing.GetLength() == 0) {
            listing.Append(m_engine == ExecutionEngine::Tree ? "aucune unite : moteur arbre\n"
                                                             : "aucune unite compilee pour cette fonction\n");
        }
        if (m_output != nullptr) AppendOutput(*m_output, listing.View());
        return true;
    }
    case Builtin::Compile: {
        if (count < 1 || count > 2 || arguments[0].kind != ValueKind::Text ||
            (count == 2 && arguments[1].kind != ValueKind::Text)) {
            return Fail("compile attend un chemin de script (et un fichier .auc)");
        }
        const String path{m_values.Text(arguments[0])};
        const String output{count == 2 ? m_values.Text(arguments[1]) : StringView{}};
        return CompileReport(path.View(), output.View(), result);
    }
    default: return Fail("builtin du compilateur inconnu");
    }
}

NativeHelpers Interpreter::Helpers() {
    NativeHelpers helpers;
    helpers.execute = &Interpreter::NativeExecute;
    helpers.tick = &Interpreter::NativeTick;
    return helpers;
}

} /* namespace aura::shell::lang */
