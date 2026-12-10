#include "shell/lang/value.hpp"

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

bool ParseNamespace(core::StringView name, NativeNamespace& value) {
    for (const NamespaceEntry& entry : NAMESPACES) {
        if (name == core::StringView{entry.name}) {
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
    }
    return "?";
}

// ============================================================================
// NOMS
// ============================================================================

NameId NamePool::Intern(core::StringView name) {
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

NameId NamePool::Find(core::StringView name) const {
    for (NameId index = 0; index < m_count; ++index) {
        if (core::StringView{m_names[index]} == name) {
            return index;
        }
    }
    return INVALID_NAME;
}

core::StringView NamePool::At(NameId name) const {
    if (name >= m_count) {
        return core::StringView{};
    }
    return core::StringView{m_names[name]};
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
}

bool ValueArena::MakeText(core::StringView text, Value& value) {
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

core::StringView ValueArena::Text(Value value) const {
    if (value.kind != ValueKind::Text || value.index >= m_text_count) {
        return core::StringView{};
    }
    const TextNode& node = m_texts[value.index];
    return core::StringView{node.data, node.length};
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
              core::BasicText<256>& output) {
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
            core::BasicText<256> item;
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
        output.Append('{');
        const std::size_t count = arena.TableCount(value);
        for (std::size_t index = 0; index < count; ++index) {
            if (index != 0) {
                output.Append(", ");
            }
            const TableEntry entry = arena.TableAt(value, index);
            output.Append(names.At(entry.key));
            output.Append(": ");
            core::BasicText<256> item;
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
    }
    return false;
}

bool ValuesEqual(const ValueArena& arena, Value left, Value right) {
    if (left.kind != right.kind) {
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
    default:
        return true;
    }
}

} /* namespace aura::shell::lang */
