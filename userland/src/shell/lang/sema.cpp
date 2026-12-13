/**
 * @file sema.cpp
 * @brief Analyse statique d'Aura Shell (voir sema.hpp).
 *
 * L'analyse suit l'ordre d'execution : une passe par instruction, avec un
 * etat par variable (initialisee, deplacee, liberee) qui se fusionne aux
 * jonctions (`if`, `switch`) et se reboucle une fois sur les boucles, ce qui
 * revele les `move` d'une iteration lus par la suivante. Les fonctions sont
 * analysees a l'appel, pour les types des arguments (instances de template),
 * et celles qui ne sont jamais appelees le sont a la fin, de facon generique.
 */

#include "shell/lang/sema.hpp"

#include "shell/lang/interpreter.hpp"
#include "shell/lang/types.hpp"

namespace aura::shell::lang {

namespace {

    using aura::kernel::lib::StringView;

    constexpr std::size_t NONE_INDEX = static_cast<std::size_t>(-1);
    constexpr std::uint16_t RUNTIME_FUNCTION = 0x8000;

    [[nodiscard]] SType PointerType(std::uint8_t pointer, SType target) {
        SType type;
        type.kind = SKind::Pointer;
        type.pointer = pointer;
        type.elem = target.kind == SKind::Pointer ? SKind::Unknown : target.kind;
        type.klass = target.klass;
        type.ref = target.ref;
        return type;
    }

    [[nodiscard]] SType ListOf(SKind elem) {
        SType type = SType::Of(SKind::List);
        type.elem = elem;
        return type;
    }

    [[nodiscard]] bool Nullable(SKind kind) {
        switch (kind) {
        case SKind::Nil:
        case SKind::Object:
        case SKind::Pointer:
        case SKind::List:
        case SKind::Table:
        case SKind::Fn:
        case SKind::Unknown:
        case SKind::Dependent: return true;
        default: return false;
        }
    }

    /// Enfants d'un noeud : `single` pour un noeud, `chain` pour une liste.
    template <typename Visit>
    void ForEachChild(const NodeArena& nodes, NodeId id, Visit&& visit) {
        const Node& node = nodes.At(id);
        const auto single = [&](NodeId child) {
            if (child != INVALID_NODE && nodes.Valid(child)) visit(child);
        };
        const auto chain = [&](NodeId child) {
            for (NodeId current = child; current != INVALID_NODE && nodes.Valid(current);
                 current = nodes.At(current).next) {
                visit(current);
            }
        };
        switch (node.kind) {
        case NodeKind::Let: single(node.a); single(node.b); break;
        case NodeKind::Parameter: single(node.b); break;
        case NodeKind::TypeRef: chain(node.a); break;
        case NodeKind::FunctionDecl: chain(node.a); chain(node.b); single(node.c); chain(node.d); break;
        case NodeKind::Lambda: chain(node.a); chain(node.b); single(node.c); break;
        case NodeKind::ClassDecl: chain(node.a); chain(node.c); break;
        case NodeKind::NewClass: chain(node.b); chain(node.c); break;
        case NodeKind::Expression:
        case NodeKind::Return:
        case NodeKind::Member:
        case NodeKind::Unary:
        case NodeKind::PointerNew:
        case NodeKind::PointerWeak:
        case NodeKind::PointerRef:
        case NodeKind::Move:
        case NodeKind::Deref:
        case NodeKind::Drop:
        case NodeKind::Argument:
        case NodeKind::ListItem:
        case NodeKind::TableItem:
        case NodeKind::EnumItem: single(node.a); break;
        case NodeKind::Block:
        case NodeKind::NamespaceDecl:
        case NodeKind::ListLiteral:
        case NodeKind::TableLiteral:
        case NodeKind::EnumDecl: chain(node.a); break;
        case NodeKind::If: single(node.a); chain(node.b); chain(node.c); break;
        case NodeKind::While:
        case NodeKind::ForIn: single(node.a); chain(node.b); break;
        case NodeKind::DoWhile: chain(node.a); single(node.b); break;
        case NodeKind::Switch:
        case NodeKind::Case: single(node.a); chain(node.b); break;
        case NodeKind::Index:
        case NodeKind::Binary:
        case NodeKind::Assign: single(node.a); single(node.b); break;
        case NodeKind::Call: single(node.a); chain(node.b); break;
        default: break;
        }
    }

    NodeId SubtreeStart(const NodeArena& nodes, NodeId id, std::uint16_t depth = 0) {
        NodeId lowest = id;
        if (depth > 200) return lowest;
        ForEachChild(nodes, id, [&](NodeId child) {
            const NodeId start = SubtreeStart(nodes, child, static_cast<std::uint16_t>(depth + 1));
            if (start < lowest) lowest = start;
        });
        return lowest;
    }

    template <typename Visit>
    void VisitSubtree(const NodeArena& nodes, NodeId id, Visit& visit, std::uint16_t depth = 0) {
        if (depth > 200) return;
        visit(id);
        ForEachChild(nodes, id, [&](NodeId child) {
            VisitSubtree(nodes, child, visit, static_cast<std::uint16_t>(depth + 1));
        });
    }

    [[nodiscard]] bool StartsWithUnderscore(StringView name) { return name.Size() != 0 && name[0] == '_'; }

    // --- Nombres : SKind <-> ValueKind ---
    [[nodiscard]] constexpr bool IsIntegerS(SKind kind) { return kind >= SKind::Int8 && kind <= SKind::Uint128; }
    [[nodiscard]] constexpr bool IsFloatS(SKind kind) { return kind >= SKind::Float8 && kind <= SKind::Float128; }
    [[nodiscard]] constexpr bool IsNumberS(SKind kind) { return IsIntegerS(kind) || IsFloatS(kind); }

    [[nodiscard]] ValueKind ToValueKind(SKind kind) {
        switch (kind) {
        case SKind::Int8: return ValueKind::Int8;
        case SKind::Int16: return ValueKind::Int16;
        case SKind::Int32: return ValueKind::Int32;
        case SKind::Int64: return ValueKind::Int;
        case SKind::Int128: return ValueKind::Int128;
        case SKind::Uint8: return ValueKind::Uint8;
        case SKind::Uint16: return ValueKind::Uint16;
        case SKind::Uint32: return ValueKind::Uint32;
        case SKind::Uint64: return ValueKind::Uint64;
        case SKind::Uint128: return ValueKind::Uint128;
        case SKind::Float8: return ValueKind::Float8;
        case SKind::Float16: return ValueKind::Float16;
        case SKind::Float32: return ValueKind::Float32;
        case SKind::Float64: return ValueKind::Float64;
        case SKind::Float128: return ValueKind::Float128;
        default: return ValueKind::Nil;
        }
    }

    [[nodiscard]] SKind FromValueKind(ValueKind kind) {
        switch (kind) {
        case ValueKind::Int8: return SKind::Int8;
        case ValueKind::Int16: return SKind::Int16;
        case ValueKind::Int32: return SKind::Int32;
        case ValueKind::Int: return SKind::Int64;
        case ValueKind::Int128: return SKind::Int128;
        case ValueKind::Uint8: return SKind::Uint8;
        case ValueKind::Uint16: return SKind::Uint16;
        case ValueKind::Uint32: return SKind::Uint32;
        case ValueKind::Uint64: return SKind::Uint64;
        case ValueKind::Uint128: return SKind::Uint128;
        case ValueKind::Float8: return SKind::Float8;
        case ValueKind::Float16: return SKind::Float16;
        case ValueKind::Float32: return SKind::Float32;
        case ValueKind::Float64: return SKind::Float64;
        case ValueKind::Float128: return SKind::Float128;
        case ValueKind::Bool: return SKind::Bool;
        case ValueKind::Text: return SKind::Text;
        case ValueKind::Nil: return SKind::Nil;
        case ValueKind::Table: return SKind::Table;
        case ValueKind::Function: return SKind::Fn;
        default: return SKind::Unknown;
        }
    }

    /// Bits d'un type numerique (8 a 128).
    [[nodiscard]] std::uint32_t BitsOf(SKind kind) { return NumberBits(ToValueKind(kind)); }

    /// Affectation implicite d'un nombre (memes regles que l'execution :
    /// number.hpp). int64 et float64 sont les types des litteraux : ils
    /// s'adaptent, la valeur est verifiee a l'execution.
    [[nodiscard]] bool NumberAssignable(SKind target, SKind value) {
        if (target == value) return true;
        if (IsIntegerS(target)) {
            if (!IsIntegerS(value)) return false;  // decimal vers entier : explicite
            if (value == SKind::Int64) return true;
            const bool target_unsigned = target >= SKind::Uint8;
            const bool value_unsigned = value >= SKind::Uint8;
            if (target_unsigned == value_unsigned) return BitsOf(value) <= BitsOf(target);
            return value_unsigned && BitsOf(value) < BitsOf(target);
        }
        if (IsFloatS(value)) return value == SKind::Float64 || BitsOf(value) <= BitsOf(target);
        return true;  // entier vers decimal : exactitude verifiee a l'execution
    }

} /* namespace */

bool SameType(const SType& left, const SType& right) {
    return left.kind == right.kind && left.pointer == right.pointer && left.elem == right.elem &&
           left.klass == right.klass && left.ref == right.ref;
}

Sema::Sema(Interpreter& vm, SemaMode mode) : m_vm(vm), m_mode(mode) {}

Sema::~Sema() {
    for (std::size_t index = 0; index < m_instance_count; ++index) delete m_instances[index];
    for (std::uint8_t index = 0; index < m_depth; ++index) delete m_scopes[index];
}

// ============================================================================
// DIAGNOSTICS
// ============================================================================

std::uint16_t Sema::LineOf(NodeId node) const {
    return m_vm.m_nodes.Valid(node) ? m_vm.m_nodes.At(node).line : 0;
}

void Sema::Report(NodeId node, bool error, const char* message) {
    if (m_nesting != 0) return;  // code inaccessible : deja signale
    const std::uint16_t line = LineOf(node);
    for (std::size_t index = 0; index < m_diagnostic_count; ++index) {
        if (m_diagnostics[index].line == line && m_diagnostics[index].message.View() == StringView{message}) {
            if (error && !m_diagnostics[index].error) {
                m_diagnostics[index].error = true;
                ++m_errors;
            }
            return;
        }
    }
    if (error) ++m_errors;
    if (m_diagnostic_count >= MAX_DIAGNOSTICS) return;
    Diagnostic& diagnostic = m_diagnostics[m_diagnostic_count++];
    diagnostic.line = line;
    diagnostic.error = error;
    diagnostic.message.Assign(message);
}

void Sema::Strict(NodeId node, const char* message) {
    Report(node, m_mode == SemaMode::Strict, message);
}

void Sema::Lint(NodeId node, const char* message) {
    if (m_lint) Strict(node, message);
}

bool Sema::MarkLinted(NodeId function) {
    for (std::uint8_t index = 0; index < m_linted_count; ++index) {
        if (m_linted[index] == function) return false;
    }
    if (m_linted_count < 32) m_linted[m_linted_count++] = function;
    return true;
}

void Sema::NoteAssigned(NameId name) {
    for (LoopInfo* loop = m_loop; loop != nullptr; loop = loop->parent) {
        if (loop->assigned_count < 16) {
            loop->assigned[loop->assigned_count++] = name;
        } else {
            loop->assigns_overflow = true;
        }
    }
}

void Sema::NoteCall() {
    for (LoopInfo* loop = m_loop; loop != nullptr; loop = loop->parent) loop->calls = true;
    // Portee dynamique : la fonction appelee peut initialiser une variable
    // de ses appelants. Ce qui etait certain devient seulement possible.
    for (std::uint8_t depth = 0; depth < m_depth; ++depth) {
        Scope* scope = m_scopes[depth];
        for (std::uint8_t index = 0; index < scope->count; ++index) {
            if (scope->vars[index].init == Init::Unassigned) scope->vars[index].init = Init::Maybe;
        }
    }
}

void Sema::ReportName(NodeId node, bool error, const char* before, NameId name, const char* after) {
    aura::kernel::lib::BasicText<160> message;
    message.Append(before);
    message.Append(m_vm.m_names.At(name));
    message.Append(after);
    Report(node, error, message.CStr());
}

void Sema::NotTypable(NodeId node, NameId name, const char* reason) {
    m_typable = false;
    if (m_mode != SemaMode::Strict) return;
    aura::kernel::lib::BasicText<160> message;
    message.Append("type de ");
    message.Append(m_vm.m_names.At(name));
    message.Append(" inconnu (");
    message.Append(reason);
    message.Append(") : annotez-le, par exemple `let ");
    message.Append(m_vm.m_names.At(name));
    message.Append(": text = ...`");
    Report(node, true, message.CStr());
}

// ============================================================================
// TYPES
// ============================================================================

void Sema::DescribeType(SType type, aura::kernel::lib::BasicText<64>& text) const {
    const auto class_name = [this, &text](std::uint16_t klass) {
        if ((klass & LOCAL_CLASS) != 0) {
            const NodeId node = LocalClass(klass);
            text.Append(node != INVALID_NODE ? m_vm.m_names.At(m_vm.m_nodes.At(node).name) : StringView{"objet"});
        } else if (klass < m_vm.m_class_count) {
            text.Append(m_vm.m_names.At(m_vm.m_classes[klass].name));
        } else {
            text.Append("objet");
        }
    };
    switch (type.kind) {
    case SKind::Unknown: text.Append("dynamique"); return;
    case SKind::Dependent: text.Append("T"); return;
    case SKind::Object: class_name(type.klass); return;
    case SKind::Class: text.Append("classe "); class_name(type.klass); return;
    case SKind::Pointer:
        text.Append(PointerKindName(static_cast<PointerKind>(type.pointer - 1)));
        text.Append(' ');
        if (type.elem == SKind::Object) {
            class_name(type.klass);
        } else {
            DescribeType(SType::Of(type.elem), text);
        }
        return;
    case SKind::Nil: text.Append("nil"); return;
    case SKind::Bool: text.Append("bool"); return;
    case SKind::Int64: text.Append("int"); return;
    case SKind::Text: text.Append("text"); return;
    case SKind::List:
        text.Append("list");
        if (type.elem != SKind::Unknown) {
            text.Append('<');
            DescribeType(SType::Of(type.elem), text);
            text.Append('>');
        }
        return;
    case SKind::Table: text.Append("table"); return;
    case SKind::Fn: text.Append("fn"); return;
    case SKind::Enum: text.Append("enum"); return;
    case SKind::EnumItem: text.Append("valeur d'enum"); return;
    case SKind::Namespace: text.Append("namespace"); return;
    case SKind::Builtin: text.Append("fonction native"); return;
    case SKind::Super: text.Append("super"); return;
    case SKind::Void: text.Append("rien"); return;
    default:
        text.Append(IsNumberS(type.kind) ? NumberKindName(ToValueKind(type.kind)) : "?");
        return;
    }
}

NodeId Sema::LocalClass(std::uint16_t klass) const {
    const std::uint16_t index = static_cast<std::uint16_t>(klass & ~LOCAL_CLASS);
    return index < m_class_count ? m_classes[index] : INVALID_NODE;
}

bool Sema::FindLocalClass(NameId name, std::uint16_t& klass) const {
    for (std::uint8_t index = m_class_count; index != 0; --index) {
        if (m_vm.m_nodes.At(m_classes[index - 1]).name == name) {
            klass = static_cast<std::uint16_t>((index - 1) | LOCAL_CLASS);
            return true;
        }
    }
    return false;
}

namespace {

