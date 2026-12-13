/**
 * @file interpreter_types.cpp
 * @brief Typage graduel d'Aura Shell : verification a l'execution.
 *
 * Une annotation (`let n: int`, `fn f(p: own Node) -> text`) devient un
 * `TypeTag` range avec l'emplacement. Chaque affectation le verifie, quel
 * que soit le code qui ecrit : une fonction non typee ne peut pas glisser un
 * texte dans une variable `int` d'une fonction compilee. L'analyse statique
 * (sema.cpp) prouve la plupart de ces verifications a la compilation ; celle
 * -ci couvre les frontieres avec le code dynamique, comme les gardes du
 * typage graduel.
 */

#include "shell/lang/interpreter.hpp"
#include "shell/lang/types.hpp"

namespace aura::shell::lang {

bool Interpreter::IsTypeParameter(NameId name, Concept& constraint, std::uint16_t& klass) {
    for (std::uint8_t frame = m_frame_count; frame != 0; --frame) {
        for (const NodeId list : m_frames[frame - 1].type_params) {
            for (NodeId current = list; current != INVALID_NODE && m_nodes.Valid(current);
                 current = m_nodes.At(current).next) {
                const Node& parameter = m_nodes.At(current);
                if (parameter.kind != NodeKind::TypeParam || parameter.name != name) continue;
                constraint = Concept::None;
                klass = TypeTag::NO_CLASS;
                if (parameter.d != INVALID_NAME) {
                    constraint = ConceptFromName(m_names.At(parameter.d));
                    if (constraint == Concept::None) {
                        Value bound;
                        if (Lookup(parameter.d, bound) && bound.kind == ValueKind::Class) {
                            constraint = Concept::Derived;
                            klass = bound.index;
                        }
                    }
                }
                return true;
            }
        }
    }
    return false;
}

bool Interpreter::ResolveType(NodeId type_node, TypeTag& tag) {
    tag = TypeTag{};
    if (type_node == INVALID_NODE || !m_nodes.Valid(type_node)) return true;
    const Node& type = m_nodes.At(type_node);
    TypeTag inner{};
    ValueKind builtin = ValueKind::Nil;
    if (BuiltinTypeKind(m_names.At(type.name), builtin, inner.kind)) {
        // inner.kind recoit ValueKind ou TypeTag::ANY (any).
    } else if (IsTypeParameter(type.name, inner.constraint, inner.klass)) {
        inner.kind = TypeTag::ANY;
    } else {
        Value named;
        if (Lookup(type.name, named) && named.kind == ValueKind::Class) {
            inner.kind = static_cast<std::uint8_t>(ValueKind::Object);
            inner.klass = named.index;
        } else if (Lookup(type.name, named) && named.kind == ValueKind::Table) {
            // Un enum est une table de valeurs.
            inner.kind = static_cast<std::uint8_t>(ValueKind::Table);
        } else {
            aura::kernel::lib::BasicText<96> message;
            message.Append("type inconnu : ");
            message.Append(m_names.At(type.name));
            return Fail(type_node, message.CStr());
        }
    }
    if (type.c == 0 || type.c == INVALID_NODE) {
        tag = inner;
        return true;
    }
    tag.kind = static_cast<std::uint8_t>(ValueKind::Pointer);
    tag.pointer = static_cast<std::uint8_t>(type.c);
    tag.target = inner.kind;
    tag.klass = inner.klass;
    return true;
}

namespace {

