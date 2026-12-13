/**
 * @file interpreter_memory.cpp
 * @brief Pointeurs RAII d'Aura Shell : propriete, emprunts, destruction.
 *
 * ## Regles
 * - `own expr` cree une cellule possedee par un seul emplacement (variable,
 *   parametre, champ). La copie d'un `own` n'est pas une copie : c'est un
 *   emprunt (`ref`). La propriete ne se transfere que par `move`, ou par le
 *   `return` d'une variable locale.
 * - `share expr` cree une cellule a compte de proprietaires : chaque copie
 *   rangee compte, chaque emplacement libere decompte, le dernier detruit.
 * - La destruction appelle la methode `drop()` de l'objet vise, relache ses
 *   champs possedants, marque l'objet detruit et change la generation de la
 *   cellule : un `ref`, un `weak` ou un alias survivant echoue proprement au
 *   lieu de lire une memoire reutilisee.
 * - Les listes et les tables ne savent pas detruire ce qu'elles tiennent : un
 *   pointeur possedant n'y entre pas.
 *
 * ## Filet entre deux commandes
 * Une cellule vivante que plus rien n'atteint (proprietaire perdu dans un
 * objet ramasse, valeur en transit jamais adoptee, cycle de `share`) est
 * finalisee par `Collect`. Un cycle de `share` est signale : c'est la seule
 * fuite que le compte de references ne peut pas resoudre seul.
 */

#include "shell/lang/interpreter.hpp"
#include "shell/lang/number.hpp"

namespace aura::shell::lang {

namespace {

    /// Budget d'un destructeur execute pendant la remontee d'une erreur.
    constexpr std::uint32_t CLEANUP_STEPS = 2000;

    [[nodiscard]] bool SameCell(Value left, Value right) {
        return left.kind == ValueKind::Pointer && right.kind == ValueKind::Pointer &&
               left.index == right.index && left.aux == right.aux;
    }

} /* namespace */

// ============================================================================
// STOCKAGE
// ============================================================================

bool Interpreter::Store(Value& slot, Value value, const TypeTag* type, NameId name) {
    const Value old = slot;
    PointerCell* counted = nullptr;
    bool adopted = false;
    if (value.kind == ValueKind::Pointer) {
        switch (value.Pointee()) {
        case PointerKind::Own:
            if (value.InTransfer()) {
                value.number &= ~Value::POINTER_TRANSFER;
                adopted = true;
            } else {
                // `p = p` : rien a faire, le proprietaire reste en place.
                if (SameCell(old, value) && old.Pointee() == PointerKind::Own) return true;
                // Copie d'un proprietaire unique : un emprunt.
                value = Value::Pointer(value.index, value.aux, PointerKind::Ref, false);
            }
            break;
        case PointerKind::Share:
            if (value.InTransfer()) {
                value.number &= ~Value::POINTER_TRANSFER;
                adopted = true;
            } else {
                // Copie : un proprietaire de plus, compte apres la
                // verification de type.
                counted = m_values.LiveCell(value);
            }
            break;
        default:
            value.number &= ~Value::POINTER_TRANSFER;
            break;
        }
    }
    if (type != nullptr && type->pointer == 0 && type->kind != TypeTag::ANY && IsNumberKind(value.kind) &&
        static_cast<std::uint8_t>(value.kind) != type->kind &&
        IsNumberKind(static_cast<ValueKind>(type->kind))) {
        // Conversion implicite sans perte vers le type annote (`let x: uint8 = 3`).
        aura::kernel::lib::BasicText<96> error;
        if (!ConvertNumber(value, static_cast<ValueKind>(type->kind), Conversion::Implicit, value, error)) {
            aura::kernel::lib::BasicText<192> message;
            message.Append(name != INVALID_NAME ? m_names.At(name) : aura::kernel::lib::StringView{"valeur"});
            message.Append(" : ");
            message.Append(error.View());
            return Fail(message.CStr());
        }
    }
    if (type != nullptr && !Conforms(*type, value)) {
        (void)FailType(*type, value, name);
        // La propriete en transit n'a pas trouve preneur : elle est rendue.
        if (adopted) (void)Release(value);
        return false;
    }
    // Compte avant de relacher l'ancienne valeur, qui peut etre la meme
    // cellule (`s = s`).
    if (counted != nullptr && counted->strong < 0xFFFF) ++counted->strong;
    slot = value;
    return Release(old);
}

bool Interpreter::Release(Value old) {
    if (!old.IsOwning()) return true;
    PointerCell* cell = m_values.LiveCell(old);
    if (cell == nullptr || cell->dying) return true;
    if (old.Pointee() == PointerKind::Own) return Destroy(old.index);
    if (cell->strong > 0) --cell->strong;
    return cell->strong == 0 ? Destroy(old.index) : true;
}

// ============================================================================
// DESTRUCTION
// ============================================================================

namespace {