    /// Classe nommee : locale (declaree par le texte) d'abord, puis connue
    /// de l'interpreteur.
    struct ClassView {
        bool local = false;
        NodeId node = INVALID_NODE;              // ClassDecl si locale
        const void* runtime = nullptr;           // ClassDefinition si connue
    };

} /* namespace */

bool Sema::Assignable(SType target, SType value) const {
    if (!target.Known() || !value.Known()) return true;
    if (value.kind == SKind::Nil) return Nullable(target.kind);
    if (target.kind == SKind::Table && (value.kind == SKind::EnumItem || value.kind == SKind::Enum)) return true;
    if (IsNumberS(target.kind) && IsNumberS(value.kind)) return NumberAssignable(target.kind, value.kind);
    if (target.kind != value.kind) return false;
    switch (target.kind) {
    case SKind::List:
        return target.elem == SKind::Unknown || value.elem == SKind::Unknown || target.elem == value.elem;
    case SKind::Object: {
        if (target.klass == SType::NONE || value.klass == SType::NONE) return true;
        // Chaine des parents de la valeur.
        std::uint16_t current = value.klass;
        for (int guard = 0; guard < 16 && current != SType::NONE; ++guard) {
            if (current == target.klass) return true;
            NameId parent = INVALID_NAME;
            if ((current & LOCAL_CLASS) != 0) {
                const NodeId node = LocalClass(current);
                if (node == INVALID_NODE) return true;
                parent = m_vm.m_nodes.At(node).d;
            } else if (current < m_vm.m_class_count) {
                const std::int16_t runtime_parent = m_vm.m_classes[current].parent;
                current = runtime_parent < 0 ? SType::NONE : static_cast<std::uint16_t>(runtime_parent);
                continue;
            } else {
                return true;
            }
            if (parent == INVALID_NAME) return false;
            std::uint16_t next = SType::NONE;
            if (!FindLocalClass(parent, next)) {
                for (std::uint16_t index = 0; index < m_vm.m_class_count; ++index) {
                    if (m_vm.m_classes[index].used && m_vm.m_classes[index].name == parent) next = index;
                }
            }
            current = next;
        }
        return false;
    }
    case SKind::Pointer:
        // Un emprunt (ref) accepte un proprietaire : il l'emprunte.
        if (target.pointer != value.pointer &&
            !(target.pointer == static_cast<std::uint8_t>(PointerKind::Ref) + 1 && value.pointer != 0)) {
            return false;
        }
        if (target.elem == SKind::Unknown || value.elem == SKind::Unknown) return true;
        if (target.elem != value.elem) return false;
        if (target.elem == SKind::Object) {
            SType left = SType::Of(SKind::Object);
            left.klass = target.klass;
            SType right = SType::Of(SKind::Object);
            right.klass = value.klass;
            return Assignable(left, right);
        }
        return true;
    default: return true;
    }
}

SType Sema::Merge(SType left, SType right, bool& conflict) const {
    if (left.kind == SKind::Void) return right;
    if (right.kind == SKind::Void) return left;
    if (left.kind == SKind::Nil && Nullable(right.kind)) return right;
    if (right.kind == SKind::Nil && Nullable(left.kind)) return left;
    if (!left.Known()) return left;
    if (!right.Known()) return right;
    if (left.kind == right.kind) {
        if (left.kind == SKind::List && left.elem != right.elem) return ListOf(SKind::Unknown);
        if (left.kind == SKind::Object && left.klass != right.klass) {
            if (Assignable(left, right)) return left;
            if (Assignable(right, left)) return right;
            conflict = true;
            return SType::Of(SKind::Unknown);
        }
        return left;
    }
    conflict = true;
    return SType::Of(SKind::Unknown);
}

SType Sema::TypeFromAnnotation(NodeId type_node, bool report) {
    if (type_node == INVALID_NODE || !m_vm.m_nodes.Valid(type_node)) return SType::Of(SKind::Unknown);
    const Node& type = m_vm.m_nodes.At(type_node);
    SType inner = SType::Of(SKind::Unknown);
    ValueKind kind = ValueKind::Nil;
    std::uint8_t tag_kind = 0;
    const StringView name = m_vm.m_names.At(type.name);
    bool resolved = false;
    if (BuiltinTypeKind(name, kind, tag_kind)) {
        resolved = true;
        if (tag_kind != TypeTag::ANY) {
            switch (kind) {
            case ValueKind::Bool: inner = SType::Of(SKind::Bool); break;
            case ValueKind::Text: inner = SType::Of(SKind::Text); break;
            case ValueKind::Table: inner = SType::Of(SKind::Table); break;
            case ValueKind::Function: inner = SType::Of(SKind::Fn); break;
            case ValueKind::Nil: inner = SType::Of(SKind::Nil); break;
            case ValueKind::List: {
                SKind elem = SKind::Unknown;
                if (type.a != INVALID_NODE) elem = TypeFromAnnotation(type.a, report).kind;
                inner = ListOf(elem == SKind::Pointer || elem == SKind::Object ? SKind::Unknown : elem);
                break;
            }
            default:
                if (IsNumberKind(kind)) inner = SType::Of(FromValueKind(kind));
                break;
            }
        }
    }
    // Parametre de template visible.
    if (!resolved && m_scope != nullptr) {
        for (int list = 0; list < 2 && !resolved; ++list) {
            const NodeId first = list == 0 ? m_scope->type_params : m_scope->class_type_params;
            std::size_t position = 0;
            for (NodeId current = first; current != INVALID_NODE; current = m_vm.m_nodes.At(current).next, ++position) {
                if (m_vm.m_nodes.At(current).name != type.name) continue;
                const std::size_t slot = list == 0 ? position : 4 + position;
                inner = slot < 8 ? m_scope->type_bindings[slot] : SType::Of(SKind::Dependent);
                if (inner.kind == SKind::Unknown) inner = SType::Of(SKind::Dependent);
                resolved = true;
                break;
            }
        }
    }
    if (!resolved) {
        std::uint16_t klass = SType::NONE;
        if (FindLocalClass(type.name, klass)) {
            resolved = true;
        } else {
            for (std::uint16_t index = 0; index < m_vm.m_class_count; ++index) {
                if (m_vm.m_classes[index].used && m_vm.m_classes[index].name == type.name) {
                    klass = index;
                    resolved = true;
                }
            }
        }
        if (resolved) {
            inner = SType::Of(SKind::Object);
            inner.klass = klass;
            if (type.a != INVALID_NODE) {
                // Arguments d'abord : un argument template (`Box<Box<int>>`)
                // reserve lui-meme une entree.
                TypeArgs arguments;
                for (NodeId current = type.a; current != INVALID_NODE && arguments.count < 4;
                     current = m_vm.m_nodes.At(current).next) {
                    arguments.types[arguments.count++] = TypeFromAnnotation(current, report);
                }
                if (m_type_arg_count < MAX_TYPE_ARGS) {
                    m_type_args[m_type_arg_count] = arguments;
                    inner.ref = m_type_arg_count++;
                }
            }
        }
    }
    if (!resolved) {
        // Enum (table) connu de l'interpreteur, ou declare plus haut.
        bool found = false;
        const SType global = LookupGlobal(type.name, found);
        if (found && (global.kind == SKind::Enum || global.kind == SKind::Table)) {
            inner = SType::Of(SKind::Table);
            resolved = true;
        }
    }
    if (!resolved) {
        if (report) ReportName(type_node, true, "type inconnu : ", type.name, "");
        return SType::Of(SKind::Unknown);
    }
    if (type.c == 0 || type.c == INVALID_NODE) return inner;
    return PointerType(static_cast<std::uint8_t>(type.c), inner);
}

bool Sema::SatisfiesConcept(NameId constraint, SType type, Scope& scope) {
    (void)scope;
    if (constraint == INVALID_NAME || !type.Known()) return true;
    const Concept wanted = ConceptFromName(m_vm.m_names.At(constraint));
    switch (wanted) {
    case Concept::Comparable: return IsNumberS(type.kind) || type.kind == SKind::Text;
    case Concept::Numeric: return IsNumberS(type.kind);
    case Concept::Container:
        return type.kind == SKind::List || type.kind == SKind::Text || type.kind == SKind::Table;
    case Concept::Equatable:
    case Concept::Printable: return true;
    default: break;
    }
    // Contrainte de classe : T doit en deriver.
    std::uint16_t klass = SType::NONE;
    bool found = FindLocalClass(constraint, klass);
    for (std::uint16_t index = 0; !found && index < m_vm.m_class_count; ++index) {
        if (m_vm.m_classes[index].used && m_vm.m_classes[index].name == constraint) {
            klass = index;
            found = true;
        }
    }
    if (!found) return true;  // concept inconnu : signale a la declaration
    SType wanted_type = SType::Of(SKind::Object);
    wanted_type.klass = klass;
    SType actual = type;
    if (actual.kind == SKind::Pointer) {
        actual = SType::Of(actual.elem);
        actual.klass = type.klass;
    }
    return actual.kind == SKind::Object && Assignable(wanted_type, actual);
}

// ============================================================================
// VARIABLES
// ============================================================================

std::uint8_t Sema::VarIndex(const Var* var) const {
    return static_cast<std::uint8_t>(var - m_scope->vars);
}

Sema::Var* Sema::FindVar(NameId name) {
    // Portee dynamique : la fonction courante, puis ses appelants analyses,
    // puis le programme (variables globales du texte).
    for (std::uint8_t depth = m_depth; depth != 0; --depth) {
        Scope* scope = m_scopes[depth - 1];
        for (std::uint8_t index = scope->count; index != 0; --index) {
            if (scope->vars[index - 1].name == name) return &scope->vars[index - 1];
        }
    }
    return nullptr;
}

Sema::Var* Sema::Declare(NameId name, SType type, NodeId node, Storage storage) {
    for (std::uint8_t index = 0; index < m_scope->count; ++index) {
        if (m_scope->vars[index].name == name) {
            Var& var = m_scope->vars[index];
            var.type = type;
            var.line = LineOf(node);
            var.init = Init::Assigned;
            var.life = Life::Live;
            var.borrow_of = 0xFF;
            return &var;
        }
    }
    if (m_scope->count >= MAX_VARS) {
        m_typable = false;
        return nullptr;
    }
    Var& var = m_scope->vars[m_scope->count++];
    var = Var{};
    var.name = name;
    var.type = type;
    var.storage = storage;
    var.line = LineOf(node);
    return &var;
}

SType Sema::LookupGlobal(NameId name, bool& found) {
    found = true;
    for (std::uint8_t index = 0; index < m_vm.m_global_count; ++index) {
        const Interpreter::Binding& binding = m_vm.m_globals[index];
        if (binding.name != name || !binding.bound) continue;
        const Value value = binding.value;
        switch (value.kind) {
        case ValueKind::Bool: return SType::Of(SKind::Bool);
        case ValueKind::Text: return SType::Of(SKind::Text);
        case ValueKind::List: return ListOf(SKind::Unknown);
        case ValueKind::Table: return SType::Of(SKind::Table);
        case ValueKind::Function: {
            SType type = SType::Of(SKind::Fn);
            type.ref = static_cast<std::uint16_t>(value.index | RUNTIME_FUNCTION);
            return type;
        }
        case ValueKind::Class: {
            SType type = SType::Of(SKind::Class);
            type.klass = value.index;
            return type;
        }
        case ValueKind::Object: {
            SType type = SType::Of(SKind::Object);
            type.klass = m_vm.m_values.Object(value).class_index;
            return type;
        }
        default: return IsNumberKind(value.kind) ? SType::Of(FromValueKind(value.kind)) : SType::Of(SKind::Unknown);
        }
    }
    found = false;
    return SType::Of(SKind::Unknown);
}

SType Sema::ReadName(NameId name, NodeId node) {
    if (Var* var = FindVar(name)) {
        if (var->reads < 0xFFFF) ++var->reads;
        if (m_nil_test) {
            // `x == nil` : tester l'absence de valeur n'est pas la lire.
        } else if (var->init == Init::Unassigned) {
            ReportName(node, true, "", name, " est lue avant d'etre initialisee");
        } else if (var->init == Init::Maybe) {
            ReportName(node, m_mode == SemaMode::Strict, "", name, " peut etre lue avant d'etre initialisee");
        }
        aura::kernel::lib::BasicText<160> message;
        const auto with_line = [&](const char* text) {
            message.Clear();
            message.Append(m_vm.m_names.At(name));
            message.Append(text);
            if (var->life_line != 0) {
                message.Append(" (ligne ");
                message.AppendUnsigned(var->life_line);
                message.Append(')');
            }
        };
        switch (var->life) {
        case Life::Moved: with_line(" est utilisee apres son deplacement"); Report(node, true, message.CStr()); break;
        case Life::Dropped: with_line(" est utilisee apres sa liberation"); Report(node, true, message.CStr()); break;
        case Life::MaybeMoved: with_line(" peut avoir ete deplacee"); Strict(node, message.CStr()); break;
        case Life::MaybeDropped: with_line(" peut avoir ete liberee"); Strict(node, message.CStr()); break;
        default: break;
        }
        return var->type;
    }
    bool found = false;
    const SType global = LookupGlobal(name, found);
    if (found) return global;
    const StringView text = m_vm.m_names.At(name);
    Builtin builtin = Builtin::Echo;
    if (FindBuiltin(text, builtin)) {
        SType type = SType::Of(SKind::Builtin);
        type.ref = static_cast<std::uint16_t>(builtin);
        return type;
    }
    NativeNamespace native = NativeNamespace::None;
    if (ParseNamespace(text, native)) return SType::Of(SKind::Namespace);
    if (name == m_vm.m_pipeline_name) return SType::Of(SKind::Unknown);
    // Champ de `this`, sans prefixe.
    if (Var* self = FindVar(m_vm.m_names.Find("this"))) {
        bool field = false;
        const SType type = FieldType(self->type, name, field);
        if (field) return type;
    }
    ReportName(node, m_mode == SemaMode::Strict, "variable inconnue : ", name, "");
    m_typable = false;
    return SType::Of(SKind::Unknown);
}

void Sema::WriteName(NameId name, SType type, NodeId node, bool is_let) {
    (void)is_let;
    NoteAssigned(name);
    Var* var = FindVar(name);
    if (var == nullptr) {
        // Champ implicite de `this` ?
        if (Var* self = FindVar(m_vm.m_names.Find("this"))) {
            bool field = false;
            const SType field_type = FieldType(self->type, name, field);
            if (field) {
                if (!Assignable(field_type, type)) {
                    aura::kernel::lib::BasicText<64> expected;
                    aura::kernel::lib::BasicText<64> actual;
                    DescribeType(field_type, expected);
                    DescribeType(type, actual);
                    aura::kernel::lib::BasicText<160> message;
                    message.Append(m_vm.m_names.At(name));
                    message.Append(" : ");
                    message.Append(expected.View());
                    message.Append(" attendu, ");
                    message.Append(actual.View());
                    message.Append(" obtenu");
                    Report(node, true, message.CStr());
                }
                return;
            }
        }
        bool found = false;
        (void)LookupGlobal(name, found);
        if (found) return;
        // Affectation d'un nom jamais declare : la variable est creee.
        ReportName(node, m_mode == SemaMode::Strict, "", name, " n'est pas declaree : utilisez let");
        var = Declare(name, type, node, m_depth <= 1 ? Storage::Global : Storage::Local);
        if (var == nullptr) return;
        var->reads = 1;
        if (!type.Known() && type.kind != SKind::Dependent) NotTypable(node, name, "valeur dynamique");
        return;
    }
    if (var->is_const) {
        ReportName(node, true, "affectation de la constante ", name, "");
        return;
    }
    if (var->writes < 0xFFFF) ++var->writes;
    if (var->annotated || var->type.Known()) {
        const SType adopted = type;
        if (var->type.kind == SKind::Nil && !var->annotated) {
            // `let x = nil` puis `x = valeur` : le type vient de la valeur.
            if (adopted.kind != SKind::Nil) var->type = adopted;
        } else if (!Assignable(var->type, adopted)) {
            aura::kernel::lib::BasicText<64> expected;
            aura::kernel::lib::BasicText<64> actual;
            DescribeType(var->type, expected);
            DescribeType(adopted, actual);
            aura::kernel::lib::BasicText<160> message;
            message.Append(m_vm.m_names.At(name));
            message.Append(var->annotated ? " : " : " change de type : ");
            message.Append(expected.View());
            message.Append(var->annotated ? " attendu, " : " puis ");
            message.Append(actual.View());
            message.Append(var->annotated ? " obtenu" : "");
            if (var->annotated) {
                Report(node, true, message.CStr());
            } else {
                Strict(node, message.CStr());
                m_typable = false;
            }
        }
    } else if (var->type.kind == SKind::Unknown && type.Known()) {
        var->type = type;
    }
    var->init = Init::Assigned;
    var->life = Life::Live;
    var->life_line = 0;
}

void Sema::SaveState(State& state) const {
    state.count = m_scope->count;
    state.reachable = m_scope_reachable;
    for (std::uint8_t index = 0; index < m_scope->count; ++index) {
        state.init[index] = m_scope->vars[index].init;
        state.life[index] = m_scope->vars[index].life;
        state.life_line[index] = m_scope->vars[index].life_line;
    }
}

void Sema::RestoreState(const State& state) {
    for (std::uint8_t index = 0; index < m_scope->count; ++index) {
        if (index < state.count) {
            m_scope->vars[index].init = state.init[index];
            m_scope->vars[index].life = state.life[index];
            m_scope->vars[index].life_line = state.life_line[index];
        } else {
            // Declaree apres l'etat sauve : pas encore liee a ce point.
            m_scope->vars[index].init = Init::Unassigned;
        }
    }
    m_scope_reachable = state.reachable;
}

void Sema::MergeState(State& into, const State& other) const {
    if (!other.reachable) return;
    if (!into.reachable) {
        into = other;
        return;
    }
    const std::uint8_t count = into.count > other.count ? into.count : other.count;
    for (std::uint8_t index = 0; index < count; ++index) {
        const bool left = index < into.count;
        const bool right = index < other.count;
        const Init a = left ? into.init[index] : Init::Unassigned;
        const Init b = right ? other.init[index] : Init::Unassigned;
        into.init[index] = a == b ? a : Init::Maybe;
        const Life x = left ? into.life[index] : Life::Live;
        const Life y = right ? other.life[index] : Life::Live;
        if (x != y) {
            const bool dropped = x == Life::Dropped || y == Life::Dropped || x == Life::MaybeDropped ||
                                 y == Life::MaybeDropped;
            into.life[index] = dropped ? Life::MaybeDropped : Life::MaybeMoved;
            if (into.life_line[index] == 0 && right) into.life_line[index] = other.life_line[index];
        } else if (!left) {
            into.life[index] = y;
            into.life_line[index] = other.life_line[index];
        }
    }
    into.count = count;
}

void Sema::CheckUnused(Scope& scope) {
    if (scope.namespace_body) return;
    const NameId self_name = m_vm.m_names.Find("this");
    const NameId super_name = m_vm.m_names.Find("super");
    for (std::uint8_t index = 0; index < scope.count; ++index) {
        const Var& var = scope.vars[index];
        if (var.storage == Storage::Global || var.name == self_name || var.name == super_name) continue;
        if (StartsWithUnderscore(m_vm.m_names.At(var.name))) continue;
        aura::kernel::lib::BasicText<160> message;
        if (var.reads == 0) {
            message.Append(var.storage == Storage::Param ? "parametre " : "variable locale ");
            message.Append(m_vm.m_names.At(var.name));
            message.Append(" inutilise");
            message.Append(var.storage == Storage::Param ? "" : "e");
            message.Append(" (prefixez-la de _ si c'est voulu)");
            // Signale a la ligne de sa declaration.
            if (m_nesting == 0) {
                const std::size_t before = m_diagnostic_count;
                Lint(INVALID_NODE, message.CStr());
                if (m_diagnostic_count > before) m_diagnostics[m_diagnostic_count - 1].line = var.line;
            }
        } else if (var.is_var && var.writes == 0) {
            message.Append(m_vm.m_names.At(var.name));
            message.Append(" est declaree var mais n'est jamais modifiee : utilisez let ou const");
            const std::size_t before = m_diagnostic_count;
            Lint(INVALID_NODE, message.CStr());
            if (m_diagnostic_count > before) m_diagnostics[m_diagnostic_count - 1].line = var.line;
        }
        if (var.type.kind == SKind::Nil && !var.annotated && var.storage != Storage::Param) {
            NotTypable(INVALID_NODE, var.name, "ne recoit que nil");
        }
    }
}

void Sema::SetType(NodeId node, SType type) {
    if (m_scope == nullptr || node == INVALID_NODE) return;
    SemaInstance& instance = *m_instances[m_scope->instance];
    if (node < instance.first || node >= instance.end) return;
    instance.types[static_cast<std::size_t>(node - instance.first)] = type;
}

// ============================================================================
// CONSTANTES
// ============================================================================

bool Sema::FoldInt(NodeId node, std::int64_t& value) {
    if (node == INVALID_NODE) return false;
    const Node& expression = m_vm.m_nodes.At(node);
    if (expression.kind == NodeKind::IntLiteral) {
        if (expression.count == 1) return false;  // au-dela d'int64
        value = expression.number;
        return true;
    }
    if (expression.kind == NodeKind::Unary && static_cast<TokenType>(expression.c) == TokenType::Minus) {
        std::int64_t operand = 0;
        if (!FoldInt(expression.a, operand)) return false;
        if (__builtin_sub_overflow(std::int64_t{0}, operand, &value)) {
            Report(node, true, "depassement d'entier (int64) dans une constante");
            return false;
        }
        return true;
    }
    if (expression.kind != NodeKind::Binary) return false;
    std::int64_t left = 0;
    std::int64_t right = 0;
    if (!FoldInt(expression.a, left) || !FoldInt(expression.b, right)) return false;
    bool overflow = false;
    switch (static_cast<TokenType>(expression.c)) {
    case TokenType::Plus: overflow = __builtin_add_overflow(left, right, &value); break;
    case TokenType::Minus: overflow = __builtin_sub_overflow(left, right, &value); break;
    case TokenType::Star: overflow = __builtin_mul_overflow(left, right, &value); break;
    case TokenType::Slash:
    case TokenType::Percent:
        if (right == 0) return false;  // signale par Binary
        if (left == INT64_MIN && right == -1) {
            overflow = true;
            break;
        }
        value = static_cast<TokenType>(expression.c) == TokenType::Slash ? left / right : left % right;
        break;
    default: return false;
    }
    if (overflow) {
        Report(node, true, "depassement d'entier (int64) dans une constante");
        return false;
    }
    return true;
}

// ============================================================================
// CLASSES, CHAMPS, METHODES
// ============================================================================

namespace {

