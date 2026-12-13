#include "shell/lang/value.hpp"

#include "shell/lang/number.hpp"

namespace aura::shell::lang {

namespace {

    struct NamespaceEntry {
        NativeNamespace value;
        const char* name;
    };

    constexpr NamespaceEntry NAMESPACES[] = {
        {NativeNamespace::System, "system"},
        {NativeNamespace::Memory, "memory"},
        {NativeNamespace::File, "file"},
        {NativeNamespace::Directory, "directory"},
        {NativeNamespace::Device, "device"},
        {NativeNamespace::Driver, "driver"},
        {NativeNamespace::Disk, "disk"},
        {NativeNamespace::Task, "task"},
        {NativeNamespace::User, "user"},
        {NativeNamespace::Shell, "shell"},
        {NativeNamespace::Mouse, "mouse"},
        {NativeNamespace::Date, "date"},
        {NativeNamespace::Service, "service"},
        {NativeNamespace::App, "app"},
        {NativeNamespace::Display, "display"},
        {NativeNamespace::History, "history"},
    };

} /* namespace */

const char* NamespaceName(NativeNamespace value) {
    for (const NamespaceEntry& entry : NAMESPACES) {
        if (entry.value == value) {
            return entry.name;
        }
    }
    return "none";
}

bool ParseNamespace(aura::kernel::lib::StringView name, NativeNamespace& value) {
    for (const NamespaceEntry& entry : NAMESPACES) {
        if (name == aura::kernel::lib::StringView{entry.name}) {
            value = entry.value;
            return true;
        }
    }
    return false;
}

const char* KindName(ValueKind kind) {
    switch (kind) {
    case ValueKind::Nil: return "nil";
    case ValueKind::Bool: return "bool";
    case ValueKind::Int: return "int";
    case ValueKind::Text: return "text";
    case ValueKind::List: return "list";
    case ValueKind::Table: return "table";
    case ValueKind::Object: return "object";
    case ValueKind::Function: return "function";
    case ValueKind::Class: return "class";
    case ValueKind::Namespace: return "namespace";
    case ValueKind::NativeMethod: return "native";
    case ValueKind::Builtin: return "builtin";
    case ValueKind::Super: return "super";
    case ValueKind::Pointer: return "pointer";
    default: break;
    }
    return IsNumberKind(kind) ? NumberKindName(kind) : "?";
}

// ============================================================================
// NOMS
// ============================================================================

NameId NamePool::Intern(aura::kernel::lib::StringView name) {
    const NameId existing = Find(name);
    if (existing != INVALID_NAME) {
        return existing;
    }
    if (m_count >= MAX_NAMES) {
        return INVALID_NAME;
    }
    const std::size_t length = name.Size() < MAX_LENGTH ? name.Size() : MAX_LENGTH;
    for (std::size_t index = 0; index < length; ++index) {
        m_names[m_count][index] = name[index];
    }
    m_names[m_count][length] = '\0';
    return m_count++;
}

NameId NamePool::Find(aura::kernel::lib::StringView name) const {
    for (NameId index = 0; index < m_count; ++index) {
        if (aura::kernel::lib::StringView{m_names[index]} == name) {
            return index;
        }
    }
    return INVALID_NAME;
}

aura::kernel::lib::StringView NamePool::At(NameId name) const {
    if (name >= m_count) {
        return aura::kernel::lib::StringView{};
    }
    return aura::kernel::lib::StringView{m_names[name]};
}

// ============================================================================
// ARENA
// ============================================================================

ValueArena::ValueArena() {
    Reset();
}

void ValueArena::Reset() {
    m_text_count = 1;
    m_texts[0].length = 0;
    m_texts[0].data[0] = '\0';
    m_list_count = 0;
    for (auto& list : m_lists) {
        list.used = false;
        list.count = 0;
    }
    m_table_count = 0;
    for (auto& table : m_tables) {
        table = TableNode{};
    }
    m_object_count = 0;
    for (PointerCell& cell : m_cells) {
        const std::uint16_t generation = cell.generation;
        cell = PointerCell{};
        // La generation survit a la remise a zero : un pointeur d'une session
        // precedente ne doit pas retrouver une cellule homonyme.
        cell.generation = static_cast<std::uint16_t>(generation + 1 == 0 ? 1 : generation + 1);
    }
}

// ============================================================================
// POINTEURS
// ============================================================================

bool ValueArena::MakePointer(Value target, PointerKind kind, Value& pointer) {
    for (std::size_t index = 0; index < MAX_CELLS; ++index) {
        PointerCell& cell = m_cells[index];
        if (cell.alive) continue;
        cell.target = target;
        cell.strong = 1;
        cell.alive = true;
        cell.shared = kind == PointerKind::Share;
        cell.dying = false;
        cell.reached = false;
        pointer = Value::Pointer(static_cast<std::uint16_t>(index), cell.generation, kind, true);
        return true;
    }
    return false;
}

PointerCell* ValueArena::LiveCell(Value pointer) {
    if (pointer.kind != ValueKind::Pointer || pointer.index >= MAX_CELLS) return nullptr;
    PointerCell& cell = m_cells[pointer.index];
    return cell.alive && cell.generation == pointer.aux ? &cell : nullptr;
}

const PointerCell* ValueArena::LiveCell(Value pointer) const {
    if (pointer.kind != ValueKind::Pointer || pointer.index >= MAX_CELLS) return nullptr;
    const PointerCell& cell = m_cells[pointer.index];
    return cell.alive && cell.generation == pointer.aux ? &cell : nullptr;
}

void ValueArena::FreeCell(std::size_t index) {
    if (index >= MAX_CELLS) return;
    PointerCell& cell = m_cells[index];
    const std::uint16_t generation = cell.generation;
    cell = PointerCell{};
    cell.generation = static_cast<std::uint16_t>(generation + 1 == 0 ? 1 : generation + 1);
}

std::size_t ValueArena::LiveCellCount() const {
    std::size_t count = 0;
    for (const PointerCell& cell : m_cells) {
        if (cell.alive) ++count;
    }
    return count;
}

// ============================================================================
// RECUPERATION
// ============================================================================

void ValueArena::MarkBegin() {
    for (bool& live : m_text_live) live = false;
    for (bool& live : m_list_live) live = false;
    for (bool& live : m_table_live) live = false;
    for (bool& live : m_object_live) live = false;
    m_text_live[0] = true;  // le texte vide reste toujours a l'index 0
    m_mapped_texts = 0;
    m_mapped_lists = 0;
    m_mapped_tables = 0;
    m_mapped_objects = 0;
    for (PointerCell& cell : m_cells) cell.reached = false;
}

void ValueArena::MarkText(TextId text) {
    if (text < m_text_count) m_text_live[text] = true;
}

void ValueArena::Mark(Value value) {
    switch (value.kind) {
    case ValueKind::Text:
        MarkText(value.index);
        break;
    case ValueKind::List:
        if (value.index < m_list_count) m_list_live[value.index] = true;
        break;
    case ValueKind::Table:
        if (value.index < m_table_count) m_table_live[value.index] = true;
        break;
    case ValueKind::Object:
    case ValueKind::Super:
        if (value.index < m_object_count) m_object_live[value.index] = true;
        break;
    case ValueKind::NativeMethod:
        MarkText(value.aux);
        break;
    case ValueKind::Pointer: {
        // Un pointeur faible ne retient pas sa cible : c'est sa raison d'etre.
        if (value.Pointee() == PointerKind::Weak) break;
        PointerCell* cell = LiveCell(value);
        if (cell != nullptr && !cell->reached) {
            cell->reached = true;
            Mark(cell->target);
        }
        break;
    }
    default:
        break;
    }
}

void ValueArena::Compact() {
    Propagate();
    CompactMarked();
}

void ValueArena::Propagate() {
    // Propagation : un conteneur vivant rend vivant tout ce qu'il contient.
    // Point fixe simple, l'arena ne compte que quelques centaines d'entrees.
    bool list_scanned[MAX_LIST]{};
    bool table_scanned[MAX_TABLE]{};
    bool object_scanned[MAX_OBJECT]{};
    bool changed = true;
    while (changed) {
        changed = false;
        for (std::uint16_t index = 0; index < m_list_count; ++index) {
            if (!m_list_live[index] || list_scanned[index]) continue;
            list_scanned[index] = true;
            changed = true;
            for (std::uint8_t item = 0; item < m_lists[index].count; ++item) Mark(m_lists[index].items[item]);
        }
        for (std::uint16_t index = 0; index < m_table_count; ++index) {
            if (!m_table_live[index] || table_scanned[index]) continue;
            table_scanned[index] = true;
            changed = true;
            for (std::uint8_t entry = 0; entry < m_tables[index].count; ++entry) {
                Mark(m_tables[index].entries[entry].value);
            }
        }
        for (std::uint16_t index = 0; index < m_object_count; ++index) {
            if (!m_object_live[index] || object_scanned[index]) continue;
            object_scanned[index] = true;
            changed = true;
            for (std::uint8_t field = 0; field < m_objects[index].field_count; ++field) {
                Mark(m_objects[index].fields[field].value);
            }
        }
    }
}

void ValueArena::CompactMarked() {
    // Tassement : l'ordre est conserve, chaque survivant descend.
    std::uint16_t next = 0;
    for (std::uint16_t index = 0; index < m_text_count; ++index) {
        if (!m_text_live[index]) continue;
        m_text_map[index] = next;
        if (next != index) m_texts[next] = m_texts[index];
        ++next;
    }
    m_mapped_texts = m_text_count;
    m_text_count = next;

    next = 0;
    for (std::uint16_t index = 0; index < m_list_count; ++index) {
        if (!m_list_live[index]) continue;
        m_list_map[index] = next;
        if (next != index) m_lists[next] = m_lists[index];
        ++next;
    }
    for (std::uint16_t index = next; index < m_list_count; ++index) {
        m_lists[index].used = false;
        m_lists[index].count = 0;
    }
    m_mapped_lists = m_list_count;
    m_list_count = next;

    next = 0;
    for (std::uint16_t index = 0; index < m_table_count; ++index) {
        if (!m_table_live[index]) continue;
        m_table_map[index] = next;
        if (next != index) m_tables[next] = m_tables[index];
        ++next;
    }
    for (std::uint16_t index = next; index < m_table_count; ++index) m_tables[index] = TableNode{};
    m_mapped_tables = m_table_count;
    m_table_count = next;

    next = 0;
    for (std::uint16_t index = 0; index < m_object_count; ++index) {
        if (!m_object_live[index]) continue;
        m_object_map[index] = next;
        if (next != index) m_objects[next] = m_objects[index];
        ++next;
    }
    m_mapped_objects = m_object_count;
    m_object_count = next;

    // References internes des survivants.
    for (std::uint16_t index = 0; index < m_list_count; ++index) {
        for (std::uint8_t item = 0; item < m_lists[index].count; ++item) {
            m_lists[index].items[item] = Relocate(m_lists[index].items[item]);
        }
    }
    for (std::uint16_t index = 0; index < m_table_count; ++index) {
        for (std::uint8_t entry = 0; entry < m_tables[index].count; ++entry) {
            m_tables[index].entries[entry].value = Relocate(m_tables[index].entries[entry].value);
        }
    }
    for (std::uint16_t index = 0; index < m_object_count; ++index) {
        for (std::uint8_t field = 0; field < m_objects[index].field_count; ++field) {
            m_objects[index].fields[field].value = Relocate(m_objects[index].fields[field].value);
        }
    }
    // Les cellules ne bougent pas, leurs cibles si. Une cellule vivante non
    // atteinte a ete finalisee par l'interpreteur avant ce tassement.
    for (PointerCell& cell : m_cells) {
        if (cell.alive) cell.target = Relocate(cell.target);
    }
}

TextId ValueArena::RelocateText(TextId text) const {
    if (text >= m_mapped_texts || !m_text_live[text]) return 0;
    return m_text_map[text];
}

Value ValueArena::Relocate(Value value) const {
    switch (value.kind) {
    case ValueKind::Text:
        value.index = RelocateText(value.index);
        break;
    case ValueKind::List:
        if (value.index < m_mapped_lists && m_list_live[value.index]) value.index = m_list_map[value.index];
        break;
    case ValueKind::Table:
        if (value.index < m_mapped_tables && m_table_live[value.index]) value.index = m_table_map[value.index];
        break;
    case ValueKind::Object:
    case ValueKind::Super:
        if (value.index < m_mapped_objects && m_object_live[value.index]) value.index = m_object_map[value.index];
        break;
    case ValueKind::NativeMethod:
        value.aux = RelocateText(value.aux);
        break;
    default:
        break;
    }
    return value;
}

void ValueArena::ForEachStoredValue(void (*visit)(void* context, Value& value), void* context) {
    for (std::uint16_t index = 0; index < m_list_count; ++index) {
        for (std::uint8_t item = 0; item < m_lists[index].count; ++item) visit(context, m_lists[index].items[item]);
    }
    for (std::uint16_t index = 0; index < m_table_count; ++index) {
        for (std::uint8_t entry = 0; entry < m_tables[index].count; ++entry) {
            visit(context, m_tables[index].entries[entry].value);
        }
    }
    for (std::uint16_t index = 0; index < m_object_count; ++index) {
        for (std::uint8_t field = 0; field < m_objects[index].field_count; ++field) {
            visit(context, m_objects[index].fields[field].value);
        }
    }
    for (PointerCell& cell : m_cells) {
        if (cell.alive) visit(context, cell.target);
    }
}

bool ValueArena::MakeText(aura::kernel::lib::StringView text, Value& value) {
    if (m_text_count >= MAX_TEXT) {
        return false;
    }
    TextNode& node = m_texts[m_text_count];
    const std::size_t length =
        text.Size() < TEXT_CAPACITY ? text.Size() : TEXT_CAPACITY;
    for (std::size_t index = 0; index < length; ++index) {
        node.data[index] = text[index];
    }
    node.data[length] = '\0';
    node.length = static_cast<std::uint16_t>(length);
    value = Value::Text(m_text_count++);
    return true;
}

bool ValueArena::MakeList(const Value* items, std::size_t count, Value& value) {
    if (m_list_count >= MAX_LIST) {
        return false;
    }
    if (count > LIST_CAPACITY) {
        return false;
    }
    ListStorage& list = m_lists[m_list_count];
    list.used = true;
    list.count = static_cast<std::uint8_t>(count);
    for (std::size_t index = 0; index < count; ++index) {
        list.items[index] = items[index];
    }
    value = Value::List(m_list_count++);
    return true;
}

bool ValueArena::MakeTable(const TableEntry* entries, std::size_t count,
                           Value& value) {
    if (m_table_count >= MAX_TABLE || count > TableNode::MAX_ENTRIES) {
        return false;
    }
    TableNode& node = m_tables[m_table_count];
    node = TableNode{};
    node.count = static_cast<std::uint8_t>(count);
    for (std::size_t index = 0; index < count; ++index) {
        node.entries[index] = entries[index];
    }
    value = Value::Table(m_table_count++);
    return true;
}

bool ValueArena::MakeObject(std::uint8_t class_index, Value& value) {    if (m_object_count >= MAX_OBJECT) {
        return false;
    }
    ObjectNode& node = m_objects[m_object_count];
    node = ObjectNode{};
    node.class_index = class_index;
    value = Value::Object(m_object_count++);
    return true;
}

aura::kernel::lib::StringView ValueArena::Text(Value value) const {
    if (value.kind != ValueKind::Text || value.index >= m_text_count) {
        return aura::kernel::lib::StringView{};
    }
    const TextNode& node = m_texts[value.index];
    return aura::kernel::lib::StringView{node.data, node.length};
}

ObjectNode& ValueArena::MutableObject(Value value) {
    return m_objects[value.index];
}

const ObjectNode& ValueArena::Object(Value value) const {
    return m_objects[value.index];
}

const TableNode& ValueArena::Table(Value value) const {
    return m_tables[value.index];
}

bool ValueArena::TableGet(Value table, NameId key, Value& value) const {
    if (table.kind != ValueKind::Table || table.index >= m_table_count) {
        return false;
    }
    const TableNode& node = m_tables[table.index];
    for (std::uint8_t index = 0; index < node.count; ++index) {
        if (node.entries[index].key == key) {
            value = node.entries[index].value;
            return true;
        }
    }
    return false;
}

bool ValueArena::TableSet(Value table, NameId key, Value value) {
    if (table.kind != ValueKind::Table || table.index >= m_table_count ||
        key == INVALID_NAME) {
        return false;
    }
    TableNode& node = m_tables[table.index];
    for (std::uint8_t index = 0; index < node.count; ++index) {
        if (node.entries[index].key == key) {
            node.entries[index].value = value;
            return true;
        }
    }
    if (node.count >= TableNode::MAX_ENTRIES) {
        return false;
    }
    node.entries[node.count++] = TableEntry{key, value};
    return true;
}

std::size_t ValueArena::TableCount(Value table) const {
    if (table.kind != ValueKind::Table || table.index >= m_table_count) {
        return 0;
    }
    return m_tables[table.index].count;
}

TableEntry ValueArena::TableAt(Value table, std::size_t index) const {
    if (table.kind != ValueKind::Table || table.index >= m_table_count) {
        return TableEntry{};
    }
    const TableNode& node = m_tables[table.index];
    return index < node.count ? node.entries[index] : TableEntry{};
}

bool ValueArena::Push(Value list, Value item) {
    if (list.kind != ValueKind::List || list.index >= m_list_count) {
        return false;
    }
    ListStorage& storage = m_lists[list.index];
    if (storage.count >= LIST_CAPACITY) {
        return false;
    }
    storage.items[storage.count++] = item;
    return true;
}

bool ValueArena::Set(Value list, std::size_t index, Value item) {
    if (list.kind != ValueKind::List || list.index >= m_list_count) {
        return false;
    }
    ListStorage& storage = m_lists[list.index];
    if (index >= storage.count) {
        return false;
    }
    storage.items[index] = item;
    return true;
}

Value ValueArena::At(Value list, std::size_t index) const {
    if (list.kind != ValueKind::List || list.index >= m_list_count) {
        return Value::Nil();
    }
    const ListStorage& storage = m_lists[list.index];
    return index < storage.count ? storage.items[index] : Value::Nil();
}

std::size_t ValueArena::Count(Value list) const {
    if (list.kind != ValueKind::List || list.index >= m_list_count) {
        return 0;
    }
    return m_lists[list.index].count;
}

// ============================================================================
// CONVERSIONS
// ============================================================================

bool Describe(const ValueArena& arena, const NamePool& names, Value value,
              aura::kernel::lib::BasicText<256>& output) {
    output.Clear();
    switch (value.kind) {
    case ValueKind::Nil:
        output.Append("nil");
        return true;
    case ValueKind::Bool:
        output.Append(value.number != 0 ? "true" : "false");
        return true;
    case ValueKind::Int:
        output.AppendSigned(value.number);
        return true;
    case ValueKind::Text:
        output.Append(arena.Text(value));
        return true;
    case ValueKind::List: {
        output.Append('[');
        const std::size_t count = arena.Count(value);
        for (std::size_t index = 0; index < count; ++index) {
            if (index != 0) {
                output.Append(", ");
            }
            aura::kernel::lib::BasicText<256> item;
            (void)Describe(arena, names, arena.At(value, index), item);
            output.Append(item.View());
            if (output.Size() > 220) {
                output.Append("...");
                break;
            }
        }
        output.Append(']');
        return true;
    }
    case ValueKind::Table: {
        aura::kernel::lib::StringView item_name;
        if (EnumItemName(arena, value, item_name)) {
            output.Append(item_name);
            return true;
        }
        output.Append('{');
        const std::size_t count = arena.TableCount(value);
        for (std::size_t index = 0; index < count; ++index) {
            if (index != 0) {
                output.Append(", ");
            }
            const TableEntry entry = arena.TableAt(value, index);
            output.Append(names.At(entry.key));
            output.Append(": ");
            aura::kernel::lib::BasicText<256> item;
            (void)Describe(arena, names, entry.value, item);
            output.Append(item.View());
            if (output.Size() > 220) {
                output.Append("...");
                break;
            }
        }
        output.Append('}');
        return true;
    }
    case ValueKind::Object:
        output.Append("<object #");
        output.AppendUnsigned(value.index);
        output.Append('>');
        return true;
    case ValueKind::Super:
        output.Append("<super #");
        output.AppendUnsigned(value.index);
        output.Append('>');
        return true;
    case ValueKind::Function:
        output.Append("<function #");
        output.AppendUnsigned(value.index);
        output.Append('>');
        return true;
    case ValueKind::Class:
        output.Append("<class #");
        output.AppendUnsigned(value.index);
        output.Append('>');
        return true;
    case ValueKind::Namespace:
        output.Append('<');
        output.Append(NamespaceName(value.Native()));
        output.Append('>');
        return true;
    case ValueKind::Builtin:
        output.Append("<builtin #");
        output.AppendUnsigned(value.index);
        output.Append('>');
        return true;
    case ValueKind::NativeMethod:
        output.Append('<');
        output.Append(NamespaceName(value.Native()));
        output.Append('.');
        output.Append(arena.Text(Value::Text(value.aux)));
        output.Append('>');
        return true;
    case ValueKind::Pointer: {
        static constexpr const char* NAMES[4] = {"own", "share", "weak", "ref"};
        output.Append('<');
        output.Append(NAMES[static_cast<std::size_t>(value.Pointee())]);
        output.Append(" #");
        output.AppendUnsigned(value.index);
        const PointerCell* cell = arena.LiveCell(value);
        if (cell == nullptr) {
            output.Append(value.Pointee() == PointerKind::Weak ? " expire" : " libere");
        } else {
            output.Append(" -> ");
            aura::kernel::lib::BasicText<256> target;
            (void)Describe(arena, names, cell->target, target);
            output.Append(target.View());
        }
        output.Append('>');
        return true;
    }
    default:
        if (IsNumberKind(value.kind)) {
            FormatNumber(value, output);
            return true;
        }
        break;
    }
    return false;
}

bool EnumItemName(const ValueArena& arena, Value value, aura::kernel::lib::StringView& name) {
    // Valeur construite par l'interpreteur : {ordinal, value, name}.
    if (value.kind != ValueKind::Table || value.aux != Value::ENUM_TEXT_ITEM || arena.TableCount(value) < 3) {
        return false;
    }
    const Value text = arena.TableAt(value, 2).value;
    if (text.kind != ValueKind::Text) return false;
    name = arena.Text(text);
    return true;
}

bool ValuesEqual(const ValueArena& arena, Value left, Value right) {
    if (left.kind == ValueKind::Int && right.kind == ValueKind::Int) {
        return left.number == right.number;
    }
    if (IsNumberKind(left.kind) && IsNumberKind(right.kind)) {
        // Egalite mathematique entre types numeriques : `1 == 1.0`.
        return NumbersEqual(left, right);
    }
    if (left.kind != right.kind) {
        // `Couleur.Rouge == "Rouge"` pour un `@text enum`.
        aura::kernel::lib::StringView name;
        if (left.kind == ValueKind::Text && EnumItemName(arena, right, name)) return arena.Text(left) == name;
        if (right.kind == ValueKind::Text && EnumItemName(arena, left, name)) return arena.Text(right) == name;
        return false;
    }
    switch (left.kind) {
    case ValueKind::Nil:
        return true;
    case ValueKind::Bool:
    case ValueKind::Int:
        return left.number == right.number;
    case ValueKind::Text:
        return arena.Text(left) == arena.Text(right);
    case ValueKind::List: {
        const std::size_t left_count = arena.Count(left);
        if (left_count != arena.Count(right)) {
            return false;
        }
        for (std::size_t index = 0; index < left_count; ++index) {
            if (!ValuesEqual(arena, arena.At(left, index), arena.At(right, index))) {
                return false;
            }
        }
        return true;
    }
    case ValueKind::Table:
        return left.index == right.index;
    case ValueKind::Pointer:
        // Meme cellule, meme vie : la nature (own, ref...) n'importe pas.
        return left.index == right.index && left.aux == right.aux;
    default:
        return left.index == right.index;
    }
}

bool Truthy(const ValueArena& arena, Value value) {
    switch (value.kind) {
    case ValueKind::Nil:
        return false;
    case ValueKind::Bool:
        return value.number != 0;
    case ValueKind::Int:
        return value.number != 0;
    case ValueKind::Text:
        return !arena.Text(value).Empty();
    case ValueKind::List:
        return arena.Count(value) != 0;
    case ValueKind::Table:
        return arena.TableCount(value) != 0;
    case ValueKind::Pointer:
        return arena.LiveCell(value) != nullptr;
    default:
        return IsNumberKind(value.kind) ? NumberTruthy(value) : true;
    }
}

} /* namespace aura::shell::lang */