    /// Ajoute a la liste de travail la cellule possedee par `value`, si sa
    /// liberation la detruit.
    void Relinquish(ValueArena& values, Value value, std::uint16_t* pending, std::size_t& count) {
        if (!value.IsOwning()) return;
        PointerCell* cell = values.LiveCell(value);
        if (cell == nullptr || cell->dying) return;
        if (value.Pointee() == PointerKind::Share) {
            if (cell->strong > 0) --cell->strong;
            if (cell->strong != 0) return;
        }
        for (std::size_t index = 0; index < count; ++index) {
            if (pending[index] == value.index) return;
        }
        if (count < ValueArena::MAX_CELLS) pending[count++] = value.index;
    }

} /* namespace */

bool Interpreter::FinalizeObject(Value object, std::uint16_t* pending, std::size_t& pending_count) {
    if (object.kind != ValueKind::Object) return true;
    if (m_values.Object(object).destroyed) return true;
    // Le destructeur voit l'objet intact, champs compris.
    const bool ok = RunDestructor(object);
    ObjectNode& node = m_values.MutableObject(object);
    for (std::uint8_t index = 0; index < node.field_count; ++index) {
        const Value field = node.fields[index].value;
        if (!field.IsOwning()) continue;
        node.fields[index].value = Value::Nil();
        Relinquish(m_values, field, pending, pending_count);
    }
    node.destroyed = true;
    return ok;
}

bool Interpreter::Destroy(std::size_t first) {
    // Liste de travail plutot que recursion : une chaine de `own` (liste
    // chainee) ne doit pas epuiser la pile du noyau.
    std::uint16_t pending[ValueArena::MAX_CELLS]{};
    std::size_t count = 0;
    pending[count++] = static_cast<std::uint16_t>(first);
    bool ok = true;
    while (count != 0) {
        const std::uint16_t index = pending[--count];
        PointerCell& cell = m_values.CellAt(index);
        if (!cell.alive || cell.dying) continue;
        cell.dying = true;
        const Value target = cell.target;
        if (!FinalizeObject(target, pending, count)) ok = false;
        // Une cellule qui vise un pointeur possedant (`own own x`) le relache.
        Relinquish(m_values, target, pending, count);
        m_values.FreeCell(index);
    }
    return ok && !m_failed;
}

bool Interpreter::RunDestructor(Value object) {
    const NameId drop_name = m_names.Find("drop");
    if (drop_name == INVALID_NAME) return true;
    std::uint16_t function = 0;
    std::uint16_t owner = 0;
    if (!FindMethod(m_values.Object(object).class_index, drop_name, function, &owner)) return true;

    Value ignored;
    const bool unwinding = m_failed;
    if (!unwinding && !m_finalizing) {
        return InvokeFunction(function, &object, owner, nullptr, 0, ignored,
                              "drop n'attend pas d'argument");
    }

    // Nettoyage : la commande echoue deja (on remonte une erreur), ou l'on
    // finalise entre deux commandes. Le destructeur s'execute quand meme —
    // c'est la garantie du RAII : un fichier ouvert est referme — mais son
    // propre echec ne masque pas l'erreur d'origine.
    aura::kernel::lib::SmallText saved;
    if (m_error != nullptr) saved.Assign(m_error->View());
    const std::uint16_t saved_line = m_failure_line;
    const std::uint32_t saved_steps = m_steps;
    m_failed = false;
    if (m_steps + CLEANUP_STEPS > STEP_BUDGET) m_steps = STEP_BUDGET - CLEANUP_STEPS;
    const bool ok = InvokeFunction(function, &object, owner, nullptr, 0, ignored,
                                   "drop n'attend pas d'argument");
    if (!ok && !unwinding && m_output != nullptr && m_error != nullptr) {
        AppendOutput(*m_output, "avertissement : destructeur en erreur : ");
        AppendOutput(*m_output, m_error->View());
        AppendOutput(*m_output, "\n");
    }
    m_failed = unwinding;
    m_failure_line = saved_line;
    if (m_steps < saved_steps) m_steps = saved_steps;
    if (m_error != nullptr) {
        if (unwinding) {
            m_error->Assign(saved.View());
        } else {
            m_error->Clear();
        }
    }
    return true;
}

// ============================================================================
// ACCES
// ============================================================================

bool Interpreter::Deref(Value pointer, Value& target, NodeId node) {
    const PointerCell* cell = m_values.LiveCell(pointer);
    if (cell == nullptr) {
        return Fail(node, pointer.Pointee() == PointerKind::Weak
                              ? "pointeur faible expire : verifiez-le avec lock() ou alive()"
                              : "pointeur pendant : l'objet a deja ete libere (utilisation apres liberation)");
    }
    target = cell->target;
    return true;
}

bool Interpreter::CheckContainer(Value value, NodeId node) {
    if (!value.IsOwning()) return true;
    return Fail(node, "un pointeur own ou share ne peut pas etre range dans une liste ou une table "
                      "(rangez-le dans un champ d'objet, ou rangez un ref)");
}

bool Interpreter::CheckObject(Value object, NodeId node) {
    if (object.kind != ValueKind::Object || !m_values.Object(object).destroyed) return true;
    return Fail(node, "utilisation d'un objet detruit (utilisation apres liberation)");
}

bool Interpreter::MakePointer(Value target, PointerKind kind, Value& pointer, NodeId node) {
    if (target.IsPointer()) {
        return Fail(node, kind == PointerKind::Own ? "own attend une valeur, pas un pointeur"
                                                   : "share attend une valeur, pas un pointeur");
    }
    if (!CheckObject(target, node)) return false;
    if (!m_values.MakePointer(target, kind, pointer)) {
        return Fail(node, "trop de pointeurs vivants (64 au plus)");
    }
    return true;
}

bool Interpreter::BorrowPointer(Value pointer, PointerKind kind, Value& result, NodeId node) {
    if (!pointer.IsPointer()) {
        return Fail(node, kind == PointerKind::Weak ? "weak attend un pointeur" : "ref attend un pointeur");
    }
    result = Value::Pointer(pointer.index, pointer.aux, kind, false);
    return true;
}

bool Interpreter::FailMark(Value mark, NameId name, NodeId node) {
    aura::kernel::lib::BasicText<160> message;
    message.Append("utilisation de ");
    message.Append(m_names.At(name));
    message.Append(mark.aux == MARK_MOVED ? " apres son deplacement" : " apres sa liberation");
    if (mark.number > 0) {
        message.Append(" (ligne ");
        message.AppendUnsigned(static_cast<std::uint64_t>(mark.number));
        message.Append(')');
    }
    return Fail(node, message.CStr());
}

// ============================================================================
// MOVE ET DROP
// ============================================================================

bool Interpreter::MoveSlot(Value& slot, NameId name, std::uint16_t line, Value& value) {
    if (slot.IsMark()) {
        return FailMark(slot, name, INVALID_NODE);
    }
    value = slot;
    if (value.IsPointer()) {
        if (!value.IsOwning()) {
            return Fail("move : un emprunt (ref ou weak) ne possede rien a transferer");
        }
        value.number |= Value::POINTER_TRANSFER;
    }
    slot = Value::Mark(MARK_MOVED, line);
    return true;
}

bool Interpreter::DropSlot(Value& slot, NameId name, std::uint16_t line) {
    if (slot.IsMark()) {
        aura::kernel::lib::BasicText<160> message;
        message.Append(slot.aux == MARK_DROPPED ? "double liberation de " : "liberation apres deplacement de ");
        message.Append(m_names.At(name));
        if (slot.number > 0) {
            message.Append(" (ligne ");
            message.AppendUnsigned(static_cast<std::uint64_t>(slot.number));
            message.Append(')');
        }
        return Fail(message.CStr());
    }
    const Value old = slot;
    slot = Value::Mark(MARK_DROPPED, line);
    if (old.IsPointer()) {
        return Release(old);
    }
    if (old.kind == ValueKind::Object) {
        // `drop objet` : destruction explicite d'un objet ordinaire.
        std::uint16_t pending[ValueArena::MAX_CELLS]{};
        std::size_t count = 0;
        bool ok = FinalizeObject(old, pending, count);
        while (count != 0) {
            if (!Destroy(pending[--count])) ok = false;
        }
        return ok && !m_failed;
    }
    return true;
}

namespace {