    /// Type evident d'un initialiseur de champ (litteral, `new`, `own`).
    SType InitializerType(const NodeArena& nodes, NodeId node, const Sema& sema,
                          bool (Sema::*find_class)(NameId, std::uint16_t&) const) {
        if (node == INVALID_NODE) return SType::Of(SKind::Nil);
        const Node& value = nodes.At(node);
        switch (value.kind) {
        case NodeKind::IntLiteral: return SType::Of(value.count == 1 ? SKind::Unknown : SKind::Int64);
        case NodeKind::FloatLiteral: return SType::Of(SKind::Float64);
        case NodeKind::BoolLiteral: return SType::Of(SKind::Bool);
        case NodeKind::TextLiteral: return SType::Of(SKind::Text);
        case NodeKind::NilLiteral: return SType::Of(SKind::Nil);
        case NodeKind::ListLiteral: return ListOf(SKind::Unknown);
        case NodeKind::TableLiteral: return SType::Of(SKind::Table);
        case NodeKind::NewClass: {
            SType type = SType::Of(SKind::Object);
            std::uint16_t klass = SType::NONE;
            if ((sema.*find_class)(value.name, klass)) type.klass = klass;
            return type;
        }
        case NodeKind::PointerNew:
            return PointerType(static_cast<std::uint8_t>(value.c + 1),
                               InitializerType(nodes, value.a, sema, find_class));
        default: return SType::Of(SKind::Unknown);
        }
    }

} /* namespace */

SType Sema::FieldType(SType object, NameId field, bool& found) {
    found = false;
    if (object.kind == SKind::Pointer) {
        const std::uint16_t klass = object.klass;
        const std::uint16_t arguments = object.ref;
        object = SType::Of(object.elem);
        object.klass = klass;
        object.ref = arguments;
    }
    if (object.kind != SKind::Object || object.klass == SType::NONE) return SType::Of(SKind::Unknown);
    std::uint16_t klass = object.klass;
    for (int guard = 0; guard < 16 && klass != SType::NONE; ++guard) {
        NameId parent = INVALID_NAME;
        if ((klass & LOCAL_CLASS) != 0) {
            const NodeId node = LocalClass(klass);
            if (node == INVALID_NODE) return SType::Of(SKind::Unknown);
            const Node& declaration = m_vm.m_nodes.At(node);
            for (NodeId member = declaration.a; member != INVALID_NODE; member = m_vm.m_nodes.At(member).next) {
                const Node& item = m_vm.m_nodes.At(member);
                if (item.kind != NodeKind::Let || item.number != 0 || item.name != field) continue;
                found = true;
                if (item.b == INVALID_NODE) {
                    return InitializerType(m_vm.m_nodes, item.a, *this, &Sema::FindLocalClass);
                }
                // Annotation : les parametres de la classe prennent les
                // arguments du type objet (`Box<int>` : T = int).
                Scope probe;
                Scope* saved = m_scope;
                probe.class_type_params = declaration.c;
                if (object.ref != SType::NONE && object.ref < m_type_arg_count) {
                    const TypeArgs& arguments = m_type_args[object.ref];
                    for (std::uint8_t index = 0; index < arguments.count && index < 4; ++index) {
                        probe.type_bindings[4 + index] = arguments.types[index];
                    }
                }
                m_scope = &probe;
                const SType type = TypeFromAnnotation(item.b, false);
                m_scope = saved;
                return type;
            }
            parent = declaration.d;
            std::uint16_t next = SType::NONE;
            if (parent == INVALID_NAME) break;
            if (!FindLocalClass(parent, next)) {
                for (std::uint16_t index = 0; index < m_vm.m_class_count; ++index) {
                    if (m_vm.m_classes[index].used && m_vm.m_classes[index].name == parent) next = index;
                }
            }
            klass = next;
        } else if (klass < m_vm.m_class_count) {
            const Interpreter::ClassDefinition& definition = m_vm.m_classes[klass];
            for (std::uint8_t index = 0; index < definition.field_count; ++index) {
                if (definition.fields[index].name != field) continue;
                found = true;
                if (definition.fields[index].type != INVALID_NODE && m_vm.m_nodes.Valid(definition.fields[index].type)) {
                    Scope probe;
                    Scope* saved = m_scope;
                    probe.class_type_params = definition.type_params;
                    m_scope = &probe;
                    const SType type = TypeFromAnnotation(definition.fields[index].type, false);
                    m_scope = saved;
                    return type.kind == SKind::Dependent ? SType::Of(SKind::Unknown) : type;
                }
                return InitializerType(m_vm.m_nodes, definition.fields[index].initializer, *this,
                                       &Sema::FindLocalClass);
            }
            klass = definition.parent < 0 ? SType::NONE : static_cast<std::uint16_t>(definition.parent);
        } else {
            break;
        }
    }
    return SType::Of(SKind::Unknown);
}

NodeId Sema::FindMethodNode(SType object, NameId method, NodeId& owner_class) {
    owner_class = INVALID_NODE;
    if (object.kind == SKind::Pointer) {
        const std::uint16_t klass = object.klass;
        object = SType::Of(object.elem);
        object.klass = klass;
    }
    if (object.kind != SKind::Object || object.klass == SType::NONE) return INVALID_NODE;
    std::uint16_t klass = object.klass;
    for (int guard = 0; guard < 16 && klass != SType::NONE; ++guard) {
        if ((klass & LOCAL_CLASS) != 0) {
            const NodeId node = LocalClass(klass);
            if (node == INVALID_NODE) return INVALID_NODE;
            const Node& declaration = m_vm.m_nodes.At(node);
            for (NodeId member = declaration.a; member != INVALID_NODE; member = m_vm.m_nodes.At(member).next) {
                const Node& item = m_vm.m_nodes.At(member);
                if (item.kind == NodeKind::FunctionDecl && item.number == 0 && item.name == method) {
                    owner_class = node;
                    return member;
                }
            }
            std::uint16_t next = SType::NONE;
            if (declaration.d == INVALID_NAME) break;
            if (!FindLocalClass(declaration.d, next)) {
                for (std::uint16_t index = 0; index < m_vm.m_class_count; ++index) {
                    if (m_vm.m_classes[index].used && m_vm.m_classes[index].name == declaration.d) next = index;
                }
            }
            klass = next;
        } else if (klass < m_vm.m_class_count) {
            const Interpreter::ClassDefinition& definition = m_vm.m_classes[klass];
            for (std::uint8_t index = 0; index < definition.method_count; ++index) {
                if (definition.methods[index].name != method) continue;
                const NodeId node = m_vm.m_functions[definition.methods[index].function].declaration;
                return m_vm.m_nodes.Valid(node) ? node : INVALID_NODE;
            }
            klass = definition.parent < 0 ? SType::NONE : static_cast<std::uint16_t>(definition.parent);
        } else {
            break;
        }
    }
    return INVALID_NODE;
}

// ============================================================================
// FONCTIONS NATIVES ET METHODES
// ============================================================================

SType Sema::BuiltinResult(std::uint8_t builtin, const SType* arguments, std::size_t count) {
    switch (static_cast<Builtin>(builtin)) {
    case Builtin::Echo:
    case Builtin::Help:
    case Builtin::Assert: return SType::Of(SKind::Nil);
    case Builtin::Count:
    case Builtin::Length:
    case Builtin::Int:
    case Builtin::Refs: return SType::Of(SKind::Int64);
    case Builtin::Str:
    case Builtin::Type:
    case Builtin::Join:
    case Builtin::Format:
    case Builtin::Engine: return SType::Of(SKind::Text);
    case Builtin::Range: return ListOf(SKind::Int64);
    case Builtin::Keys: return ListOf(SKind::Text);
    case Builtin::Values: return ListOf(SKind::Unknown);
    case Builtin::Has:
    case Builtin::Alive: return SType::Of(SKind::Bool);
    case Builtin::Lock:
        if (count != 0 && arguments[0].kind == SKind::Pointer) {
            SType type = arguments[0];
            type.pointer = static_cast<std::uint8_t>(PointerKind::Share) + 1;
            return type;
        }
        return SType::Of(SKind::Unknown);
    default: {
        ValueKind cast = ValueKind::Nil;
        if (CastTarget(static_cast<Builtin>(builtin), cast)) return SType::Of(FromValueKind(cast));
        return SType::Of(SKind::Unknown);
    }
    }
}

SType Sema::MethodResult(SType object, NameId method, const SType* arguments, std::size_t count) {
    (void)arguments;
    (void)count;
    const StringView name = m_vm.m_names.At(method);
    const auto is = [&name](const char* candidate) { return name == StringView{candidate}; };
    if (object.kind == SKind::Text) {
        if (is("length") || is("size") || is("count")) return SType::Of(SKind::Int64);
        if (is("contains") || is("has")) return SType::Of(SKind::Bool);
        if (is("split")) return ListOf(SKind::Text);
        if (is("upper") || is("lower") || is("trim") || is("sub") || is("substring") || is("str") ||
            is("to_string") || is("at") || is("first") || is("last")) {
            return SType::Of(SKind::Text);
        }
    }
    if (object.kind == SKind::List) {
        if (is("length") || is("size") || is("count")) return SType::Of(SKind::Int64);
        if (is("contains") || is("has")) return SType::Of(SKind::Bool);
        if (is("join") || is("str") || is("to_string")) return SType::Of(SKind::Text);
        if (is("push") || is("add")) return object;
        if (is("first") || is("last") || is("get") || is("at")) return SType::Of(object.elem);
    }
    return SType::Of(SKind::Unknown);
}

// ============================================================================
// INSTANCES
// ============================================================================

std::size_t Sema::FindInstance(NodeId function, const SType* arguments, std::size_t count) const {
    for (std::size_t index = 0; index < m_instance_count; ++index) {
        const SemaInstance& instance = *m_instances[index];
        if (instance.function != function || instance.argument_count != count) continue;
        bool same = true;
        for (std::size_t argument = 0; argument < count && same; ++argument) {
            same = SameType(instance.arguments[argument], arguments[argument]);
        }
        if (same) return index;
    }
    return NONE_INDEX;
}

std::size_t Sema::CallTarget(std::size_t caller, NodeId call) const {
    for (std::size_t index = 0; index < m_links.GetSize(); ++index) {
        if (m_links[index].caller == caller && m_links[index].call == call) return m_links[index].callee;
    }
    return NONE_INDEX;
}

SType Sema::TypeOf(std::size_t index, NodeId node) const {
    if (index >= m_instance_count) return SType::Of(SKind::Unknown);
    const SemaInstance& instance = *m_instances[index];
    if (node < instance.first || node >= instance.end) return SType::Of(SKind::Unknown);
    return instance.types[static_cast<std::size_t>(node - instance.first)];
}

bool Sema::DeduceTypeParam(Scope& scope, NodeId type_node, SType actual, NodeId call) {
    if (type_node == INVALID_NODE) return true;
    const Node& type = m_vm.m_nodes.At(type_node);
    // `own T` : T est la cible du pointeur.
    if (type.c != 0 && type.c != INVALID_NODE) {
        if (actual.kind != SKind::Pointer) return true;
        SType target = SType::Of(actual.elem);
        target.klass = actual.klass;
        actual = target;
    }
    for (int list = 0; list < 2; ++list) {
        const NodeId first = list == 0 ? scope.type_params : scope.class_type_params;
        std::size_t position = 0;
        for (NodeId current = first; current != INVALID_NODE; current = m_vm.m_nodes.At(current).next, ++position) {
            const Node& parameter = m_vm.m_nodes.At(current);
            if (parameter.name != type.name) continue;
            const std::size_t slot = list == 0 ? position : 4 + position;
            if (slot >= 8) return true;
            SType& bound = scope.type_bindings[slot];
            if (bound.kind == SKind::Unknown) {
                bound = actual;
            } else if (actual.Known() && bound.Known() && !SameType(bound, actual) &&
                       !(bound.kind == actual.kind && actual.kind != SKind::Object)) {
                aura::kernel::lib::BasicText<64> first_type;
                aura::kernel::lib::BasicText<64> second_type;
                DescribeType(bound, first_type);
                DescribeType(actual, second_type);
                aura::kernel::lib::BasicText<160> message;
                message.Append("template : ");
                message.Append(m_vm.m_names.At(parameter.name));
                message.Append(" deduit a la fois ");
                message.Append(first_type.View());
                message.Append(" et ");
                message.Append(second_type.View());
                Report(call, true, message.CStr());
                return false;
            }
            if (!SatisfiesConcept(parameter.d, actual, scope)) {
                aura::kernel::lib::BasicText<64> actual_type;
                DescribeType(actual, actual_type);
                aura::kernel::lib::BasicText<160> message;
                message.Append("template : ");
                message.Append(m_vm.m_names.At(parameter.d));
                message.Append(" attendu pour ");
                message.Append(m_vm.m_names.At(parameter.name));
                message.Append(", ");
                message.Append(actual_type.View());
                message.Append(" obtenu");
                Report(call, true, message.CStr());
                return false;
            }
            return true;
        }
    }
    return true;
}

std::size_t Sema::Instantiate(NodeId function, const SType* arguments, std::size_t count, NodeId call,
                              SType self_type, NodeId self_class) {
    if (function == INVALID_NODE || !m_vm.m_nodes.Valid(function)) return NONE_INDEX;
    const Node& declaration = m_vm.m_nodes.At(function);

    // Parametres effectifs : annotation (template resolu) ou type deduit.
    Scope probe;
    probe.type_params = declaration.kind == NodeKind::FunctionDecl ? declaration.d : INVALID_NODE;
    probe.class_type_params = self_class != INVALID_NODE ? m_vm.m_nodes.At(self_class).c : INVALID_NODE;
    if (self_type.ref != SType::NONE && self_type.ref < m_type_arg_count && self_type.kind == SKind::Object) {
        const TypeArgs& class_arguments = m_type_args[self_type.ref];
        for (std::uint8_t index = 0; index < class_arguments.count && index < 4; ++index) {
            probe.type_bindings[4 + index] = class_arguments.types[index];
        }
    }
    SType effective[8]{};
    std::size_t position = 0;
    for (NodeId parameter = declaration.a; parameter != INVALID_NODE && position < 8;
         parameter = m_vm.m_nodes.At(parameter).next, ++position) {
        const SType actual = position < count ? arguments[position] : SType::Of(SKind::Nil);
        const NodeId type = m_vm.m_nodes.At(parameter).b;
        // Sans appel (instance generique), rien a deduire.
        if (call != INVALID_NODE && type != INVALID_NODE && !DeduceTypeParam(probe, type, actual, call)) {
            return NONE_INDEX;
        }
    }
    position = 0;
    Scope* saved = m_scope;
    m_scope = &probe;
    for (NodeId parameter = declaration.a; parameter != INVALID_NODE && position < 8;
         parameter = m_vm.m_nodes.At(parameter).next, ++position) {
        const SType actual = position < count ? arguments[position] : SType::Of(SKind::Nil);
        const NodeId type = m_vm.m_nodes.At(parameter).b;
        if (type == INVALID_NODE) {
            // Parametre non annote : parametre de template implicite.
            effective[position] = call == INVALID_NODE ? SType::Of(SKind::Dependent) : actual;
            continue;
        }
        effective[position] = TypeFromAnnotation(type, call == INVALID_NODE);
        if (call != INVALID_NODE && !Assignable(effective[position], actual)) {
            aura::kernel::lib::BasicText<64> expected;
            aura::kernel::lib::BasicText<64> got;
            DescribeType(effective[position], expected);
            DescribeType(actual, got);
            aura::kernel::lib::BasicText<160> message;
            message.Append(m_vm.m_names.At(m_vm.m_nodes.At(parameter).name));
            message.Append(" : ");
            message.Append(expected.View());
            message.Append(" attendu, ");
            message.Append(got.View());
            message.Append(" obtenu");
            m_scope = saved;
            Report(call, true, message.CStr());
            return NONE_INDEX;
        }
    }
    m_scope = saved;
    const std::size_t parameter_count = position;

    const std::size_t existing = FindInstance(function, effective, parameter_count);
    if (existing != NONE_INDEX) return existing;
    if (m_instance_count >= MAX_INSTANCES || m_depth >= 8) {
        m_typable = false;
        return NONE_INDEX;
    }
    auto* instance = new SemaInstance();
    if (instance == nullptr) return NONE_INDEX;
    instance->function = function;
    instance->first = SubtreeStart(m_vm.m_nodes, function);
    instance->end = static_cast<NodeId>(function + 1);
    instance->argument_count = static_cast<std::uint8_t>(parameter_count);
    for (int slot = 0; slot < 8; ++slot) instance->bindings[slot] = probe.type_bindings[slot];
    instance->generic = call == INVALID_NODE;
    for (std::size_t index = 0; index < parameter_count; ++index) instance->arguments[index] = effective[index];
    instance->types.Reserve(static_cast<std::size_t>(instance->end - instance->first));
    for (NodeId node = instance->first; node < instance->end; ++node) instance->types.PushBack(SType{});
    const std::size_t index = m_instance_count;
    m_instances[m_instance_count++] = instance;
    // Les liaisons deduites voyagent avec l'instance.
    m_pending_bindings = probe;
    AnalyzeInstance(index, self_type, self_class);
    return index;
}

void Sema::AnalyzeInstance(std::size_t index, SType self_type, NodeId self_class) {
    SemaInstance& instance = *m_instances[index];
    const Node& declaration = m_vm.m_nodes.At(instance.function);
    auto* scope = new Scope();
    if (scope == nullptr) return;
    *scope = Scope{};
    scope->instance = index;
    scope->function = instance.function;
    scope->type_params = m_pending_bindings.type_params;
    scope->class_type_params = m_pending_bindings.class_type_params;
    for (int slot = 0; slot < 8; ++slot) scope->type_bindings[slot] = m_pending_bindings.type_bindings[slot];
    scope->self_class = self_class;
    instance.analyzing = true;

    Scope* saved_scope = m_scope;
    LoopInfo* saved_loop = m_loop;
    const bool saved_reachable = m_scope_reachable;
    const std::uint16_t saved_nesting = m_nesting;
    // Fonction d'un autre texte (commande precedente) : ses defauts de style
    // ont deja ete signales a sa definition, seules les erreurs de cette
    // instanciation comptent.
    const bool foreign = instance.function < m_first || instance.function >= m_end;
    const bool saved_lint = m_lint;
    m_lint = !foreign;
    m_scopes[m_depth++] = scope;
    m_scope = scope;
    m_loop = nullptr;
    m_scope_reachable = true;
    m_nesting = 0;

    if (self_type.kind == SKind::Object) {
        if (Var* self = Declare(m_vm.m_names.Intern("this"), self_type, instance.function, Storage::Param)) {
            self->reads = 1;
        }
        SType super_type = SType::Of(SKind::Super);
        if (Var* super = Declare(m_vm.m_names.Intern("super"), super_type, instance.function, Storage::Param)) {
            super->reads = 1;
        }
    }
    std::size_t position = 0;
    for (NodeId parameter = declaration.a; parameter != INVALID_NODE;
         parameter = m_vm.m_nodes.At(parameter).next, ++position) {
        const Node& definition = m_vm.m_nodes.At(parameter);
        const SType type = position < instance.argument_count ? instance.arguments[position]
                                                               : SType::Of(SKind::Unknown);
        SetType(parameter, type);
        if (Var* var = Declare(definition.name, type, parameter, Storage::Param)) {
            var->annotated = definition.b != INVALID_NODE;
        }
    }
    if (declaration.c != INVALID_NODE) {
        scope->declared_return = TypeFromAnnotation(declaration.c, true);
        scope->has_declared_return = true;
        // Visible des appels recursifs pendant l'analyse du corps.
        instance.result = scope->declared_return;
    }
    scope->inferred_return = SType::Of(SKind::Void);

    Statements(declaration.b);

    if (m_scope_reachable) {
        // Fin de corps atteinte : retour implicite de nil.
        bool conflict = false;
        scope->inferred_return = Merge(scope->inferred_return, SType::Of(SKind::Nil), conflict);
        if (scope->has_declared_return && scope->declared_return.Known() &&
            !Assignable(scope->declared_return, SType::Of(SKind::Nil))) {
            Strict(instance.function, "la fonction peut se terminer sans return");
        }
    }
    if (scope->return_conflict) {
        Strict(instance.function, "types de retour incompatibles entre les return");
        m_typable = false;
    }
    instance.result = scope->has_declared_return ? scope->declared_return : scope->inferred_return;
    if (instance.result.kind == SKind::Void) instance.result = SType::Of(SKind::Nil);
    if (m_lint && MarkLinted(instance.function)) CheckUnused(*scope);

    m_lint = saved_lint;
    --m_depth;
    delete scope;
    m_scope = saved_scope;
    m_loop = saved_loop;
    m_scope_reachable = saved_reachable;
    m_nesting = saved_nesting;
    instance.analyzing = false;
}


// ============================================================================
// PROGRAMME ET INSTRUCTIONS
// ============================================================================

bool Sema::Analyze(NodeId program, NodeId first, NodeId end) {
    m_program = program;
    m_first = first;
    m_end = end;
    // Classes du texte connues d'emblee : une fonction declaree plus haut
    // peut les instancier.
    for (NodeId current = program; current != INVALID_NODE && m_vm.m_nodes.Valid(current);
         current = m_vm.m_nodes.At(current).next) {
        if (m_vm.m_nodes.At(current).kind == NodeKind::ClassDecl && m_class_count < 16) {
            m_classes[m_class_count++] = current;
        }
    }
    auto* instance = new SemaInstance();
    auto* scope = new Scope();
    if (instance == nullptr || scope == nullptr || end < first) {
        delete instance;
        delete scope;
        m_typable = false;
        return true;
    }
    instance->first = first;
    instance->end = end;
    instance->types.Reserve(static_cast<std::size_t>(end - first));
    for (NodeId node = first; node < end; ++node) instance->types.PushBack(SType{});
    m_instances[m_instance_count++] = instance;
    scope->instance = 0;
    m_scopes[m_depth++] = scope;
    m_scope = scope;

    Statements(program);
    AnalyzeRemaining();

    --m_depth;
    delete scope;
    m_scope = nullptr;
    return m_errors == 0;
}

void Sema::AnalyzeRemaining() {
    const auto analyzed = [this](NodeId function) {
        for (std::size_t index = 0; index < m_instance_count; ++index) {
            if (m_instances[index]->function == function) return true;
        }
        return false;
    };
    // Methodes des classes du texte, puis fonctions jamais appelees : une
    // instance generique (parametres non annotes : types dependants).
    NodeId methods[64]{};
    std::size_t method_count = 0;
    for (std::uint8_t index = 0; index < m_class_count; ++index) {
        const NodeId klass = m_classes[index];
        SType self = SType::Of(SKind::Object);
        self.klass = static_cast<std::uint16_t>(index | LOCAL_CLASS);
        for (NodeId member = m_vm.m_nodes.At(klass).a; member != INVALID_NODE; member = m_vm.m_nodes.At(member).next) {
            const Node& item = m_vm.m_nodes.At(member);
            if (item.kind != NodeKind::FunctionDecl) continue;
            if (method_count < 64) methods[method_count++] = member;
            if (analyzed(member)) continue;
            const bool is_static = item.number != 0;
            (void)Instantiate(member, nullptr, 0, INVALID_NODE, is_static ? SType{} : self,
                              is_static ? INVALID_NODE : klass);
        }
    }
    for (NodeId node = m_first; node < m_end; ++node) {
        const NodeKind kind = m_vm.m_nodes.At(node).kind;
        if (kind != NodeKind::FunctionDecl && kind != NodeKind::Lambda) continue;
        bool method = false;
        for (std::size_t index = 0; index < method_count && !method; ++index) method = methods[index] == node;
        if (method || analyzed(node)) continue;
        (void)Instantiate(node, nullptr, 0, INVALID_NODE, SType{}, INVALID_NODE);
    }
}

void Sema::Statements(NodeId first) {
    bool silenced = false;
    for (NodeId current = first; current != INVALID_NODE && m_vm.m_nodes.Valid(current);
         current = m_vm.m_nodes.At(current).next) {
        if (!m_scope_reachable && !silenced) {
            const NodeKind kind = m_vm.m_nodes.At(current).kind;
            if (kind != NodeKind::FunctionDecl && kind != NodeKind::ClassDecl) {
                Lint(current, "code inaccessible");
                ++m_nesting;
                silenced = true;
            }
        }
        Statement(current);
    }
    if (silenced) --m_nesting;
}

void Sema::Statement(NodeId node) {
    const Node& statement = m_vm.m_nodes.At(node);
    const Storage storage = m_depth <= 1 || m_namespace_body ? Storage::Global : Storage::Local;
    switch (statement.kind) {
    case NodeKind::Expression: {
        const SType type = Expression(statement.a);
        SetType(node, type);
        if (type.IsOwning() && m_vm.m_nodes.Valid(statement.a) &&
            m_vm.m_nodes.At(statement.a).kind == NodeKind::PointerNew) {
            Lint(node, "pointeur possedant ignore : l'objet est detruit aussitot");
        }
        return;
    }
    case NodeKind::Let: Let(node); return;
    case NodeKind::If: {
        (void)Expression(statement.a);
        State before;
        SaveState(before);
        Statements(statement.b);
        State then;
        SaveState(then);
        RestoreState(before);
        if (statement.c != INVALID_NODE) Statements(statement.c);
        State other;
        SaveState(other);
        MergeState(then, other);
        RestoreState(then);
        return;
    }
    case NodeKind::While:
    case NodeKind::DoWhile: Loop(node); return;
    case NodeKind::ForIn: ForIn(node); return;
    case NodeKind::Switch: Switch(node); return;
    case NodeKind::Break:
        if (m_loop != nullptr) {
            m_loop->exits = true;
            State here;
            SaveState(here);
            if (m_loop->has_break) {
                MergeState(m_loop->breaks, here);
            } else {
                m_loop->breaks = here;
                m_loop->has_break = true;
            }
        }
        m_scope_reachable = false;
        return;
    case NodeKind::Continue: m_scope_reachable = false; return;
    case NodeKind::Return: Return(node); return;
    case NodeKind::Drop: Drop(node); return;
    case NodeKind::Block: Statements(statement.a); return;
    case NodeKind::NamespaceDecl: {
        const bool saved = m_namespace_body;
        m_namespace_body = true;
        m_scope->namespace_body = true;
        Statements(statement.a);
        m_namespace_body = saved;
        if (Var* var = Declare(statement.name, SType::Of(SKind::Table), node, Storage::Global)) var->reads = 1;
        return;
    }
    case NodeKind::EnumDecl: {
        for (NodeId item = statement.a; item != INVALID_NODE; item = m_vm.m_nodes.At(item).next) {
            const NodeId value = m_vm.m_nodes.At(item).a;
            if (value == INVALID_NODE) continue;
            const SType type = Expression(value);
            if (type.Known() && type.kind != SKind::Int64) Report(value, true, "valeur d'enum entiere attendue");
        }
        SType type = SType::Of(SKind::Enum);
        type.ref = node;
        if (Var* var = Declare(statement.name, type, node, storage)) var->reads = 1;
        return;
    }
    case NodeKind::FunctionDecl: {
        SType type = SType::Of(SKind::Fn);
        type.ref = node;
        if (Var* var = Declare(statement.name, type, node, storage)) var->reads = 1;
        return;
    }
    case NodeKind::ClassDecl: ClassDeclaration(node); return;
    case NodeKind::Case: return;
    default: (void)Expression(node); return;
    }
}

void Sema::Let(NodeId node) {
    const Node& let = m_vm.m_nodes.At(node);
    const bool annotated = let.b != INVALID_NODE;
    const SType declared = annotated ? TypeFromAnnotation(let.b, true) : SType::Of(SKind::Unknown);
    const bool uninitialized = let.a != INVALID_NODE && m_vm.m_nodes.At(let.a).kind == NodeKind::NilLiteral &&
                               m_vm.m_nodes.At(let.a).number == UNINITIALIZED;
    SType value = SType::Of(SKind::Nil);
    if (!uninitialized && let.a != INVALID_NODE) value = Expression(let.a);
    if (annotated && !uninitialized) {
        if (!Assignable(declared, value)) {
            aura::kernel::lib::BasicText<64> expected;
            aura::kernel::lib::BasicText<64> actual;
            DescribeType(declared, expected);
            DescribeType(value, actual);
            aura::kernel::lib::BasicText<160> message;
            message.Append(m_vm.m_names.At(let.name));
            message.Append(" : ");
            message.Append(expected.View());
            message.Append(" attendu, ");
            message.Append(actual.View());
            message.Append(" obtenu");
            if (IsNumberS(declared.kind) && IsNumberS(value.kind)) {
                message.Append(IsIntegerS(declared.kind) && IsFloatS(value.kind) ? " (decimal vers entier : ecrivez "
                                                                                  : " (conversion avec perte : ecrivez ");
                message.Append(expected.View());
                message.Append("(x))");
            }
            Report(node, true, message.CStr());
        } else if (IsIntegerS(declared.kind)) {
            std::int64_t constant = 0;
            WideInteger wide;
            if (FoldInt(let.a, constant)) {
                wide.negative = constant < 0;
                wide.magnitude = constant < 0 ? ~static_cast<std::uint64_t>(constant) + 1u
                                              : static_cast<std::uint64_t>(constant);
                if (!Fits(ToValueKind(declared.kind), wide)) {
                    aura::kernel::lib::BasicText<160> message;
                    message.AppendSigned(constant);
                    message.Append(" ne tient pas dans ");
                    message.Append(NumberKindName(ToValueKind(declared.kind)));
                    Report(node, true, message.CStr());
                }
            }
        }
    }
    const SType stored = annotated ? declared : Adopt(let.a, value);
    const std::uint8_t borrowed = stored.kind == SKind::Pointer && !stored.IsOwning() ? BorrowSource(let.a) : 0xFF;
    const Storage storage = m_depth <= 1 || m_namespace_body ? Storage::Global : Storage::Local;
    NoteAssigned(let.name);
    Var* var = Declare(let.name, stored, node, storage);
    if (var == nullptr) return;
    var->annotated = annotated;
    var->is_var = let.d == 1;
    var->is_const = let.c == 1;
    var->init = uninitialized ? Init::Unassigned : Init::Assigned;
    var->borrow_of = borrowed;
    SetType(node, stored);
    if (!annotated && !uninitialized && !stored.Known() && stored.kind != SKind::Dependent) {
        NotTypable(node, let.name, "valeur dynamique");
    }
}

SType Sema::Adopt(NodeId value, SType type) const {
    // Copie d'un proprietaire unique : un emprunt (comme l'execution).
    if (type.kind != SKind::Pointer || type.pointer != static_cast<std::uint8_t>(PointerKind::Own) + 1 ||
        value == INVALID_NODE) {
        return type;
    }
    const NodeKind kind = m_vm.m_nodes.At(value).kind;
    if (kind == NodeKind::Variable || kind == NodeKind::Member || kind == NodeKind::Index ||
        kind == NodeKind::Deref) {
        SType borrowed = type;
        borrowed.pointer = static_cast<std::uint8_t>(PointerKind::Ref) + 1;
        return borrowed;
    }
    return type;
}

std::uint8_t Sema::BorrowSource(NodeId value) {
    if (value == INVALID_NODE || m_scope == nullptr) return 0xFF;
    const Node& expression = m_vm.m_nodes.At(value);
    if (expression.kind == NodeKind::PointerRef) return BorrowSource(expression.a);
    if (expression.kind != NodeKind::Variable) return 0xFF;
    for (std::uint8_t index = m_scope->count; index != 0; --index) {
        const Var& var = m_scope->vars[index - 1];
        if (var.name != expression.name) continue;
        if (var.storage == Storage::Global) return 0xFF;
        if (var.type.IsOwning()) return static_cast<std::uint8_t>(index - 1);
        return var.borrow_of;
    }
    return 0xFF;
}

Sema::Scope* Sema::FunctionScope() { return m_scope; }

void Sema::ForIn(NodeId node) {
    const Node& loop = m_vm.m_nodes.At(node);
    const SType iterable = Expression(loop.a);
    SType item = SType::Of(SKind::Unknown);
    if (iterable.kind == SKind::List) {
        item = SType::Of(iterable.elem);
    } else if (iterable.kind == SKind::Text) {
        item = SType::Of(SKind::Text);
    } else if (iterable.Known() && iterable.kind != SKind::Nil) {
        aura::kernel::lib::BasicText<64> actual;
        DescribeType(iterable, actual);
        aura::kernel::lib::BasicText<160> message;
        message.Append("for attend une liste ou un texte, ");
        message.Append(actual.View());
        message.Append(" obtenu");
        Report(loop.a, true, message.CStr());
    }
    const Storage storage = m_depth <= 1 || m_namespace_body ? Storage::Global : Storage::Local;
    if (Var* var = Declare(loop.name, item, node, storage)) {
        var->writes = 1;
        if (!item.Known()) m_typable = false;
    }
    SetType(node, item);
    Loop(node);
}

void Sema::Loop(NodeId node) {
    const Node& loop = m_vm.m_nodes.At(node);
    const bool is_while = loop.kind == NodeKind::While;
    const bool is_do = loop.kind == NodeKind::DoWhile;
    const NodeId condition = is_while ? loop.a : (is_do ? loop.b : INVALID_NODE);
    const NodeId body = is_do ? loop.a : loop.b;

    LoopInfo* info = new LoopInfo();
    if (info == nullptr) return;
    info->parent = m_loop;
    m_loop = info;
    ++m_scope->loop_depth;

    State before;
    SaveState(before);

    // Passe 1, muette : etat en fin d'iteration.
    ++m_nesting;
    if (is_while) (void)Expression(condition);
    Statements(body);
    if (is_do) (void)Expression(condition);
    --m_nesting;
    State end;
    SaveState(end);

    // Arc de retour : l'iteration suivante voit les `move` et `drop` de la
    // precedente (comme Rust : « value moved in previous iteration »).
    State entry = before;
    MergeState(entry, end);
    if (end.reachable) {
        for (std::uint8_t index = 0; index < before.count && index < end.count; ++index) {
            if (before.life[index] == Life::Live && (end.life[index] == Life::Moved || end.life[index] == Life::Dropped)) {
                entry.life[index] = end.life[index];
                entry.life_line[index] = end.life_line[index];
            }
        }
    }
    entry.reachable = before.reachable;
    RestoreState(entry);

    // Passe 2 : diagnostics.
    info->exits = false;
    info->calls = false;
    info->assigned_count = 0;
    info->assigns_overflow = false;
    info->has_break = false;
    if (is_while) (void)Expression(condition);
    Statements(body);
    if (is_do) (void)Expression(condition);
    State after;
    SaveState(after);

    bool constant_true = false;
    if (condition != INVALID_NODE) {
        const Node& test = m_vm.m_nodes.At(condition);
        constant_true = (test.kind == NodeKind::BoolLiteral && test.number != 0) ||
                        (test.kind == NodeKind::IntLiteral && test.number != 0);
    }
    if (constant_true && !info->exits) {
        Report(node, true, "boucle infinie : la condition est toujours vraie et le corps n'a ni break ni return");
    } else if (condition != INVALID_NODE && !info->exits && !info->calls && !info->assigns_overflow) {
        // Condition dont aucune variable ne change : la boucle ne peut pas
        // s'arreter une fois entree (seul un appel pourrait les modifier).
        NameId names[8]{};
        std::size_t count = 0;
        bool opaque = false;
        auto collect = [&](NodeId id) {
            const Node& part = m_vm.m_nodes.At(id);
            switch (part.kind) {
            case NodeKind::Variable:
                if (count < 8) names[count++] = part.name; else opaque = true;
                break;
            case NodeKind::Call:
            case NodeKind::NewClass:
            case NodeKind::Member:
            case NodeKind::Index:
            case NodeKind::Deref:
            case NodeKind::Answer:
            case NodeKind::Assign:
            case NodeKind::Move:
            case NodeKind::Lambda: opaque = true; break;
            default: break;
            }
        };
        VisitSubtree(m_vm.m_nodes, condition, collect);
        if (!opaque && count != 0) {
            bool modified = false;
            for (std::size_t index = 0; index < count && !modified; ++index) {
                if (names[index] == m_vm.m_pipeline_name) modified = true;
                for (std::uint8_t write = 0; write < info->assigned_count && !modified; ++write) {
                    modified = info->assigned[write] == names[index];
                }
            }
            if (!modified) {
                aura::kernel::lib::BasicText<160> message;
                message.Append("boucle infinie : ");
                message.Append(m_vm.m_names.At(names[0]));
                message.Append(count > 1 ? " et les autres variables de la condition ne changent"
                                         : " (condition) ne change");
                message.Append(" jamais dans la boucle");
                Report(node, true, message.CStr());
            }
        }
    }

    // Etat a la sortie : condition fausse (aucune iteration pour while et
    // for, au moins une pour do), ou break.
    State exit_state;
    if (constant_true) {
        exit_state = before;
        exit_state.reachable = false;
    } else if (is_do) {
        exit_state = after;
    } else {
        exit_state = before;
        MergeState(exit_state, after);
        exit_state.reachable = before.reachable;
    }
    if (info->has_break) MergeState(exit_state, info->breaks);
    if (!constant_true && !exit_state.reachable && info->has_break) exit_state.reachable = true;
    RestoreState(exit_state);

    --m_scope->loop_depth;
    m_loop = info->parent;
    delete info;
}

void Sema::Switch(NodeId node) {
    const Node& statement = m_vm.m_nodes.At(node);
    const SType subject = Expression(statement.a);
    State before;
    SaveState(before);
    State merged = before;  // aucun cas retenu
    for (NodeId item = statement.b; item != INVALID_NODE && m_vm.m_nodes.Valid(item);
         item = m_vm.m_nodes.At(item).next) {
        const Node& branch = m_vm.m_nodes.At(item);
        RestoreState(before);
        const SType value = Expression(branch.a);
        CheckEnumText(branch.a, subject, value);
        Statements(branch.b);
        State end;
        SaveState(end);
        MergeState(merged, end);
    }
    RestoreState(merged);
}

void Sema::Return(NodeId node) {
    const Node& statement = m_vm.m_nodes.At(node);
    const SType type = statement.a != INVALID_NODE ? Expression(statement.a) : SType::Of(SKind::Nil);
    for (LoopInfo* loop = m_loop; loop != nullptr; loop = loop->parent) loop->exits = true;
    Scope* scope = FunctionScope();
    m_scope_reachable = false;
    if (scope == nullptr || scope->function == INVALID_NODE) return;
    scope->returned = true;
    if (type.kind == SKind::Pointer && type.pointer == static_cast<std::uint8_t>(PointerKind::Ref) + 1) {
        const std::uint8_t source = BorrowSource(statement.a);
        if (source != 0xFF && source < scope->count) {
            const NameId owner = scope->vars[source].name;
            aura::kernel::lib::BasicText<160> message;
            message.Append("return d'un emprunt de ");
            message.Append(m_vm.m_names.At(owner));
            message.Append(", libere a la sortie de la fonction (retournez ");
            message.Append(m_vm.m_names.At(owner));
            message.Append(" pour transferer la propriete)");
            Report(node, true, message.CStr());
        }
    }
    if (scope->has_declared_return) {
        if (!Assignable(scope->declared_return, type)) {
            aura::kernel::lib::BasicText<64> expected;
            aura::kernel::lib::BasicText<64> actual;
            DescribeType(scope->declared_return, expected);
            DescribeType(type, actual);
            aura::kernel::lib::BasicText<160> message;
            message.Append("valeur de retour : ");
            message.Append(expected.View());
            message.Append(" attendu, ");
            message.Append(actual.View());
            message.Append(" obtenu");
            Report(node, true, message.CStr());
        }
        return;
    }
    bool conflict = false;
    scope->inferred_return = Merge(scope->inferred_return, type, conflict);
    if (conflict) scope->return_conflict = true;
}

void Sema::Drop(NodeId node) {
    const Node& statement = m_vm.m_nodes.At(node);
    const NodeId target = statement.a;
    if (target == INVALID_NODE) return;
    const Node& item = m_vm.m_nodes.At(target);
    Var* var = item.kind == NodeKind::Variable ? FindVar(item.name) : nullptr;
    if (var == nullptr) {
        (void)Expression(target);
        return;
    }
    if (var->reads < 0xFFFF) ++var->reads;
    NoteAssigned(item.name);
    aura::kernel::lib::BasicText<160> message;
    const auto describe = [&](const char* before) {
        message.Clear();
        message.Append(before);
        message.Append(m_vm.m_names.At(item.name));
        if (var->life_line != 0) {
            message.Append(" (ligne ");
            message.AppendUnsigned(var->life_line);
            message.Append(')');
        }
    };
    switch (var->life) {
    case Life::Dropped: describe("double liberation de "); Report(node, true, message.CStr()); break;
    case Life::Moved: describe("liberation apres deplacement de "); Report(node, true, message.CStr()); break;
    case Life::MaybeDropped: describe("liberation peut-etre double de "); Strict(node, message.CStr()); break;
    case Life::MaybeMoved: describe("liberation peut-etre apres deplacement de "); Strict(node, message.CStr()); break;
    default: break;
    }
    if (var->type.IsBorrow()) {
        ReportName(node, false, "drop de l'emprunt ", item.name, " : il ne libere rien, seul le proprietaire libere");
    }
    SetType(target, var->type);
    var->life = Life::Dropped;
    var->life_line = LineOf(node);
}

SType Sema::Move(NodeId node) {
    const Node& expression = m_vm.m_nodes.At(node);
    const NodeId target = expression.a;
    if (target == INVALID_NODE) return SType::Of(SKind::Unknown);
    const Node& item = m_vm.m_nodes.At(target);
    Var* var = item.kind == NodeKind::Variable ? FindVar(item.name) : nullptr;
    if (var == nullptr) return Expression(target);
    const SType type = ReadName(item.name, target);
    SetType(target, type);
    NoteAssigned(item.name);
    if (type.IsBorrow()) Report(node, true, "move d'un emprunt (ref ou weak) : il ne possede rien a transferer");
    var->life = Life::Moved;
    var->life_line = LineOf(node);
    return type;
}

void Sema::ClassDeclaration(NodeId node) {
    const Node& declaration = m_vm.m_nodes.At(node);
    std::uint16_t klass = SType::NONE;
    for (std::uint8_t index = 0; index < m_class_count; ++index) {
        if (m_classes[index] == node) klass = static_cast<std::uint16_t>(index | LOCAL_CLASS);
    }
    if (klass == SType::NONE && m_class_count < 16) {
        m_classes[m_class_count] = node;
        klass = static_cast<std::uint16_t>(m_class_count++ | LOCAL_CLASS);
    }
    if (declaration.d != INVALID_NAME) {
        std::uint16_t parent = SType::NONE;
        bool found = FindLocalClass(declaration.d, parent);
        for (std::uint16_t index = 0; !found && index < m_vm.m_class_count; ++index) {
            found = m_vm.m_classes[index].used && m_vm.m_classes[index].name == declaration.d;
        }
        if (!found) ReportName(node, m_mode == SemaMode::Strict, "classe parente inconnue : ", declaration.d, "");
    }
    // Annotations des champs (parametres de la classe visibles).
    const NodeId saved = m_scope->class_type_params;
    m_scope->class_type_params = declaration.c;
    for (NodeId member = declaration.a; member != INVALID_NODE; member = m_vm.m_nodes.At(member).next) {
        const Node& item = m_vm.m_nodes.At(member);
        if (item.kind == NodeKind::Let && item.b != INVALID_NODE) (void)TypeFromAnnotation(item.b, true);
    }
    m_scope->class_type_params = saved;
    SType type = SType::Of(SKind::Class);
    type.klass = klass;
    const Storage storage = m_depth <= 1 || m_namespace_body ? Storage::Global : Storage::Local;
    if (Var* var = Declare(declaration.name, type, node, storage)) var->reads = 1;
}

// ============================================================================
// EXPRESSIONS
// ============================================================================

SType Sema::Expression(NodeId node) {
    if (node == INVALID_NODE || !m_vm.m_nodes.Valid(node)) return SType::Of(SKind::Unknown);
    const SType type = ExpressionInner(node);
    SetType(node, type);
    return type;
}

namespace {