    [[nodiscard]] bool Nullable(std::uint8_t kind) {
        switch (static_cast<ValueKind>(kind)) {
        case ValueKind::Nil:
        case ValueKind::Object:
        case ValueKind::Pointer:
        case ValueKind::List:
        case ValueKind::Table:
        case ValueKind::Function: return true;
        default: return false;
        }
    }

} /* namespace */

bool Interpreter::Conforms(const TypeTag& tag, Value value) const {
    const auto class_of = [this](Value candidate, std::uint16_t& klass) {
        if (candidate.IsPointer()) {
            const PointerCell* cell = m_values.LiveCell(candidate);
            if (cell == nullptr) return false;
            candidate = cell->target;
        }
        if (candidate.kind != ValueKind::Object) return false;
        klass = m_values.Object(candidate).class_index;
        return true;
    };
    switch (tag.constraint) {
    case Concept::Comparable:
        if (!IsNumberKind(value.kind) && value.kind != ValueKind::Text) return false;
        break;
    case Concept::Numeric:
        if (!IsNumberKind(value.kind)) return false;
        break;
    case Concept::Container:
        if (value.kind != ValueKind::List && value.kind != ValueKind::Text && value.kind != ValueKind::Table) {
            return false;
        }
        break;
    case Concept::Derived: {
        std::uint16_t klass = 0;
        if (!class_of(value, klass) || !DerivesFrom(klass, tag.klass)) return false;
        break;
    }
    default: break;
    }
    if (tag.kind == TypeTag::ANY) return true;
    if (value.kind == ValueKind::Nil) return Nullable(tag.kind);
    if (static_cast<std::uint8_t>(value.kind) != tag.kind) return false;
    if (value.kind == ValueKind::Object) {
        return tag.klass == TypeTag::NO_CLASS ||
               DerivesFrom(m_values.Object(value).class_index, tag.klass);
    }
    if (value.kind != ValueKind::Pointer) return true;
    if (static_cast<std::uint8_t>(static_cast<std::uint8_t>(value.Pointee()) + 1) != tag.pointer) return false;
    // Cible : verifiable tant que la cellule vit (une cellule morte est
    // signalee a la lecture, pas ici).
    const PointerCell* cell = m_values.LiveCell(value);
    if (cell == nullptr || tag.target == TypeTag::ANY) return true;
    if (static_cast<std::uint8_t>(cell->target.kind) != tag.target) return false;
    if (cell->target.kind == ValueKind::Object && tag.klass != TypeTag::NO_CLASS) {
        return DerivesFrom(m_values.Object(cell->target).class_index, tag.klass);
    }
    return true;
}

void Interpreter::DescribeType(const TypeTag& tag, aura::kernel::lib::BasicText<64>& text) const {
    const auto kind_text = [this, &text](std::uint8_t kind, std::uint16_t klass) {
        if (kind == TypeTag::ANY) {
            text.Append("any");
        } else if ((kind == static_cast<std::uint8_t>(ValueKind::Object)) && klass < m_class_count) {
            text.Append(m_names.At(m_classes[klass].name));
        } else {
            text.Append(TypeKindName(static_cast<ValueKind>(kind)));
        }
    };
    if (tag.kind == static_cast<std::uint8_t>(ValueKind::Pointer) && tag.pointer != 0) {
        text.Append(PointerKindName(static_cast<PointerKind>(tag.pointer - 1)));
        text.Append(' ');
        kind_text(tag.target, tag.klass);
        return;
    }
    if (tag.constraint != Concept::None && tag.kind == TypeTag::ANY) {
        if (tag.constraint == Concept::Derived && tag.klass < m_class_count) {
            text.Append(m_names.At(m_classes[tag.klass].name));
            text.Append(" ou derivee");
        } else {
            text.Append(ConceptName(tag.constraint));
        }
        return;
    }
    kind_text(tag.kind, tag.klass);
}

bool Interpreter::FailType(const TypeTag& tag, Value value, NameId name, const char* what) {
    aura::kernel::lib::BasicText<192> message;
    if (name != INVALID_NAME) {
        message.Append(m_names.At(name));
    } else {
        message.Append(what != nullptr ? what : "valeur");
    }
    message.Append(" : ");
    aura::kernel::lib::BasicText<64> expected;
    DescribeType(tag, expected);
    message.Append(expected.View());
    message.Append(" attendu, ");
    if (value.kind == ValueKind::Object) {
        const std::uint16_t klass = m_values.Object(value).class_index;
        message.Append(klass < m_class_count ? m_names.At(m_classes[klass].name)
                                             : aura::kernel::lib::StringView{"objet"});
    } else if (value.kind == ValueKind::Pointer) {
        message.Append(PointerKindName(value.Pointee()));
    } else {
        message.Append(TypeKindName(value.kind));
    }
    message.Append(" obtenu");
    if (value.kind == ValueKind::Pointer && value.Pointee() == PointerKind::Ref &&
        tag.pointer == static_cast<std::uint8_t>(PointerKind::Own) + 1) {
        message.Append(" (copier un own donne un emprunt : utilisez move)");
    }
    return Fail(message.CStr());
}

} /* namespace aura::shell::lang */