    /// Champ `name` de l'objet `this` de la portee la plus proche.
    Value* ThisField(Interpreter::Binding* self, ValueArena& values, NameId name) {
        if (self == nullptr || self->value.kind != ValueKind::Object) return nullptr;
        ObjectNode& object = values.MutableObject(self->value);
        for (std::uint8_t index = 0; index < object.field_count; ++index) {
            if (object.fields[index].name == name) return &object.fields[index].value;
        }
        return nullptr;
    }

} /* namespace */

bool Interpreter::MoveTarget(NodeId target_node, Value& value) {
    const Node& target = m_nodes.At(target_node);
    if (target.kind == NodeKind::Variable) {
        Binding* binding = FindBinding(target.name);
        Value* slot = binding != nullptr ? &binding->value : nullptr;
        if (slot == nullptr) {
            const NameId self_name = m_names.Find("this");
            if (self_name != INVALID_NAME) slot = ThisField(FindBinding(self_name), m_values, target.name);
        }
        if (slot == nullptr) {
            aura::kernel::lib::BasicText<120> message;
            message.Append("variable inconnue : ");
            message.Append(m_names.At(target.name));
            return Fail(target_node, message.CStr());
        }
        if (binding != nullptr && binding->constant) {
            return Fail(target_node, "impossible de deplacer une constante");
        }
        if (!MoveSlot(*slot, target.name, target.line, value)) {
            return Fail(target_node, "move impossible");
        }
        return true;
    }
    Value object;
    if (!Evaluate(target.a, object)) return false;
    if (object.IsPointer() && !Deref(object, object, target_node)) return false;
    if (object.kind != ValueKind::Object) return Fail(target_node, "move attend un champ d'objet");
    if (!CheckObject(object, target_node)) return false;
    ObjectNode& instance = m_values.MutableObject(object);
    for (std::uint8_t index = 0; index < instance.field_count; ++index) {
        if (instance.fields[index].name == target.name) {
            if (!MoveSlot(instance.fields[index].value, target.name, target.line, value)) {
                return Fail(target_node, "move impossible");
            }
            return true;
        }
    }
    return Fail(target_node, "champ inconnu");
}

bool Interpreter::DropTarget(NodeId target_node) {
    const Node& target = m_nodes.At(target_node);
    if (target.kind == NodeKind::Variable) {
        Binding* binding = FindBinding(target.name);
        Value* slot = binding != nullptr ? &binding->value : nullptr;
        if (slot == nullptr) {
            const NameId self_name = m_names.Find("this");
            if (self_name != INVALID_NAME) slot = ThisField(FindBinding(self_name), m_values, target.name);
        }
        if (slot == nullptr) {
            aura::kernel::lib::BasicText<120> message;
            message.Append("variable inconnue : ");
            message.Append(m_names.At(target.name));
            return Fail(target_node, message.CStr());
        }
        if (binding != nullptr && binding->constant) {
            return Fail(target_node, "impossible de liberer une constante");
        }
        if (!DropSlot(*slot, target.name, target.line)) {
            return Fail(target_node, "drop impossible");
        }
        return true;
    }
    Value object;
    if (!Evaluate(target.a, object)) return false;
    if (object.IsPointer() && !Deref(object, object, target_node)) return false;
    if (object.kind != ValueKind::Object) return Fail(target_node, "drop attend un champ d'objet");
    if (!CheckObject(object, target_node)) return false;
    ObjectNode& instance = m_values.MutableObject(object);
    for (std::uint8_t index = 0; index < instance.field_count; ++index) {
        if (instance.fields[index].name == target.name) {
            if (!DropSlot(instance.fields[index].value, target.name, target.line)) {
                return Fail(target_node, "drop impossible");
            }
            return true;
        }
    }
    return Fail(target_node, "champ inconnu");
}

// ============================================================================
// FONCTIONS NATIVES
// ============================================================================

bool Interpreter::PointerBuiltin(Builtin builtin, const Value* arguments, std::size_t count, Value& result) {
    if (count == 0 || !arguments[0].IsPointer()) {
        return Fail(builtin == Builtin::Alive  ? "alive attend un pointeur"
                    : builtin == Builtin::Lock ? "lock attend un pointeur"
                                               : "refs attend un pointeur");
    }
    const Value pointer = arguments[0];
    PointerCell* cell = m_values.LiveCell(pointer);
    switch (builtin) {
    case Builtin::Alive:
        result = Value::Bool(cell != nullptr);
        return true;
    case Builtin::Refs:
        result = Value::Int(cell != nullptr ? cell->strong : 0);
        return true;
    default:
        break;
    }
    // lock : un `share` neuf (compte +1, en transit) si la cible vit et se
    // partage ; un emprunt si elle appartient a un `own` ; nil si elle est morte.
    if (cell == nullptr || cell->dying) {
        result = Value::Nil();
        return true;
    }
    if (cell->shared) {
        if (cell->strong < 0xFFFF) ++cell->strong;
        result = Value::Pointer(pointer.index, pointer.aux, PointerKind::Share, true);
    } else {
        result = Value::Pointer(pointer.index, pointer.aux, PointerKind::Ref, false);
    }
    return true;
}

// ============================================================================
// FINALISATION ENTRE DEUX COMMANDES
// ============================================================================

void Interpreter::MarkRoots() {
    m_values.MarkBegin();
    for (std::uint8_t index = 0; index < m_global_count; ++index) m_values.Mark(m_globals[index].value);
    m_values.Mark(m_answer);
    for (std::uint16_t index = 0; index < m_class_count; ++index) {
        const ClassDefinition& klass = m_classes[index];
        if (!klass.used) continue;
        for (std::uint8_t field = 0; field < klass.static_field_count; ++field) {
            m_values.Mark(klass.static_fields[field].value);
        }
    }
    for (std::size_t index = 0; index < m_nodes.Count(); ++index) {
        const Node& node = m_nodes.At(static_cast<NodeId>(index));
        if (node.kind == NodeKind::TextLiteral) m_values.MarkText(node.text);
    }
    m_values.Propagate();
}

void Interpreter::FinalizeUnreachable() {
    constexpr std::size_t CELLS = ValueArena::MAX_CELLS;
    bool lost[CELLS]{};
    std::size_t lost_count = 0;
    for (std::size_t index = 0; index < CELLS; ++index) {
        const PointerCell& cell = m_values.CellAt(index);
        if (cell.alive && !cell.reached) {
            lost[index] = true;
            ++lost_count;
        }
    }
    if (lost_count == 0) return;

    // Cycle de `share` : une cellule perdue qui s'atteint elle-meme par les
    // champs possedants des objets qu'elle vise. Le compte de references ne
    // descendra jamais a zero : c'est une fuite, on la signale.
    const auto successors = [this, &lost](std::size_t cell, std::uint16_t* out) {
        std::size_t count = 0;
        const Value target = m_values.CellAt(cell).target;
        const auto add = [&](Value value) {
            if (!value.IsOwning() || value.index >= CELLS || !lost[value.index]) return;
            if (m_values.LiveCell(value) == nullptr) return;
            out[count++] = value.index;
        };
        add(target);
        if (target.kind == ValueKind::Object) {
            const ObjectNode& object = m_values.Object(target);
            for (std::uint8_t field = 0; field < object.field_count; ++field) add(object.fields[field].value);
        }
        return count;
    };
    std::size_t cycles = 0;
    for (std::size_t start = 0; start < CELLS; ++start) {
        if (!lost[start] || !m_values.CellAt(start).shared) continue;
        bool seen[CELLS]{};
        std::uint16_t stack[CELLS]{};
        std::size_t depth = 0;
        std::uint16_t next[ObjectNode::MAX_FIELDS + 1]{};
        const std::size_t first = successors(start, next);
        for (std::size_t index = 0; index < first && depth < CELLS; ++index) stack[depth++] = next[index];
        bool cyclic = false;
        while (depth != 0 && !cyclic) {
            const std::uint16_t cell = stack[--depth];
            if (cell == start) {
                cyclic = true;
                break;
            }
            if (seen[cell]) continue;
            seen[cell] = true;
            const std::size_t count = successors(cell, next);
            for (std::size_t index = 0; index < count && depth < CELLS; ++index) stack[depth++] = next[index];
        }
        if (cyclic) ++cycles;
    }

    m_finalizing = true;
    for (std::size_t index = 0; index < CELLS; ++index) {
        if (lost[index]) (void)Destroy(index);
    }
    m_finalizing = false;
    m_failed = false;
    if (m_error != nullptr) m_error->Clear();

    if (cycles != 0 && m_output != nullptr) {
        aura::kernel::lib::BasicText<160> warning;
        warning.Append("avertissement : fuite memoire detectee : ");
        warning.AppendUnsigned(cycles);
        warning.Append(" pointeur(s) share en cycle, liberes\n");
        AppendOutput(*m_output, warning.View());
    }
}

} /* namespace aura::shell::lang */