    /// Type d'un litteral entier (ou de son oppose) : int64 d'abord, puis
    /// uint64, int128, uint128, comme l'execution.
    SKind LiteralKind(const NodeArena& nodes, const Node& literal, bool negative, bool& too_large) {
        too_large = false;
        if (literal.count != 1 || literal.a == INVALID_NODE) return SKind::Int64;
        const num::Uint128 magnitude =
            (static_cast<num::Uint128>(static_cast<std::uint64_t>(nodes.At(literal.a).number)) << 64) |
            static_cast<std::uint64_t>(literal.number);
        const num::Uint128 limit63 = static_cast<num::Uint128>(1) << 63;
        const num::Uint128 limit127 = static_cast<num::Uint128>(1) << 127;
        if (negative) {
            if (magnitude <= limit63) return SKind::Int64;
            if (magnitude <= limit127) return SKind::Int128;
            too_large = true;
            return SKind::Unknown;
        }
        if ((magnitude >> 64) == 0) return SKind::Uint64;
        return magnitude < limit127 ? SKind::Int128 : SKind::Uint128;
    }

    /// Element de liste dont le type se suit (sinon dynamique).
    [[nodiscard]] bool SimpleElement(SKind kind) {
        return kind == SKind::Bool || kind == SKind::Text || kind == SKind::Nil || IsNumberS(kind);
    }

} /* namespace */

SType Sema::ExpressionInner(NodeId node) {
    const Node& expression = m_vm.m_nodes.At(node);
    switch (expression.kind) {
    case NodeKind::NilLiteral: return SType::Of(SKind::Nil);
    case NodeKind::Answer: return SType::Of(SKind::Unknown);
    case NodeKind::BoolLiteral: return SType::Of(SKind::Bool);
    case NodeKind::IntLiteral: {
        bool too_large = false;
        return SType::Of(LiteralKind(m_vm.m_nodes, expression, false, too_large));
    }
    case NodeKind::FloatLiteral: return SType::Of(SKind::Float64);
    case NodeKind::TextLiteral: return SType::Of(SKind::Text);
    case NodeKind::Variable: return ReadName(expression.name, node);
    case NodeKind::ListLiteral: {
        SKind elem = SKind::Void;
        for (NodeId item = expression.a; item != INVALID_NODE && m_vm.m_nodes.Valid(item);
             item = m_vm.m_nodes.At(item).next) {
            const Node& entry = m_vm.m_nodes.At(item);
            const NodeId value = entry.kind == NodeKind::ListItem ? entry.a : item;
            const SType type = Expression(value);
            SetType(item, type);
            CheckContained(value, type);
            if (elem == SKind::Void) {
                elem = type.kind;
            } else if (elem != type.kind) {
                elem = SKind::Unknown;
            }
        }
        return ListOf(SimpleElement(elem) ? elem : SKind::Unknown);
    }
    case NodeKind::TableLiteral: {
        for (NodeId item = expression.a; item != INVALID_NODE && m_vm.m_nodes.Valid(item);
             item = m_vm.m_nodes.At(item).next) {
            const Node& entry = m_vm.m_nodes.At(item);
            const NodeId value = entry.kind == NodeKind::TableItem ? entry.a : item;
            const SType type = Expression(value);
            SetType(item, type);
            CheckContained(value, type);
        }
        return SType::Of(SKind::Table);
    }
    case NodeKind::Member: return Member(node, false);
    case NodeKind::Index: {
        const SType object = Expression(expression.a);
        const SType index = Expression(expression.b);
        const bool sequence = object.kind == SKind::List || object.kind == SKind::Text;
        if (sequence && index.Known() && !IsIntegerS(index.kind)) {
            Report(node, true, "index entier attendu");
        }
        if (object.kind == SKind::List) return SType::Of(object.elem);
        if (object.kind == SKind::Text) return SType::Of(SKind::Text);
        if (object.Known() && object.kind != SKind::Table && object.kind != SKind::Enum &&
            object.kind != SKind::Pointer && object.kind != SKind::Nil) {
            Report(node, true, "valeur non indexable");
        }
        return SType::Of(SKind::Unknown);
    }
    case NodeKind::Call: return Call(node);
    case NodeKind::Unary: {
        const auto op = static_cast<TokenType>(expression.c);
        const bool literal = expression.a != INVALID_NODE && m_vm.m_nodes.At(expression.a).kind == NodeKind::IntLiteral;
        const SType operand = Expression(expression.a);
        if (op == TokenType::Not) return SType::Of(SKind::Bool);
        if (op == TokenType::Minus && literal) {
            bool too_large = false;
            const SKind kind = LiteralKind(m_vm.m_nodes, m_vm.m_nodes.At(expression.a), true, too_large);
            if (too_large) Report(node, true, "litteral entier negatif trop grand (int128 au plus)");
            return SType::Of(kind);
        }
        if (operand.Known() && !IsNumberS(operand.kind)) {
            Report(node, true, "operande numerique attendu");
            return SType::Of(SKind::Unknown);
        }
        if (op == TokenType::Minus && operand.kind == SKind::Int64) {
            std::int64_t value = 0;
            (void)FoldInt(node, value);
        }
        return operand;
    }
    case NodeKind::Binary: return Binary(node);
    case NodeKind::Assign: return Assignment(node);
    case NodeKind::Lambda: {
        SType type = SType::Of(SKind::Fn);
        type.ref = node;
        return type;
    }
    case NodeKind::NewClass: return NewObject(node);
    case NodeKind::PointerNew: {
        const SType target = Expression(expression.a);
        return PointerType(static_cast<std::uint8_t>(expression.c + 1), target);
    }
    case NodeKind::PointerWeak:
    case NodeKind::PointerRef: {
        const bool weak = expression.kind == NodeKind::PointerWeak;
        const SType operand = Expression(expression.a);
        if (operand.Known() && operand.kind != SKind::Pointer) {
            Report(node, true, weak ? "weak attend un pointeur" : "ref attend un pointeur");
            return SType::Of(SKind::Unknown);
        }
        if (!operand.Known()) return SType::Of(SKind::Unknown);
        const NodeKind source = m_vm.m_nodes.At(expression.a).kind;
        const bool temporary = source != NodeKind::Variable && source != NodeKind::Member &&
                               source != NodeKind::Index && source != NodeKind::Deref;
        if (temporary && operand.IsOwning()) {
            Report(node, true, weak ? "weak d'une valeur temporaire : elle est liberee a la fin de l'instruction"
                                    : "ref d'une valeur temporaire : elle est liberee a la fin de l'instruction");
        }
        SType type = operand;
        type.pointer = static_cast<std::uint8_t>(weak ? PointerKind::Weak : PointerKind::Ref) + 1;
        return type;
    }
    case NodeKind::Move: return Move(node);
    case NodeKind::Deref: {
        const SType pointer = Expression(expression.a);
        if (pointer.Known() && pointer.kind != SKind::Pointer) {
            Report(node, true, "* attend un pointeur");
            return SType::Of(SKind::Unknown);
        }
        if (pointer.kind != SKind::Pointer) return SType::Of(SKind::Unknown);
        WeakAccess(node, pointer);
        SType target = SType::Of(pointer.elem);
        target.klass = pointer.klass;
        target.ref = pointer.ref;
        return target;
    }
    default: return SType::Of(SKind::Unknown);
    }
}

void Sema::CheckContained(NodeId node, SType type) {
    if (type.IsOwning()) {
        Report(node, true,
               "un pointeur possedant (own, share) ne peut pas etre range dans une liste ou une table : "
               "utilisez un champ d'objet, ou ref");
    }
}

void Sema::CheckEnumText(NodeId node, SType left, SType right) {
    const auto check = [this, node](SType item, SType other) {
        if (item.kind != SKind::EnumItem || other.kind != SKind::Text || item.ref == SType::NONE) return;
        if (!m_vm.m_nodes.Valid(item.ref)) return;
        const Node& declaration = m_vm.m_nodes.At(item.ref);
        if ((declaration.number & ENUM_TEXT) != 0) return;
        aura::kernel::lib::BasicText<160> message;
        message.Append("une valeur de ");
        message.Append(m_vm.m_names.At(declaration.name));
        message.Append(" n'egale jamais un texte : declarez @text enum ");
        message.Append(m_vm.m_names.At(declaration.name));
        message.Append(" pour comparer par nom");
        Report(node, true, message.CStr());
    };
    check(left, right);
    check(right, left);
}

void Sema::WeakAccess(NodeId node, SType object) {
    if (object.kind == SKind::Pointer && object.pointer == static_cast<std::uint8_t>(PointerKind::Weak) + 1) {
        Report(node, false, "acces par un pointeur weak : il peut avoir expire (verifiez alive() ou utilisez lock())");
    }
}

SType Sema::Member(NodeId node, bool for_call) {
    (void)for_call;
    const Node& member = m_vm.m_nodes.At(node);
    const SType object = Expression(member.a);
    const StringView name = m_vm.m_names.At(member.name);
    WeakAccess(node, object);
    if (object.kind == SKind::Object || (object.kind == SKind::Pointer && object.elem == SKind::Object)) {
        bool found = false;
        const SType field = FieldType(object, member.name, found);
        if (found) return field;
        NodeId owner = INVALID_NODE;
        const NodeId method = FindMethodNode(object, member.name, owner);
        if (method != INVALID_NODE) {
            SType type = SType::Of(SKind::Fn);
            type.ref = method;
            return type;
        }
        return SType::Of(SKind::Unknown);
    }
    if (object.kind == SKind::List && (name == StringView{"length"} || name == StringView{"size"})) {
        return SType::Of(SKind::Int64);
    }
    if (object.kind == SKind::Enum && object.ref != SType::NONE && m_vm.m_nodes.Valid(object.ref)) {
        if (name == StringView{"values"}) return ListOf(SKind::Unknown);
        const Node& declaration = m_vm.m_nodes.At(object.ref);
        for (NodeId item = declaration.a; item != INVALID_NODE; item = m_vm.m_nodes.At(item).next) {
            if (m_vm.m_nodes.At(item).name != member.name) continue;
            SType type = SType::Of(SKind::EnumItem);
            type.ref = object.ref;
            return type;
        }
        ReportName(node, m_mode == SemaMode::Strict, "valeur d'enum inconnue : ", member.name, "");
        return SType::Of(SKind::Unknown);
    }
    if (object.kind == SKind::EnumItem) {
        if (name == StringView{"ordinal"} || name == StringView{"value"}) return SType::Of(SKind::Int64);
        if (name == StringView{"name"}) return SType::Of(SKind::Text);
        return SType::Of(SKind::Unknown);
    }
    if (object.kind == SKind::Class) {
        bool found = false;
        return StaticMember(object, member.name, found);
    }
    return SType::Of(SKind::Unknown);
}

SType Sema::StaticMember(SType klass, NameId name, bool& found) {
    found = false;
    if (klass.klass == SType::NONE) return SType::Of(SKind::Unknown);
    if ((klass.klass & LOCAL_CLASS) != 0) {
        const NodeId node = LocalClass(klass.klass);
        if (node == INVALID_NODE) return SType::Of(SKind::Unknown);
        for (NodeId member = m_vm.m_nodes.At(node).a; member != INVALID_NODE; member = m_vm.m_nodes.At(member).next) {
            const Node& item = m_vm.m_nodes.At(member);
            if (item.number == 0 || item.name != name) continue;
            found = true;
            if (item.kind == NodeKind::FunctionDecl) {
                SType type = SType::Of(SKind::Fn);
                type.ref = member;
                return type;
            }
            if (item.kind == NodeKind::Let) {
                return item.b != INVALID_NODE ? TypeFromAnnotation(item.b, false)
                                              : InitializerType(m_vm.m_nodes, item.a, *this, &Sema::FindLocalClass);
            }
            return SType::Of(SKind::Unknown);
        }
        return SType::Of(SKind::Unknown);
    }
    if (klass.klass >= m_vm.m_class_count) return SType::Of(SKind::Unknown);
    const Interpreter::ClassDefinition& definition = m_vm.m_classes[klass.klass];
    for (std::uint8_t index = 0; index < definition.static_method_count; ++index) {
        if (definition.static_methods[index].name != name) continue;
        found = true;
        const NodeId declaration = m_vm.m_functions[definition.static_methods[index].function].declaration;
        SType type = SType::Of(SKind::Fn);
        if (m_vm.m_nodes.Valid(declaration)) type.ref = declaration;
        return type;
    }
    for (std::uint8_t index = 0; index < definition.static_field_count; ++index) {
        if (definition.static_fields[index].name != name) continue;
        found = true;
        return SType::Of(FromValueKind(definition.static_fields[index].value.kind));
    }
    return SType::Of(SKind::Unknown);
}

SType Sema::NewObject(NodeId node) {
    const Node& expression = m_vm.m_nodes.At(node);
    SType arguments[8]{};
    std::size_t count = 0;
    for (NodeId argument = expression.b; argument != INVALID_NODE && m_vm.m_nodes.Valid(argument);
         argument = m_vm.m_nodes.At(argument).next) {
        const Node& item = m_vm.m_nodes.At(argument);
        const SType type = Expression(item.kind == NodeKind::Argument ? item.a : argument);
        SetType(argument, type);
        if (count < 8) arguments[count++] = type;
    }
    SType type = SType::Of(SKind::Object);
    std::uint16_t klass = SType::NONE;
    if (Var* var = FindVar(expression.name); var != nullptr && var->type.kind == SKind::Class) {
        klass = var->type.klass;
        if (var->reads < 0xFFFF) ++var->reads;
    } else if (!FindLocalClass(expression.name, klass)) {
        bool found = false;
        const SType global = LookupGlobal(expression.name, found);
        if (found && global.kind == SKind::Class) {
            klass = global.klass;
        } else {
            ReportName(node, m_mode == SemaMode::Strict, "classe inconnue : ", expression.name, "");
            m_typable = false;
            return SType::Of(SKind::Unknown);
        }
    }
    type.klass = klass;
    if (expression.c != INVALID_NODE) {
        TypeArgs list;
        for (NodeId current = expression.c; current != INVALID_NODE && list.count < 4;
             current = m_vm.m_nodes.At(current).next) {
            list.types[list.count++] = TypeFromAnnotation(current, true);
        }
        if (m_type_arg_count < MAX_TYPE_ARGS) {
            m_type_args[m_type_arg_count] = list;
            type.ref = m_type_arg_count++;
        }
    }
    bool abstract = false;
    if ((klass & LOCAL_CLASS) != 0) {
        const NodeId declaration = LocalClass(klass);
        abstract = declaration != INVALID_NODE && m_vm.m_nodes.At(declaration).b == 1;
    } else if (klass < m_vm.m_class_count) {
        abstract = m_vm.m_classes[klass].abstract;
    }
    if (abstract) {
        Report(node, true, "classe abstraite : instanciation interdite");
        return type;
    }
    const NameId init_name = m_vm.m_names.Find("init");
    NodeId owner = INVALID_NODE;
    const NodeId init = init_name != INVALID_NAME ? FindMethodNode(type, init_name, owner) : INVALID_NODE;
    if (init != INVALID_NODE) {
        (void)CallFunctionNode(init, node, arguments, count, type, owner);
    } else {
        NoteCall();
    }
    return type;
}

// ============================================================================
// APPELS
// ============================================================================

SType Sema::Call(NodeId node) {
    const Node& call = m_vm.m_nodes.At(node);
    SType arguments[8]{};
    std::size_t count = 0;
    std::size_t total = 0;
    NodeId first_value = INVALID_NODE;
    for (NodeId argument = call.b; argument != INVALID_NODE && m_vm.m_nodes.Valid(argument);
         argument = m_vm.m_nodes.At(argument).next) {
        const Node& item = m_vm.m_nodes.At(argument);
        const NodeId value = item.kind == NodeKind::Argument ? item.a : argument;
        if (first_value == INVALID_NODE) first_value = value;
        const SType type = Expression(value);
        SetType(argument, type);
        if (count < 8) arguments[count++] = type;
        ++total;
    }
    if (m_pipe_target == node && total == 0) {
        arguments[count++] = m_pipe_type;
        ++total;
    }

    const NodeId callee = call.a;
    if (callee == INVALID_NODE || !m_vm.m_nodes.Valid(callee)) return SType::Of(SKind::Unknown);
    const Node& target = m_vm.m_nodes.At(callee);
    if (target.kind == NodeKind::Member) {
        const SType object = Expression(target.a);
        WeakAccess(callee, object);
        const StringView name = m_vm.m_names.At(target.name);
        if (object.kind == SKind::Object || (object.kind == SKind::Pointer && object.elem == SKind::Object)) {
            NodeId owner = INVALID_NODE;
            const NodeId method = FindMethodNode(object, target.name, owner);
            if (method != INVALID_NODE) {
                SType self = SType::Of(SKind::Object);
                self.klass = object.klass;
                self.ref = object.ref;
                return CallFunctionNode(method, node, arguments, total, self, owner);
            }
            NoteCall();
            return SType::Of(SKind::Unknown);
        }
        if (object.kind == SKind::Class) {
            bool found = false;
            const SType member = StaticMember(object, target.name, found);
            if (found && member.kind == SKind::Fn && member.ref != SType::NONE) {
                return CallFunctionNode(member.ref, node, arguments, total, SType{}, INVALID_NODE);
            }
            if (!found && (object.klass & LOCAL_CLASS) != 0) {
                ReportName(callee, true, "methode statique inconnue : ", target.name, "");
            }
            NoteCall();
            return SType::Of(SKind::Unknown);
        }
        if (object.kind == SKind::Text || object.kind == SKind::List) {
            return MethodResult(object, target.name, arguments, count);
        }
        if (object.kind == SKind::Enum && name == StringView{"from"} && object.ref != SType::NONE &&
            m_vm.m_nodes.Valid(object.ref)) {
            const Node& declaration = m_vm.m_nodes.At(object.ref);
            if ((declaration.number & ENUM_TEXT) == 0) {
                ReportName(node, true, "", declaration.name, ".from(nom) exige @text devant la declaration de l'enum");
            }
            if (total != 1 || (arguments[0].Known() && arguments[0].kind != SKind::Text)) {
                Report(node, true, "from attend le nom d'une valeur (texte)");
            }
            SType item = SType::Of(SKind::EnumItem);
            item.ref = object.ref;
            return item;
        }
        NoteCall();
        return SType::Of(SKind::Unknown);
    }

    const SType function = Expression(callee);
    switch (function.kind) {
    case SKind::Fn:
        if (function.ref == SType::NONE) break;
        if ((function.ref & RUNTIME_FUNCTION) != 0) {
            return CallRuntimeFunction(static_cast<std::uint16_t>(function.ref & ~RUNTIME_FUNCTION), node, arguments,
                                       total);
        }
        return CallFunctionNode(function.ref, node, arguments, total, SType{}, INVALID_NODE);
    case SKind::Builtin: {
        const auto builtin = static_cast<Builtin>(function.ref);
        if (builtin == Builtin::Run) NoteCall();
        ValueKind cast = ValueKind::Nil;
        if (CastTarget(builtin, cast) && total != 0 && arguments[0].Known()) {
            const SKind from = arguments[0].kind;
            if (!IsNumberS(from) && from != SKind::Text && from != SKind::Bool) {
                aura::kernel::lib::BasicText<160> message;
                message.Append(NumberKindName(cast));
                message.Append("() attend un nombre, un booleen ou un texte");
                Report(node, true, message.CStr());
            } else {
                std::int64_t constant = 0;
                if (IsIntegerKind(cast) && FoldInt(first_value, constant)) {
                    WideInteger wide;
                    wide.negative = constant < 0;
                    wide.magnitude = constant < 0 ? ~static_cast<std::uint64_t>(constant) + 1u
                                                  : static_cast<std::uint64_t>(constant);
                    if (!Fits(cast, wide)) {
                        aura::kernel::lib::BasicText<160> message;
                        message.AppendSigned(constant);
                        message.Append(" ne tient pas dans ");
                        message.Append(NumberKindName(cast));
                        Report(node, true, message.CStr());
                    }
                }
            }
        }
        return BuiltinResult(static_cast<std::uint8_t>(function.ref), arguments, count);
    }
    case SKind::Class: {
        // `Point(1, 2)` : construction, comme `new Point(1, 2)`.
        SType type = SType::Of(SKind::Object);
        type.klass = function.klass;
        const NameId init_name = m_vm.m_names.Find("init");
        NodeId owner = INVALID_NODE;
        const NodeId init = init_name != INVALID_NAME ? FindMethodNode(type, init_name, owner) : INVALID_NODE;
        if (init != INVALID_NODE) {
            (void)CallFunctionNode(init, node, arguments, total, type, owner);
        } else {
            NoteCall();
        }
        return type;
    }
    case SKind::Unknown:
    case SKind::Dependent:
    case SKind::Namespace:
    case SKind::Super: break;
    default:
        if (function.Known()) {
            aura::kernel::lib::BasicText<64> actual;
            DescribeType(function, actual);
            aura::kernel::lib::BasicText<160> message;
            message.Append("appel d'une valeur non appelable (");
            message.Append(actual.View());
            message.Append(')');
            Strict(node, message.CStr());
        }
        break;
    }
    NoteCall();
    return SType::Of(SKind::Unknown);
}

SType Sema::CallFunctionNode(NodeId function, NodeId call, const SType* arguments, std::size_t count,
                             SType self_type, NodeId self_class) {
    NoteCall();
    if (function == INVALID_NODE || !m_vm.m_nodes.Valid(function)) return SType::Of(SKind::Unknown);
    const Node& declaration = m_vm.m_nodes.At(function);
    if (declaration.kind != NodeKind::FunctionDecl && declaration.kind != NodeKind::Lambda) {
        return SType::Of(SKind::Unknown);
    }
    std::size_t parameters = 0;
    for (NodeId parameter = declaration.a; parameter != INVALID_NODE; parameter = m_vm.m_nodes.At(parameter).next) {
        ++parameters;
    }
    if (count > parameters) {
        aura::kernel::lib::BasicText<160> message;
        message.Append("trop d'arguments pour ");
        message.Append(declaration.kind == NodeKind::FunctionDecl ? m_vm.m_names.At(declaration.name)
                                                                  : StringView{"la fonction"});
        message.Append(" : ");
        message.AppendUnsigned(parameters);
        message.Append(" attendu(s), ");
        message.AppendUnsigned(count);
        message.Append(" donne(s)");
        Report(call, true, message.CStr());
        return SType::Of(SKind::Unknown);
    }
    const std::size_t argument_count = count < 8 ? count : 8;
    const std::size_t index = Instantiate(function, arguments, argument_count, call, self_type, self_class);
    if (index == NONE_INDEX) return SType::Of(SKind::Unknown);
    if (m_scope != nullptr) {
        CallLink link{};
        link.caller = static_cast<std::uint16_t>(m_scope->instance);
        link.call = call;
        link.callee = static_cast<std::uint16_t>(index);
        m_links.PushBack(link);
    }
    const SemaInstance& instance = *m_instances[index];
    // Appel recursif d'une instance en cours d'analyse : son type de retour
    // n'est pas encore connu, il prendra celui des autres return.
    if (instance.analyzing && instance.result.kind == SKind::Unknown) return SType::Of(SKind::Dependent);
    return instance.result;
}

SType Sema::CallRuntimeFunction(std::uint16_t function, NodeId call, const SType* arguments, std::size_t count) {
    NoteCall();
    if (function >= m_vm.m_function_count || !m_vm.m_functions[function].used) return SType::Of(SKind::Unknown);
    const NodeId declaration = m_vm.m_functions[function].declaration;
    if (declaration == INVALID_NODE || !m_vm.m_nodes.Valid(declaration)) return SType::Of(SKind::Unknown);
    return CallFunctionNode(declaration, call, arguments, count, SType{}, INVALID_NODE);
}

// ============================================================================
// OPERATEURS ET AFFECTATIONS
// ============================================================================

SType Sema::Binary(NodeId node) {
    const Node& expression = m_vm.m_nodes.At(node);
    const auto op = static_cast<TokenType>(expression.c);
    if (op == TokenType::Pipe) {
        const SType left = Expression(expression.a);
        const SType saved_type = m_pipe_type;
        const NodeId saved_target = m_pipe_target;
        m_pipe_type = left;
        m_pipe_target = expression.b;
        const SType right = Expression(expression.b);
        m_pipe_type = saved_type;
        m_pipe_target = saved_target;
        return right;
    }
    // `x == nil`, `x != nil` : test de presence, permis avant initialisation.
    const auto is_nil = [this](NodeId id) {
        return id != INVALID_NODE && m_vm.m_nodes.At(id).kind == NodeKind::NilLiteral;
    };
    const auto is_variable = [this](NodeId id) {
        return id != INVALID_NODE && m_vm.m_nodes.At(id).kind == NodeKind::Variable;
    };
    const bool nil_test = (op == TokenType::Equal || op == TokenType::NotEqual) &&
                          ((is_nil(expression.a) && is_variable(expression.b)) ||
                           (is_variable(expression.a) && is_nil(expression.b)));
    m_nil_test = nil_test;
    const SType left = Expression(expression.a);
    m_nil_test = false;
    if (op == TokenType::AndBinary || op == TokenType::OrBinary) {
        // Le cote droit n'est evalue que parfois.
        State before;
        SaveState(before);
        (void)Expression(expression.b);
        State after;
        SaveState(after);
        MergeState(after, before);
        RestoreState(after);
        return SType::Of(SKind::Bool);
    }
    m_nil_test = nil_test;
    const SType right = Expression(expression.b);
    m_nil_test = false;
    switch (op) {
    case TokenType::Equal:
    case TokenType::NotEqual: CheckEnumText(node, left, right); return SType::Of(SKind::Bool);
    case TokenType::Is: return SType::Of(SKind::Bool);
    case TokenType::As:
        if (right.kind == SKind::Class) {
            SType type = SType::Of(SKind::Object);
            type.klass = right.klass;
            return type;
        }
        return left;
    case TokenType::Less:
    case TokenType::LessEqual:
    case TokenType::Greater:
    case TokenType::GreaterEqual: {
        const bool numbers = IsNumberS(left.kind) && IsNumberS(right.kind);
        const bool texts = left.kind == SKind::Text && right.kind == SKind::Text;
        if (left.Known() && right.Known() && !numbers && !texts) {
            aura::kernel::lib::BasicText<64> left_type;
            aura::kernel::lib::BasicText<64> right_type;
            DescribeType(left, left_type);
            DescribeType(right, right_type);
            aura::kernel::lib::BasicText<160> message;
            message.Append("comparaison entre types incompatibles : ");
            message.Append(left_type.View());
            message.Append(" et ");
            message.Append(right_type.View());
            Report(node, true, message.CStr());
        }
        return SType::Of(SKind::Bool);
    }
    case TokenType::Concat: return SType::Of(SKind::Text);
    case TokenType::XorBinary:
        if (IsIntegerS(left.kind) && IsIntegerS(right.kind)) return Arithmetic(node, op, left, right);
        return left.Known() && right.Known() ? SType::Of(SKind::Bool) : SType::Of(SKind::Unknown);
    default: return Arithmetic(node, op, left, right);
    }
}

SType Sema::Arithmetic(NodeId node, TokenType op, SType left, SType right) {
    const bool left_number = IsNumberS(left.kind);
    const bool right_number = IsNumberS(right.kind);
    if (op == TokenType::Plus && !(left_number && right_number)) {
        if (left.kind == SKind::List && right.kind == SKind::List) {
            return ListOf(left.elem == right.elem ? left.elem : SKind::Unknown);
        }
        if (left.kind == SKind::Text || right.kind == SKind::Text) return SType::Of(SKind::Text);
        if (left.kind == SKind::Dependent && right_number) return right;
        if (right.kind == SKind::Dependent && left_number) return left;
        if (left.Known() && right.Known() && !left_number && !right_number) return SType::Of(SKind::Text);
        return SType::Of(SKind::Unknown);
    }
    if (left.kind == SKind::Dependent && right_number) return right;
    if (right.kind == SKind::Dependent && left_number) return left;
    if (!left.Known() || !right.Known()) {
        return left.kind == SKind::Dependent || right.kind == SKind::Dependent ? SType::Of(SKind::Dependent)
                                                                              : SType::Of(SKind::Unknown);
    }
    if (!left_number || !right_number) {
        if (op == TokenType::Plus) return SType::Of(SKind::Text);
        Report(node, true, op == TokenType::PowBinary ? "puissance entiere positive attendue"
                                                      : "operation arithmetique sur des nombres attendue");
        return SType::Of(SKind::Unknown);
    }
    if ((op == TokenType::PowBinary || op == TokenType::XorBinary) &&
        (!IsIntegerS(left.kind) || !IsIntegerS(right.kind))) {
        Report(node, true, op == TokenType::PowBinary ? "puissance entiere positive attendue"
                                                      : "xor : entiers attendus");
        return SType::Of(SKind::Unknown);
    }
    ValueKind common = ValueKind::Int;
    if (!CommonKind(ToValueKind(left.kind), ToValueKind(right.kind), common)) {
        aura::kernel::lib::BasicText<160> message;
        message.Append("types numeriques incompatibles : ");
        message.Append(NumberKindName(ToValueKind(left.kind)));
        message.Append(" et ");
        message.Append(NumberKindName(ToValueKind(right.kind)));
        message.Append(" (convertissez explicitement)");
        Report(node, true, message.CStr());
        return SType::Of(SKind::Unknown);
    }
    const SKind result = FromValueKind(common);
    if (IsFloatS(result) && op == TokenType::Percent) {
        Report(node, true, "operation non definie sur les decimaux (+ - * / seulement)");
    }
    const Node& expression = m_vm.m_nodes.At(node);
    if (IsIntegerS(result) && (op == TokenType::Slash || op == TokenType::Percent)) {
        std::int64_t divisor = 1;
        if (FoldInt(expression.b, divisor) && divisor == 0) {
            Report(node, true, op == TokenType::Slash ? "division par zero" : "modulo par zero");
        }
    }
    if (result == SKind::Int64 && expression.kind == NodeKind::Binary) {
        std::int64_t value = 0;
        (void)FoldInt(node, value);
    }
    return SType::Of(result);
}

SType Sema::Assignment(NodeId node) {
    const Node& assignment = m_vm.m_nodes.At(node);
    const NodeId target_node = assignment.a;
    if (target_node == INVALID_NODE || !m_vm.m_nodes.Valid(target_node)) return Expression(assignment.b);
    const Node& target = m_vm.m_nodes.At(target_node);
    const SType value = Expression(assignment.b);
    const SType stored = Adopt(assignment.b, value);
    const bool function_body = m_scope != nullptr && m_scope->function != INVALID_NODE;
    const std::uint8_t source =
        stored.kind == SKind::Pointer && !stored.IsOwning() && function_body ? BorrowSource(assignment.b) : 0xFF;
    const auto escape = [&](const char* where) {
        if (source == 0xFF || source >= m_scope->count) return;
        const NameId owner = m_scope->vars[source].name;
        aura::kernel::lib::BasicText<160> message;
        message.Append("emprunt de ");
        message.Append(m_vm.m_names.At(owner));
        message.Append(where);
        message.Append(" : il pendra quand ");
        message.Append(m_vm.m_names.At(owner));
        message.Append(" sera libere");
        Report(node, false, message.CStr());
    };

    if (target.kind == NodeKind::Variable) {
        Var* var = FindVar(target.name);
        if (var != nullptr && var->annotated && IsIntegerS(var->type.kind)) {
            std::int64_t constant = 0;
            if (FoldInt(assignment.b, constant)) {
                WideInteger wide;
                wide.negative = constant < 0;
                wide.magnitude = constant < 0 ? ~static_cast<std::uint64_t>(constant) + 1u
                                              : static_cast<std::uint64_t>(constant);
                if (!Fits(ToValueKind(var->type.kind), wide)) {
                    aura::kernel::lib::BasicText<160> message;
                    message.AppendSigned(constant);
                    message.Append(" ne tient pas dans ");
                    message.Append(NumberKindName(ToValueKind(var->type.kind)));
                    Report(node, true, message.CStr());
                }
            }
        }
        bool local = false;
        for (std::uint8_t index = 0; m_scope != nullptr && index < m_scope->count; ++index) {
            if (m_scope->vars[index].name == target.name && m_scope->vars[index].storage != Storage::Global) local = true;
        }
        if (source != 0xFF && !local) escape(" range hors de la fonction");
        WriteName(target.name, stored, node, false);
        if (source != 0xFF && local) {
            if (Var* written = FindVar(target.name)) written->borrow_of = source;
        }
        SetType(target_node, stored);
        return value;
    }
    if (target.kind == NodeKind::Member) {
        const SType object = Expression(target.a);
        WeakAccess(target_node, object);
        if (object.kind == SKind::Table || object.kind == SKind::Enum) CheckContained(node, value);
        if (source != 0xFF) escape(" range dans un champ");
        bool found = false;
        const SType field = FieldType(object, target.name, found);
        // Seuls les champs annotes sont verifies a l'execution.
        bool annotated = false;
        if (found && (object.klass & LOCAL_CLASS) != 0 && object.klass != SType::NONE) {
            for (std::uint16_t klass = object.klass, guard = 0; klass != SType::NONE && guard < 16; ++guard) {
                const NodeId declaration = (klass & LOCAL_CLASS) != 0 ? LocalClass(klass) : INVALID_NODE;
                if (declaration == INVALID_NODE) break;
                for (NodeId member = m_vm.m_nodes.At(declaration).a; member != INVALID_NODE;
                     member = m_vm.m_nodes.At(member).next) {
                    const Node& item = m_vm.m_nodes.At(member);
                    if (item.kind == NodeKind::Let && item.number == 0 && item.name == target.name) {
                        annotated = item.b != INVALID_NODE;
                    }
                }
                std::uint16_t next = SType::NONE;
                const NameId parent = m_vm.m_nodes.At(declaration).d;
                if (annotated || parent == INVALID_NAME || !FindLocalClass(parent, next)) break;
                klass = next;
            }
        }
        if (annotated && !Assignable(field, stored)) {
            aura::kernel::lib::BasicText<64> expected;
            aura::kernel::lib::BasicText<64> actual;
            DescribeType(field, expected);
            DescribeType(stored, actual);
            aura::kernel::lib::BasicText<160> message;
            message.Append(m_vm.m_names.At(target.name));
            message.Append(" : ");
            message.Append(expected.View());
            message.Append(" attendu, ");
            message.Append(actual.View());
            message.Append(" obtenu");
            Report(node, true, message.CStr());
        }
        SetType(target_node, found ? field : SType::Of(SKind::Unknown));
        return value;
    }
    if (target.kind == NodeKind::Index) {
        (void)Expression(target.a);
        (void)Expression(target.b);
        CheckContained(node, value);
        return value;
    }
    (void)Expression(target_node);
    return value;
}

} /* namespace aura::shell::lang */
