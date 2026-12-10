#include "shell/lang/interpreter.hpp"

#include "shell/lang/parser.hpp"

namespace aura::shell::lang {

namespace {

    [[nodiscard]] bool TextContains(core::StringView haystack, core::StringView needle) {
        if (needle.Empty()) {
            return true;
        }
        if (needle.Size() > haystack.Size()) {
            return false;
        }
        for (std::size_t index = 0; index + needle.Size() <= haystack.Size(); ++index) {
            bool match = true;
            for (std::size_t part = 0; part < needle.Size(); ++part) {
                if (haystack[index + part] != needle[part]) {
                    match = false;
                    break;
                }
            }
            if (match) {
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] int CompareText(core::StringView left, core::StringView right) {
        const std::size_t common = left.Size() < right.Size() ? left.Size() : right.Size();
        for (std::size_t index = 0; index < common; ++index) {
            if (left[index] < right[index]) return -1;
            if (left[index] > right[index]) return 1;
        }
        if (left.Size() < right.Size()) return -1;
        if (left.Size() > right.Size()) return 1;
        return 0;
    }

    struct BuiltinEntry {
        const char* name;
        Builtin value;
    };

    constexpr BuiltinEntry BUILTINS[] = {
        {"echo", Builtin::Echo},
        {"print", Builtin::Echo},
        {"count", Builtin::Count},
        {"len", Builtin::Length},
        {"length", Builtin::Length},
        {"str", Builtin::Str},
        {"int", Builtin::Int},
        {"type", Builtin::Type},
        {"range", Builtin::Range},
        {"help", Builtin::Help},
        {"assert", Builtin::Assert},
        {"keys", Builtin::Keys},
        {"values", Builtin::Values},
        {"has", Builtin::Has},
        {"join", Builtin::Join},
        {"format", Builtin::Format},
    };

} /* namespace */

Interpreter::Interpreter() : m_lexer(core::StringView{}, m_names) {
    Reset();
}

void Interpreter::Reset() {
    m_names.Reset();
    m_nodes.Reset();
    m_values.Reset();
    m_function_count = 0;
    m_class_count = 0;
    m_global_count = 0;
    m_frame_count = 0;
    m_pipeline = Value::Nil();
    m_has_pipeline = false;
    m_pipeline_target = INVALID_NODE;
    m_pipeline_name = m_names.Intern("_");
    m_return_value = Value::Nil();
    m_last_result = Value::Nil();
    m_steps = 0;
    m_failed = false;
    m_failure_line = 0;
    for (auto& function : m_functions) {
        function.used = false;
    }
    for (auto& klass : m_classes) {
        klass.used = false;
    }
}

void Interpreter::SetError(std::uint16_t line, const char* message) {
    if (m_failed) {
        return;
    }
    m_failed = true;
    m_failure_line = line;
    if (m_error == nullptr) {
        return;
    }
    m_error->Clear();
    if (line != 0) {
        m_error->Append("ligne ");
        m_error->AppendUnsigned(line);
        m_error->Append(": ");
    }
    m_error->Append(message != nullptr ? message : "erreur inconnue");
}

bool Interpreter::Fail(NodeId node, const char* message) {
    SetError(m_nodes.Valid(node) ? m_nodes.At(node).line : 0, message);
    return false;
}

bool Interpreter::Fail(const char* message) {
    SetError(0, message);
    return false;
}

bool Interpreter::Step() {
    if (m_failed) {
        return false;
    }
    ++m_steps;
    if (m_steps > STEP_BUDGET) {
        return Fail("budget d'execution depasse (boucle infinie ?)");
    }
    return true;
}

bool Interpreter::Execute(core::StringView source, core::Text& output,
                          core::Text& error) {
    output.Clear();
    error.Clear();
    m_output = &output;
    m_error = &error;
    m_failed = false;
    m_failure_line = 0;
    m_steps = 0;
    m_last_result = Value::Nil();
    m_frame_count = 0;
    m_has_pipeline = false;
    m_pipeline_target = INVALID_NODE;

    m_lexer.Reset(source);
    if (!m_lexer.Scan()) {
        SetError(m_lexer.ErrorLine(), m_lexer.Error().CStr());
        return false;
    }

    Parser parser(m_lexer, m_nodes, m_names, m_values);
    NodeId program = INVALID_NODE;
    if (!parser.Parse(program)) {
        SetError(parser.ErrorLine(), parser.Error().CStr());
        return false;
    }

    Flow flow = Flow::Normal;
    if (!ExecuteList(program, flow)) {
        return false;
    }
    return !m_failed;
}

void Interpreter::PushFrame() {
    if (m_frame_count < MAX_FRAMES) {
        m_frames[m_frame_count] = Frame{};
        ++m_frame_count;
    }
}

void Interpreter::PopFrame() {
    if (m_frame_count != 0) {
        --m_frame_count;
        m_frames[m_frame_count] = Frame{};
    }
}

bool Interpreter::Bind(NameId name, Value value, bool constant) {
    if (m_frame_count != 0) {
        Frame& frame = m_frames[m_frame_count - 1];
        for (std::uint8_t index = 0; index < frame.count; ++index) {
            if (frame.bindings[index].name == name) {
                if (frame.bindings[index].constant && !constant) {
                    return false;
                }
                frame.bindings[index].value = value;
                frame.bindings[index].constant =
                    frame.bindings[index].constant || constant;
                return true;
            }
        }
        if (frame.count >= MAX_BINDINGS) {
            return false;
        }
        frame.bindings[frame.count++] = Binding{name, value, constant};
        return true;
    }

    for (std::uint8_t index = 0; index < m_global_count; ++index) {
        if (m_globals[index].name == name) {
            if (m_globals[index].constant && !constant) {
                return false;
            }
            m_globals[index].value = value;
            m_globals[index].constant =
                m_globals[index].constant || constant;
            return true;
        }
    }
    if (m_global_count >= MAX_GLOBALS) {
        return false;
    }
    m_globals[m_global_count++] = Binding{name, value, constant};
    return true;
}

bool Interpreter::IsConstant(NameId name) const {
    for (std::uint8_t frame_index = m_frame_count; frame_index != 0; --frame_index) {
        const Frame& frame = m_frames[frame_index - 1];
        for (std::uint8_t index = 0; index < frame.count; ++index) {
            if (frame.bindings[index].name == name) {
                return frame.bindings[index].constant;
            }
        }
    }
    for (std::uint8_t index = 0; index < m_global_count; ++index) {
        if (m_globals[index].name == name) {
            return m_globals[index].constant;
        }
    }
    return false;
}

bool Interpreter::Assign(NameId name, Value value) {
    for (std::uint8_t frame_index = m_frame_count; frame_index != 0; --frame_index) {
        Frame& frame = m_frames[frame_index - 1];
        for (std::uint8_t index = 0; index < frame.count; ++index) {
            if (frame.bindings[index].name == name) {
                if (frame.bindings[index].constant) {
                    return false;
                }
                frame.bindings[index].value = value;
                return true;
            }
        }
    }
    for (std::uint8_t index = 0; index < m_global_count; ++index) {
        if (m_globals[index].name == name) {
            if (m_globals[index].constant) {
                return false;
            }
            m_globals[index].value = value;
            return true;
        }
    }

    // Un champ de `this` se comporte comme une variable locale de methode.
    const NameId self_name = m_names.Find("this");
    if (self_name != INVALID_NAME) {
        Value self;
        if (Lookup(self_name, self)) {
            if (self.kind == ValueKind::Object) {
                ObjectNode& object = m_values.MutableObject(self);
                for (std::uint8_t index = 0; index < object.field_count; ++index) {
                    if (object.fields[index].name == name) {
                        object.fields[index].value = value;
                        return true;
                    }
                }
            }
        }
    }

    return Bind(name, value);
}

bool Interpreter::Lookup(NameId name, Value& value) const {
    for (std::uint8_t frame_index = m_frame_count; frame_index != 0; --frame_index) {
        const Frame& frame = m_frames[frame_index - 1];
        for (std::uint8_t index = 0; index < frame.count; ++index) {
            if (frame.bindings[index].name == name) {
                value = frame.bindings[index].value;
                return true;
            }
        }
    }
    for (std::uint8_t index = 0; index < m_global_count; ++index) {
        if (m_globals[index].name == name) {
            value = m_globals[index].value;
            return true;
        }
    }

    if (name == m_pipeline_name && m_has_pipeline) {
        value = m_pipeline;
        return true;
    }

    const core::StringView text = m_names.At(name);
    NativeNamespace native = NativeNamespace::None;
    if (ParseNamespace(text, native)) {
        value = Value::Namespace(native);
        return true;
    }
    for (const BuiltinEntry& entry : BUILTINS) {
        if (text == core::StringView{entry.name}) {
            value = Value::Builtin(entry.value);
            return true;
        }
    }

    // Champ d'un objet courant, sans `this.` explicite.
    const NameId self_name = m_names.Find("this");
    if (self_name != INVALID_NAME) {
        Value self;
        for (std::uint8_t frame_index = m_frame_count; frame_index != 0; --frame_index) {
            const Frame& frame = m_frames[frame_index - 1];
            bool found = false;
            for (std::uint8_t index = 0; index < frame.count; ++index) {
                if (frame.bindings[index].name == self_name) {
                    self = frame.bindings[index].value;
                    found = true;
                    break;
                }
            }
            if (found && self.kind == ValueKind::Object) {
                const ObjectNode& object = m_values.Object(self);
                for (std::uint8_t index = 0; index < object.field_count; ++index) {
                    if (object.fields[index].name == name) {
                        value = object.fields[index].value;
                        return true;
                    }
                }
            }
        }
    }
    return false;
}

// ============================================================================
// INSTRUCTIONS
// ============================================================================

bool Interpreter::ExecuteList(NodeId first, Flow& flow) {
    NodeId current = first;
    while (current != INVALID_NODE && !m_failed) {
        if (!ExecuteNode(current, flow)) {
            return false;
        }
        if (flow == Flow::Return || flow == Flow::Break ||
            flow == Flow::Continue) {
            return true;
        }
        current = m_nodes.At(current).next;
    }
    return !m_failed;
}

bool Interpreter::ExecuteBlock(NodeId first, Flow& flow) {
    return ExecuteList(first, flow);
}

bool Interpreter::ExecuteNode(NodeId node, Flow& flow) {
    if (!Step()) {
        return false;
    }
    const Node& statement = m_nodes.At(node);
    switch (statement.kind) {
    case NodeKind::Expression: {
        Value value;
        if (!Evaluate(statement.a, value)) {
            return false;
        }
        m_last_result = value;
        return true;
    }
    case NodeKind::Let: {
        Value value;
        if (!Evaluate(statement.a, value)) {
            return false;
        }
        if (!Bind(statement.name, value, statement.c != 0)) {
            return Fail(node, statement.c != 0
                                  ? "constante deja definie ou trop de variables"
                                  : "trop de variables locales");
        }
        return true;
    }
    case NodeKind::If: {
        Value condition;
        if (!Evaluate(statement.a, condition)) {
            return false;
        }
        if (Truthy(m_values, condition)) {
            return ExecuteList(statement.b, flow);
        }
        return statement.c != INVALID_NODE ? ExecuteList(statement.c, flow) : true;
    }
    case NodeKind::While: {
        for (;;) {
            Value condition;
            if (!Evaluate(statement.a, condition)) {
                return false;
            }
            if (!Truthy(m_values, condition)) {
                return true;
            }
            Flow inner = Flow::Normal;
            if (!ExecuteList(statement.b, inner)) {
                return false;
            }
            if (inner == Flow::Return) {
                flow = Flow::Return;
                return true;
            }
            if (inner == Flow::Break) {
                return true;
            }
        }
    }
    case NodeKind::ForIn: {
        Value iterable;
        if (!Evaluate(statement.a, iterable)) {
            return false;
        }
        if (iterable.kind == ValueKind::Nil) {
            return true;
        }
        if (iterable.kind != ValueKind::List && iterable.kind != ValueKind::Text) {
            return Fail(node, "for attend une liste ou un texte");
        }
        const std::size_t count = iterable.kind == ValueKind::List
                                      ? m_values.Count(iterable)
                                      : m_values.Text(iterable).Size();
        const core::StringView text =
            iterable.kind == ValueKind::Text ? m_values.Text(iterable)
                                             : core::StringView{};
        for (std::size_t index = 0; index < count; ++index) {
            Value item;
            if (iterable.kind == ValueKind::List) {
                item = m_values.At(iterable, index);
            } else if (!MakeText(text.Sub(index, 1), item)) {
                return Fail(node, "arena de textes pleine");
            }
            if (!Bind(statement.name, item)) {
                return Fail(node, "variable de boucle impossible");
            }
            Flow inner = Flow::Normal;
            if (!ExecuteList(statement.b, inner)) {
                return false;
            }
            if (inner == Flow::Return) {
                flow = Flow::Return;
                return true;
            }
            if (inner == Flow::Break) {
                return true;
            }
        }
        return true;
    }
    case NodeKind::DoWhile: {
        for (;;) {
            Flow inner = Flow::Normal;
            if (!ExecuteList(statement.a, inner)) {
                return false;
            }
            if (inner == Flow::Return) {
                flow = Flow::Return;
                return true;
            }
            if (inner == Flow::Break) {
                return true;
            }
            Value condition;
            if (!Evaluate(statement.b, condition)) {
                return false;
            }
            if (!Truthy(m_values, condition)) {
                return true;
            }
        }
    }
    case NodeKind::Switch: {
        Value subject;
        if (!Evaluate(statement.a, subject)) {
            return false;
        }
        NodeId current = statement.b;
        while (current != INVALID_NODE) {
            const Node& item = m_nodes.At(current);
            Value candidate;
            if (!Evaluate(item.a, candidate)) {
                return false;
            }
            if (ValuesEqual(m_values, subject, candidate)) {
                Flow inner = Flow::Normal;
                if (!ExecuteList(item.b, inner)) {
                    return false;
                }
                if (inner == Flow::Return) {
                    flow = Flow::Return;
                } else if (inner == Flow::Break || inner == Flow::Continue) {
                    // Un switch n'a pas de fallthrough : un break/continue
                    // trouvé dans un case s'adresse donc à la boucle englobante.
                    flow = inner;
                }
                return true;
            }
            current = item.next;
        }
        return true;
    }
    case NodeKind::Case:
        return Fail(node, "case hors d'un switch");
    case NodeKind::NamespaceDecl: {
        Value table;
        if (!Lookup(statement.name, table)) {
            if (!m_values.MakeTable(nullptr, 0, table) ||
                !Bind(statement.name, table)) {
                return Fail(node, "namespace impossible");
            }
        }
        if (table.kind != ValueKind::Table) {
            return Fail(node, "namespace en conflit avec une valeur");
        }
        PushFrame();
        for (std::size_t index = 0; index < m_values.TableCount(table); ++index) {
            const TableEntry entry = m_values.TableAt(table, index);
            if (!Bind(entry.key, entry.value)) {
                PopFrame();
                return Fail(node, "namespace trop grand");
            }
        }
        Flow inner = Flow::Normal;
        if (!ExecuteList(statement.a, inner)) {
            PopFrame();
            return false;
        }
        Frame& frame = m_frames[m_frame_count - 1];
        for (std::uint8_t index = 0; index < frame.count; ++index) {
            if (!m_values.TableSet(table, frame.bindings[index].name,
                                   frame.bindings[index].value)) {
                PopFrame();
                return Fail(node, "table de namespace pleine");
            }
        }
        PopFrame();
        return true;
    }
    case NodeKind::EnumDecl: {
        Value table;
        if (!m_values.MakeTable(nullptr, 0, table)) {
            return Fail(node, "arena de tables pleine");
        }
        const NameId ordinal_name = m_names.Intern("ordinal");
        const NameId value_name = m_names.Intern("value");
        const NameId name_name = m_names.Intern("name");
        const NameId values_name = m_names.Intern("values");
        Value values[ValueArena::LIST_CAPACITY]{};
        std::size_t value_count = 0;
        std::int64_t next = 0;
        NodeId current = statement.a;
        while (current != INVALID_NODE) {
            const Node& item = m_nodes.At(current);
            std::int64_t ordinal = static_cast<std::int64_t>(value_count);
            std::int64_t value = next;
            if (item.a != INVALID_NODE) {
                Value explicit_value;
                if (!Evaluate(item.a, explicit_value) ||
                    explicit_value.kind != ValueKind::Int) {
                    return Fail(current, "valeur d'enum entiere attendue");
                }
                value = explicit_value.number;
            }
            Value member;
            TableEntry entries[3]{};
            entries[0] = TableEntry{ordinal_name, Value::Int(ordinal)};
            entries[1] = TableEntry{value_name, Value::Int(value)};
            if (!MakeText(m_names.At(item.name), entries[2].value)) {
                return Fail(current, "arena de textes pleine");
            }
            entries[2].key = name_name;
            if (!m_values.MakeTable(entries, 3, member) ||
                !m_values.TableSet(table, item.name, member) ||
                value_count >= ValueArena::LIST_CAPACITY) {
                return Fail(current, "enum trop grand");
            }
            values[value_count++] = member;
            next = value + 1;
            current = item.next;
        }
        Value value_list;
        if (!m_values.MakeList(values, value_count, value_list) ||
            !m_values.TableSet(table, values_name, value_list) ||
            !Bind(statement.name, table)) {
            return Fail(node, "enum impossible");
        }
        return true;
    }
    case NodeKind::Break:
        flow = Flow::Break;
        return true;
    case NodeKind::Continue:
        flow = Flow::Continue;
        return true;
    case NodeKind::Return: {
        Value value = Value::Nil();
        if (statement.a != INVALID_NODE && !Evaluate(statement.a, value)) {
            return false;
        }
        m_return_value = value;
        flow = Flow::Return;
        return true;
    }
    case NodeKind::Block:
        return ExecuteList(statement.a, flow);
    case NodeKind::FunctionDecl: {
        std::uint16_t function = 0;
        if (!DefineFunction(node, function)) {
            return false;
        }
        if (!Bind(statement.name, Value::Function(function))) {
            return Fail(node, "trop de variables globales");
        }
        return true;
    }
    case NodeKind::ClassDecl:
        return DefineClass(node);
    default:
        return Fail(node, "instruction inattendue");
    }
}

// ============================================================================
// DEFINITIONS
// ============================================================================

bool Interpreter::DefineFunction(NodeId node, std::uint16_t& index) {
    const Node& declaration = m_nodes.At(node);
    if (m_function_count >= MAX_FUNCTIONS) {
        return Fail(node, "trop de fonctions");
    }
    index = m_function_count++;
    FunctionDefinition& function = m_functions[index];
    function.name = declaration.name;
    function.parameters = declaration.a;
    function.body = declaration.b;
    function.parameter_count = static_cast<std::uint8_t>(declaration.count);
    function.used = true;
    return true;
}

bool Interpreter::DefineClass(NodeId node) {
    const Node& declaration = m_nodes.At(node);

    std::uint16_t class_index = m_class_count;
    for (std::uint16_t index = 0; index < m_class_count; ++index) {
        if (m_classes[index].used && m_classes[index].name == declaration.name) {
            class_index = index;
            break;
        }
    }
    if (class_index == m_class_count) {
        if (m_class_count >= MAX_CLASSES) {
            return Fail(node, "trop de classes");
        }
        ++m_class_count;
    }

    ClassDefinition& klass = m_classes[class_index];
    klass = ClassDefinition{};
    klass.name = declaration.name;
    klass.parent_name = declaration.d;
    klass.used = true;
    klass.parent = -1;
    klass.abstract = declaration.b != 0;

    if (declaration.d != INVALID_NAME) {
        Value parent;
        if (!Lookup(declaration.d, parent) || parent.kind != ValueKind::Class) {
            return Fail(node, "classe parente inconnue");
        }
        klass.parent = static_cast<std::int16_t>(parent.index);
    }

    NodeId member = declaration.a;
    while (member != INVALID_NODE) {
        const Node& item = m_nodes.At(member);
        const bool is_static = item.number != 0;
        if (item.kind == NodeKind::FunctionDecl) {
            std::uint16_t function = 0;
            if (!DefineFunction(member, function)) {
                return false;
            }
            if (is_static) {
                if (klass.static_method_count >= MAX_METHODS) {
                    return Fail(member, "trop de methodes statiques");
                }
                klass.static_methods[klass.static_method_count++] =
                    MethodDefinition{item.name, function};
            } else {
                if (klass.method_count >= MAX_METHODS) {
                    return Fail(member, "trop de methodes dans la classe");
                }
                klass.methods[klass.method_count++] =
                    MethodDefinition{item.name, function};
            }
        } else if (item.kind == NodeKind::Let) {
            if (is_static) {
                if (klass.static_field_count >= MAX_FIELDS) {
                    return Fail(member, "trop de champs statiques");
                }
                Value initial = Value::Nil();
                if (item.a != INVALID_NODE && !Evaluate(item.a, initial)) {
                    return false;
                }
                klass.static_fields[klass.static_field_count++] =
                    ClassDefinition::StaticField{item.name, initial};
            } else {
                if (klass.field_count >= MAX_FIELDS) {
                    return Fail(member, "trop de champs dans la classe");
                }
                klass.fields[klass.field_count++] =
                    FieldDefinition{item.name, item.a};
            }
        } else {
            return Fail(member, "membre de classe invalide");
        }
        member = item.next;
    }

    if (!Bind(declaration.name, Value::Class(class_index))) {
        return Fail(node, "trop de variables globales");
    }
    return true;
}

// ============================================================================
// EXPRESSIONS
// ============================================================================

bool Interpreter::Evaluate(NodeId node, Value& value) {
    if (!Step() || node == INVALID_NODE) {
        return false;
    }
    const Node& expression = m_nodes.At(node);
    switch (expression.kind) {
    case NodeKind::NilLiteral:
        value = Value::Nil();
        return true;
    case NodeKind::BoolLiteral:
        value = Value::Bool(expression.number != 0);
        return true;
    case NodeKind::IntLiteral:
        value = Value::Int(expression.number);
        return true;
    case NodeKind::TextLiteral:
        value = Value::Text(expression.text);
        return true;
    case NodeKind::Variable:
        if (!Lookup(expression.name, value)) {
            core::BasicText<120> message;
            message.Append("variable inconnue : ");
            message.Append(m_names.At(expression.name));
            return Fail(node, message.CStr());
        }
        return true;
    case NodeKind::ListLiteral:
        return EvaluateList(node, value);
    case NodeKind::TableLiteral:
        return EvaluateTable(node, value);
    case NodeKind::Member:
        return EvaluateMember(node, value);
    case NodeKind::Index: {
        Value object;
        Value index;
        if (!Evaluate(expression.a, object) || !Evaluate(expression.b, index)) {
            return false;
        }
        if (object.kind == ValueKind::Table) {
            NameId key = INVALID_NAME;
            if (index.kind == ValueKind::Text) {
                key = m_names.Intern(m_values.Text(index));
            } else if (index.kind == ValueKind::Int) {
                core::BasicText<32> text;
                text.AppendSigned(index.number);
                key = m_names.Intern(text.View());
            }
            if (key == INVALID_NAME || !m_values.TableGet(object, key, value)) {
                value = Value::Nil();
            }
            return true;
        }
        if (index.kind != ValueKind::Int) {
            return Fail(node, "index entier attendu");
        }
        const auto offset = static_cast<std::size_t>(index.number);
        if (object.kind == ValueKind::List) {
            value = m_values.At(object, offset);
            return true;
        }
        if (object.kind == ValueKind::Text) {
            const core::StringView text = m_values.Text(object);
            if (offset >= text.Size()) {
                value = Value::Nil();
                return true;
            }
            return MakeText(text.Sub(offset, 1), value);
        }
        return Fail(node, "valeur non indexable");
    }
    case NodeKind::Call:
        return EvaluateCall(node, value);
    case NodeKind::Unary:
        return EvaluateUnary(node, value);
    case NodeKind::Binary:
        return EvaluateBinary(node, value);
    case NodeKind::Assign:
        return EvaluateAssignment(node, value);
    case NodeKind::Lambda: {
        std::uint16_t function = 0;
        if (!DefineFunction(node, function)) {
            return false;
        }
        value = Value::Function(function);
        return true;
    }
    case NodeKind::NewClass: {
        Value klass;
        if (!Lookup(expression.name, klass) || klass.kind != ValueKind::Class) {
            return Fail(node, "classe inconnue");
        }
        Value arguments[MAX_PARAMS]{};
        std::size_t count = 0;
        if (!EvaluateArguments(expression.b, arguments, MAX_PARAMS, count)) {
            return false;
        }
        return CallClass(klass.index, arguments, count, value);
    }
    default:
        return Fail(node, "expression inattendue");
    }
}

bool Interpreter::EvaluateMember(NodeId node, Value& value) {
    const Node& member = m_nodes.At(node);
    Value object;
    if (!Evaluate(member.a, object)) {
        return false;
    }
    const core::StringView name = m_names.At(member.name);

    if (object.kind == ValueKind::Namespace) {
        Value method_name;
        if (!MakeText(name, method_name)) {
            return Fail(node, "arena de textes pleine");
        }
        value = Value::NativeMethod(object.Native(), method_name.index);
        return true;
    }
    if (object.kind == ValueKind::Object) {
        const ObjectNode& instance = m_values.Object(object);
        for (std::uint8_t index = 0; index < instance.field_count; ++index) {
            if (instance.fields[index].name == member.name) {
                value = instance.fields[index].value;
                return true;
            }
        }
        value = Value::Nil();
        return true;
    }
    if (object.kind == ValueKind::Table) {
        if (m_values.TableGet(object, member.name, value)) {
            return true;
        }
        value = Value::Nil();
        return true;
    }
    if (object.kind == ValueKind::Class) {
        if (FindStaticField(object.index, member.name, value)) {
            return true;
        }
        std::uint16_t function = 0;
        if (FindStaticMethod(object.index, member.name, function)) {
            value = Value::Function(function);
            return true;
        }
        return Fail(node, "membre statique inconnu");
    }
    if (object.kind == ValueKind::Text && (name == core::StringView{"length"} ||
                                           name == core::StringView{"size"})) {
        value = Value::Int(static_cast<std::int64_t>(m_values.Text(object).Size()));
        return true;
    }
    if (object.kind == ValueKind::List && (name == core::StringView{"length"} ||
                                           name == core::StringView{"size"})) {
        value = Value::Int(static_cast<std::int64_t>(m_values.Count(object)));
        return true;
    }
    return Fail(node, "membre inconnu");
}

bool Interpreter::EvaluateUnary(NodeId node, Value& value) {
    const Node& expression = m_nodes.At(node);
    Value operand;
    if (!Evaluate(expression.a, operand)) {
        return false;
    }
    const auto op = static_cast<TokenType>(expression.c);
    if (op == TokenType::Not) {
        value = Value::Bool(!Truthy(m_values, operand));
        return true;
    }
    if (operand.kind != ValueKind::Int) {
        return Fail(node, "operande entier attendu");
    }
    value = op == TokenType::Minus ? Value::Int(-operand.number) : operand;
    return true;
}

bool Interpreter::EvaluateBinary(NodeId node, Value& value) {    const Node& expression = m_nodes.At(node);
    const auto op = static_cast<TokenType>(expression.c);

    if (op == TokenType::Pipe) {
        Value left;
        if (!Evaluate(expression.a, left)) {
            return false;
        }
        const Value saved_pipeline = m_pipeline;
        const bool saved_has = m_has_pipeline;
        const NodeId saved_target = m_pipeline_target;

        m_pipeline = left;
        m_has_pipeline = true;
        m_pipeline_target = expression.b;
        const bool ok = Evaluate(expression.b, value);

        m_pipeline = saved_pipeline;
        m_has_pipeline = saved_has;
        m_pipeline_target = saved_target;
        return ok;
    }

    Value left;
    if (!Evaluate(expression.a, left)) {
        return false;
    }

    if (op == TokenType::AndBinary) {
        if (!Truthy(m_values, left)) {
            value = Value::Bool(false);
            return true;
        }
        Value right;
        if (!Evaluate(expression.b, right)) {
            return false;
        }
        value = Value::Bool(Truthy(m_values, right));
        return true;
    }
    if (op == TokenType::OrBinary) {
        if (Truthy(m_values, left)) {
            value = Value::Bool(true);
            return true;
        }
        Value right;
        if (!Evaluate(expression.b, right)) {
            return false;
        }
        value = Value::Bool(Truthy(m_values, right));
        return true;
    }

    if (op == TokenType::XorBinary) {
        Value right;
        if (!Evaluate(expression.b, right)) {
            return false;
        }
        if (left.kind == ValueKind::Int && right.kind == ValueKind::Int) {
            value = Value::Int(left.number ^ right.number);
        } else {
            value = Value::Bool(Truthy(m_values, left) !=
                                Truthy(m_values, right));
        }
        return true;
    }

    Value right;
    if (!Evaluate(expression.b, right)) {
        return false;
    }

    if (op == TokenType::Equal || op == TokenType::NotEqual) {
        const bool equal = ValuesEqual(m_values, left, right);
        value = Value::Bool(op == TokenType::Equal ? equal : !equal);
        return true;
    }

    if (op == TokenType::Is || op == TokenType::As) {
        if (right.kind != ValueKind::Class) {
            return Fail(node, "classe attendue a droite de is/as");
        }
        std::uint16_t class_index = 0xFFFFu;
        if (left.kind == ValueKind::Object) {
            class_index = m_values.Object(left).class_index;
        } else if (left.kind == ValueKind::Class) {
            class_index = left.index;
        }
        const bool derived =
            class_index != 0xFFFFu &&
            DerivesFrom(class_index, static_cast<std::uint16_t>(right.index));
        if (op == TokenType::Is) {
            value = Value::Bool(derived);
            return true;
        }
        if (!derived) {
            return Fail(node, "conversion as impossible");
        }
        value = left;
        return true;
    }

    if (op == TokenType::Less || op == TokenType::LessEqual ||
        op == TokenType::Greater || op == TokenType::GreaterEqual) {        int comparison = 0;
        if (left.kind == ValueKind::Int && right.kind == ValueKind::Int) {
            comparison = left.number < right.number ? -1
                                                     : (left.number > right.number ? 1 : 0);
        } else if (left.kind == ValueKind::Text && right.kind == ValueKind::Text) {
            comparison = CompareText(m_values.Text(left), m_values.Text(right));
        } else {
            return Fail(node, "comparaison entre types incompatibles");
        }
        bool result = false;
        switch (op) {
        case TokenType::Less: result = comparison < 0; break;
        case TokenType::LessEqual: result = comparison <= 0; break;
        case TokenType::Greater: result = comparison > 0; break;
        default: result = comparison >= 0; break;
        }
        value = Value::Bool(result);
        return true;
    }

    if (op == TokenType::Concat) {
        Value left_text;
        Value right_text;
        if (!ToText(left, left_text) || !ToText(right, right_text)) {
            return Fail(node, "concatenation impossible");
        }
        core::BasicText<256> text;
        text.Append(m_values.Text(left_text));
        text.Append(m_values.Text(right_text));
        return MakeText(text.View(), value)
                   ? true
                   : Fail(node, "arena de textes pleine");
    }

    if (op == TokenType::PowBinary) {
        if (left.kind != ValueKind::Int || right.kind != ValueKind::Int ||
            right.number < 0) {
            return Fail(node, "puissance entiere positive attendue");
        }
        std::int64_t result = 1;
        std::int64_t base = left.number;
        std::int64_t exponent = right.number;
        while (exponent > 0) {
            if ((exponent & 1) != 0) {
                result *= base;
            }
            base *= base;
            exponent >>= 1;
        }
        value = Value::Int(result);
        return true;
    }

    if (op == TokenType::Plus) {
        if (left.kind == ValueKind::Int && right.kind == ValueKind::Int) {
            value = Value::Int(left.number + right.number);
            return true;
        }
        if (left.kind == ValueKind::List && right.kind == ValueKind::List) {
            Value items[ValueArena::LIST_CAPACITY]{};
            std::size_t count = 0;
            for (std::size_t index = 0; index < m_values.Count(left); ++index) {
                items[count++] = m_values.At(left, index);
            }
            for (std::size_t index = 0; index < m_values.Count(right); ++index) {
                if (count >= ValueArena::LIST_CAPACITY) break;
                items[count++] = m_values.At(right, index);
            }
            return m_values.MakeList(items, count, value)
                       ? true
                       : Fail(node, "arena de listes pleine");
        }
        core::BasicText<256> text;
        Value left_text;
        Value right_text;
        if (!ToText(left, left_text) || !ToText(right, right_text)) {
            return Fail(node, "concatenation impossible");
        }
        text.Append(m_values.Text(left_text));
        text.Append(m_values.Text(right_text));
        if (!MakeText(text.View(), value)) {
            return Fail(node, "arena de textes pleine");
        }
        return true;
    }

    if (left.kind != ValueKind::Int || right.kind != ValueKind::Int) {
        return Fail(node, "operation arithmetique sur des entiers attendue");
    }
    switch (op) {
    case TokenType::Minus:
        value = Value::Int(left.number - right.number);
        return true;
    case TokenType::Star:
        value = Value::Int(left.number * right.number);
        return true;
    case TokenType::Slash:
        if (right.number == 0) {
            return Fail(node, "division par zero");
        }
        value = Value::Int(left.number / right.number);
        return true;
    case TokenType::Percent:
        if (right.number == 0) {
            return Fail(node, "modulo par zero");
        }
        value = Value::Int(left.number % right.number);
        return true;
    default:
        return Fail(node, "operateur inconnu");
    }
}

bool Interpreter::EvaluateAssignment(NodeId node, Value& value) {
    const Node& assignment = m_nodes.At(node);
    const Node& target = m_nodes.At(assignment.a);

    if (target.kind == NodeKind::Variable) {
        if (IsConstant(target.name)) {
            return Fail(node, "affectation d'une constante");
        }
        if (!Evaluate(assignment.b, value)) {
            return false;
        }
        if (!Assign(target.name, value)) {
            return Fail(node, "trop de variables");
        }
        return true;
    }

    if (target.kind == NodeKind::Member) {
        Value object;
        if (!Evaluate(target.a, object)) {
            return false;
        }
        if (!Evaluate(assignment.b, value)) {
            return false;
        }
        if (object.kind == ValueKind::Table) {
            return m_values.TableSet(object, target.name, value)
                       ? true
                       : Fail(node, "table pleine");
        }
        if (object.kind == ValueKind::Class) {
            return SetStaticField(object.index, target.name, value)
                       ? true
                       : Fail(node, "champ statique inconnu");
        }
        if (object.kind != ValueKind::Object) {
            return Fail(node, "affectation de champ sur un non-objet");
        }
        ObjectNode& instance = m_values.MutableObject(object);
        for (std::uint8_t index = 0; index < instance.field_count; ++index) {
            if (instance.fields[index].name == target.name) {
                instance.fields[index].value = value;
                return true;
            }
        }
        if (instance.field_count >= ObjectNode::MAX_FIELDS) {
            return Fail(node, "trop de champs dans l'objet");
        }
        instance.fields[instance.field_count++] = Field{target.name, value};
        return true;
    }

    if (target.kind == NodeKind::Index) {
        Value object;
        Value index;
        if (!Evaluate(target.a, object) || !Evaluate(target.b, index)) {
            return false;
        }
        if (!Evaluate(assignment.b, value)) {
            return false;
        }
        if (object.kind == ValueKind::Table) {
            NameId key = INVALID_NAME;
            if (index.kind == ValueKind::Text) {
                key = m_names.Intern(m_values.Text(index));
            } else if (index.kind == ValueKind::Int) {
                core::BasicText<32> text;
                text.AppendSigned(index.number);
                key = m_names.Intern(text.View());
            }
            if (key == INVALID_NAME) {
                return Fail(node, "cle de table invalide");
            }
            return m_values.TableSet(object, key, value)
                       ? true
                       : Fail(node, "table pleine");
        }
        if (index.kind != ValueKind::Int || object.kind != ValueKind::List) {
            return Fail(node, "affectation d'index invalide");
        }
        if (!m_values.Set(object, static_cast<std::size_t>(index.number), value)) {
            return Fail(node, "index hors bornes");
        }
        return true;
    }

    return Fail(node, "cible d'affectation invalide");
}

bool Interpreter::EvaluateArguments(NodeId first, Value* arguments,
                                    std::size_t capacity, std::size_t& count) {
    count = 0;
    NodeId current = first;
    while (current != INVALID_NODE) {
        if (count >= capacity) {
            return Fail(current, "trop d'arguments");
        }
        const Node& argument = m_nodes.At(current);
        if (!Evaluate(argument.a, arguments[count])) {
            return false;
        }
        ++count;
        current = argument.next;
    }
    return true;
}

bool Interpreter::EvaluateList(NodeId node, Value& value) {
    const Node& list = m_nodes.At(node);
    Value items[ValueArena::LIST_CAPACITY]{};
    std::size_t count = 0;
    NodeId current = list.a;
    while (current != INVALID_NODE) {
        if (count >= ValueArena::LIST_CAPACITY) {
            return Fail(node, "liste trop longue");
        }
        const Node& item = m_nodes.At(current);
        if (!Evaluate(item.a, items[count])) {
            return false;
        }
        ++count;
        current = item.next;
    }
    return m_values.MakeList(items, count, value)
               ? true
               : Fail(node, "arena de listes pleine");
}

bool Interpreter::EvaluateTable(NodeId node, Value& value) {
    const Node& table = m_nodes.At(node);
    TableEntry entries[TableNode::MAX_ENTRIES]{};
    std::size_t count = 0;
    NodeId current = table.a;
    while (current != INVALID_NODE) {
        if (count >= TableNode::MAX_ENTRIES) {
            return Fail(node, "table trop longue");
        }
        const Node& item = m_nodes.At(current);
        if (!Evaluate(item.a, entries[count].value)) {
            return false;
        }
        entries[count].key = item.name;
        ++count;
        current = item.next;
    }
    return m_values.MakeTable(entries, count, value)
               ? true
               : Fail(node, "arena de tables pleine");
}

// ============================================================================
// APPELS
// ============================================================================

bool Interpreter::EvaluateCall(NodeId node, Value& value) {
    const Node& call = m_nodes.At(node);
    const Node* member = (call.a != INVALID_NODE &&
                          m_nodes.At(call.a).kind == NodeKind::Member)
                             ? &m_nodes.At(call.a)
                             : nullptr;

    Value arguments[MAX_PARAMS]{};
    std::size_t count = 0;
    if (!EvaluateArguments(call.b, arguments, MAX_PARAMS, count)) {
        return false;
    }

    if (m_has_pipeline && m_pipeline_target == node && count == 0) {
        arguments[count++] = m_pipeline;
    }

    if (member != nullptr) {
        Value object;
        if (!Evaluate(member->a, object)) {
            return false;
        }
        const core::StringView method = m_names.At(member->name);
        if (object.kind == ValueKind::Super) {
            return CallSuperMethod(object, method, arguments, count, value);
        }
        if (object.kind == ValueKind::Class) {
            const NameId method_name = m_names.Find(method);
            if (method_name == INVALID_NAME) {
                return Fail(node, "methode statique inconnue");
            }
            return CallStaticMethod(object.index, method_name, arguments, count,
                                    value);
        }
        if (object.kind == ValueKind::Table) {
            Value callee;
            const NameId method_name = m_names.Find(method);
            if (method_name == INVALID_NAME ||
                !m_values.TableGet(object, method_name, callee) ||
                !callee.IsCallable()) {
                return Fail(node, "membre de table non appelable");
            }
            return CallValue(callee, arguments, count, value);
        }
        if (object.kind == ValueKind::Namespace) {
            return CallNative(object.Native(), method, arguments, count, value);
        }
        if (object.kind == ValueKind::Object || object.kind == ValueKind::Text ||
            object.kind == ValueKind::List) {
            return CallValueMethod(object, method, arguments, count, value);
        }
        return Fail(node, "appel de methode sur une valeur non appelable");
    }

    Value callee;
    if (!Evaluate(call.a, callee)) {
        return false;
    }
    return CallValue(callee, arguments, count, value);
}

bool Interpreter::CallValue(Value callee, const Value* arguments,
                            std::size_t count, Value& result) {
    switch (callee.kind) {
    case ValueKind::Function:
        return CallFunction(callee.index, arguments, count, result);
    case ValueKind::Class:
        return CallClass(callee.index, arguments, count, result);
    case ValueKind::Builtin:
        return CallBuiltin(static_cast<Builtin>(callee.index), arguments, count,
                           result);
    case ValueKind::NativeMethod:
        return CallNative(callee.Native(), m_values.Text(Value::Text(callee.aux)),
                          arguments, count, result);
    default:
        return Fail("valeur non appelable");
    }
}

bool Interpreter::CallFunction(std::uint16_t function_index,
                               const Value* arguments, std::size_t count,
                               Value& result) {
    if (function_index >= m_function_count) {
        return Fail("fonction inconnue");
    }
    const FunctionDefinition& function = m_functions[function_index];
    if (count > function.parameter_count) {
        return Fail("trop d'arguments pour la fonction");
    }

    PushFrame();
    NodeId parameter = function.parameters;
    std::size_t index = 0;
    while (parameter != INVALID_NODE) {
        const Node& definition = m_nodes.At(parameter);
        if (!Bind(definition.name, index < count ? arguments[index] : Value::Nil())) {
            PopFrame();
            return Fail("trop de variables locales");
        }
        ++index;
        parameter = definition.next;
    }

    Flow flow = Flow::Normal;
    if (!ExecuteList(function.body, flow)) {
        PopFrame();
        return false;
    }
    result = flow == Flow::Return ? m_return_value : Value::Nil();
    m_return_value = Value::Nil();
    PopFrame();
    return true;
}

bool Interpreter::CallClass(std::uint16_t class_index, const Value* arguments,
                            std::size_t count, Value& result) {
    return Instantiate(class_index, arguments, count, result);
}

bool Interpreter::Instantiate(std::uint16_t class_index, const Value* arguments,
                              std::size_t count, Value& result) {
    if (class_index >= m_class_count || !m_classes[class_index].used) {
        return Fail("classe inconnue");
    }
    if (m_classes[class_index].abstract) {
        return Fail("classe abstraite : instanciation interdite");
    }

    Value object;
    if (!m_values.MakeObject(static_cast<std::uint8_t>(class_index), object)) {
        return Fail("arena d'objets pleine");
    }

    PushFrame();
    const NameId self_name = m_names.Intern("this");
    if (!Bind(self_name, object)) {
        PopFrame();
        return Fail("trop de variables locales");
    }

    // Chaine d'heritage, de la racine vers la classe concrete.
    std::uint16_t chain[MAX_CLASSES]{};
    std::size_t chain_count = 0;
    std::int16_t current = static_cast<std::int16_t>(class_index);
    while (current >= 0 && chain_count < MAX_CLASSES) {
        chain[chain_count++] = static_cast<std::uint16_t>(current);
        current = m_classes[static_cast<std::uint16_t>(current)].parent;
    }

    for (std::size_t position = chain_count; position != 0; --position) {
        ClassDefinition& klass = m_classes[chain[position - 1]];
        for (std::uint8_t field_index = 0; field_index < klass.field_count;
             ++field_index) {
            const FieldDefinition& field = klass.fields[field_index];
            Value initial = Value::Nil();
            if (field.initializer != INVALID_NODE &&
                !Evaluate(field.initializer, initial)) {
                PopFrame();
                return false;
            }
            ObjectNode& instance = m_values.MutableObject(object);
            bool replaced = false;
            for (std::uint8_t index = 0; index < instance.field_count; ++index) {
                if (instance.fields[index].name == field.name) {
                    instance.fields[index].value = initial;
                    replaced = true;
                    break;
                }
            }
            if (!replaced) {
                if (instance.field_count >= ObjectNode::MAX_FIELDS) {
                    PopFrame();
                    return Fail("trop de champs dans l'objet");
                }
                instance.fields[instance.field_count++] = Field{field.name, initial};
            }
        }
    }

    const NameId init_name = m_names.Intern("init");
    std::uint16_t init_function = 0;
    std::uint16_t init_owner = 0;
    if (FindMethod(class_index, init_name, init_function, &init_owner)) {
        const FunctionDefinition& function = m_functions[init_function];
        if (count > function.parameter_count) {
            PopFrame();
            return Fail("trop d'arguments pour init");
        }
        const NameId super_name = m_names.Intern("super");
        if (!Bind(super_name, Value::Super(object.index, init_owner))) {
            PopFrame();
            return Fail("trop de variables locales");
        }
        NodeId parameter = function.parameters;
        std::size_t index = 0;
        while (parameter != INVALID_NODE) {
            const Node& definition = m_nodes.At(parameter);
            if (!Bind(definition.name, index < count ? arguments[index] : Value::Nil())) {
                PopFrame();
                return Fail("trop de variables locales");
            }
            ++index;
            parameter = definition.next;
        }
        Flow flow = Flow::Normal;
        if (!ExecuteList(function.body, flow)) {
            PopFrame();
            return false;
        }
    }

    PopFrame();
    result = object;
    return true;
}

bool Interpreter::FindStaticMethod(std::uint16_t class_index, NameId name,
                                   std::uint16_t& function) const {
    std::int16_t current = static_cast<std::int16_t>(class_index);
    std::size_t guard = 0;
    while (current >= 0 && guard++ < MAX_CLASSES) {
        const ClassDefinition& klass = m_classes[static_cast<std::uint16_t>(current)];
        for (std::uint8_t index = 0; index < klass.static_method_count; ++index) {
            if (klass.static_methods[index].name == name) {
                function = klass.static_methods[index].function;
                return true;
            }
        }
        current = klass.parent;
    }
    return false;
}

bool Interpreter::FindStaticField(std::uint16_t class_index, NameId name,
                                  Value& value) const {
    std::int16_t current = static_cast<std::int16_t>(class_index);
    std::size_t guard = 0;
    while (current >= 0 && guard++ < MAX_CLASSES) {
        const ClassDefinition& klass = m_classes[static_cast<std::uint16_t>(current)];
        for (std::uint8_t index = 0; index < klass.static_field_count; ++index) {
            if (klass.static_fields[index].name == name) {
                value = klass.static_fields[index].value;
                return true;
            }
        }
        current = klass.parent;
    }
    return false;
}

bool Interpreter::SetStaticField(std::uint16_t class_index, NameId name,
                                 Value value) {
    std::int16_t current = static_cast<std::int16_t>(class_index);
    std::size_t guard = 0;
    while (current >= 0 && guard++ < MAX_CLASSES) {
        ClassDefinition& klass = m_classes[static_cast<std::uint16_t>(current)];
        for (std::uint8_t index = 0; index < klass.static_field_count; ++index) {
            if (klass.static_fields[index].name == name) {
                klass.static_fields[index].value = value;
                return true;
            }
        }
        current = klass.parent;
    }
    return false;
}

bool Interpreter::CallStaticMethod(std::uint16_t class_index, NameId name,
                                   const Value* arguments, std::size_t count,
                                   Value& result) {
    std::uint16_t function = 0;
    if (!FindStaticMethod(class_index, name, function)) {
        return Fail("methode statique inconnue");
    }
    return CallFunction(function, arguments, count, result);
}

bool Interpreter::DerivesFrom(std::uint16_t class_index,
                              std::uint16_t target) const {
    std::int16_t current = static_cast<std::int16_t>(class_index);
    std::size_t guard = 0;
    while (current >= 0 && guard++ < MAX_CLASSES) {
        if (static_cast<std::uint16_t>(current) == target) {
            return true;
        }
        current = m_classes[static_cast<std::uint16_t>(current)].parent;
    }
    return false;
}

bool Interpreter::FindMethod(std::uint16_t class_index, NameId name,
                             std::uint16_t& function,
                             std::uint16_t* owner) const {
    std::int16_t current = static_cast<std::int16_t>(class_index);
    std::size_t guard = 0;
    while (current >= 0 && guard++ < MAX_CLASSES) {
        const ClassDefinition& klass = m_classes[static_cast<std::uint16_t>(current)];
        for (std::uint8_t index = 0; index < klass.method_count; ++index) {
            if (klass.methods[index].name == name) {
                function = klass.methods[index].function;
                if (owner != nullptr) {
                    *owner = static_cast<std::uint16_t>(current);
                }
                return true;
            }
        }
        current = klass.parent;
    }
    return false;
}

bool Interpreter::CallSuperMethod(Value super, core::StringView method,
                                  const Value* arguments, std::size_t count,
                                  Value& result) {
    if (super.kind != ValueKind::Super ||
        super.aux >= m_class_count) {
        return Fail("super invalide");
    }
    const ClassDefinition& owner_class = m_classes[super.aux];
    if (owner_class.parent < 0) {
        return Fail("super sans classe parente");
    }
    const NameId method_name = m_names.Find(method);
    if (method_name == INVALID_NAME) {
        return Fail("methode de super inconnue");
    }
    std::uint16_t function = 0;
    std::uint16_t defining = 0;
    if (!FindMethod(static_cast<std::uint16_t>(owner_class.parent), method_name,
                    function, &defining)) {
        return Fail("methode de super inconnue");
    }
    const FunctionDefinition& definition = m_functions[function];
    if (count > definition.parameter_count) {
        return Fail("trop d'arguments pour la methode de super");
    }
    PushFrame();
    const NameId self_name = m_names.Intern("this");
    const NameId super_name = m_names.Intern("super");
    if (!Bind(self_name, Value::Object(super.index)) ||
        !Bind(super_name, Value::Super(super.index, defining))) {
        PopFrame();
        return Fail("trop de variables locales");
    }
    NodeId parameter = definition.parameters;
    std::size_t index = 0;
    while (parameter != INVALID_NODE) {
        const Node& parameter_node = m_nodes.At(parameter);
        if (!Bind(parameter_node.name,
                  index < count ? arguments[index] : Value::Nil())) {
            PopFrame();
            return Fail("trop de variables locales");
        }
        ++index;
        parameter = parameter_node.next;
    }
    Flow flow = Flow::Normal;
    if (!ExecuteList(definition.body, flow)) {
        PopFrame();
        return false;
    }
    result = flow == Flow::Return ? m_return_value : Value::Nil();
    m_return_value = Value::Nil();
    PopFrame();
    return true;
}

bool Interpreter::HasField(Value object, NameId name, std::size_t& index) const {
    if (object.kind != ValueKind::Object) {
        return false;
    }
    const ObjectNode& instance = m_values.Object(object);
    for (std::uint8_t field = 0; field < instance.field_count; ++field) {
        if (instance.fields[field].name == name) {
            index = field;
            return true;
        }
    }
    return false;
}

bool Interpreter::CallValueMethod(Value object, core::StringView method,
                                  const Value* arguments, std::size_t count,
                                  Value& result) {
    const bool has = count != 0;

    if (object.kind == ValueKind::Text) {
        const core::StringView text = m_values.Text(object);
        if (method == core::StringView{"length"} || method == core::StringView{"size"}) {
            result = Value::Int(static_cast<std::int64_t>(text.Size()));
            return true;
        }
        if (method == core::StringView{"to_string"} || method == core::StringView{"str"}) {
            result = object;
            return true;
        }
        if (method == core::StringView{"upper"} || method == core::StringView{"lower"}) {
            core::BasicText<256> converted;
            const bool upper = method == core::StringView{"upper"};
            for (std::size_t index = 0; index < text.Size(); ++index) {
                char character = text[index];
                if (upper && character >= 'a' && character <= 'z') {
                    character = static_cast<char>(character - 'a' + 'A');
                } else if (!upper && character >= 'A' && character <= 'Z') {
                    character = static_cast<char>(character - 'A' + 'a');
                }
                converted.Append(character);
            }
            return MakeText(converted.View(), result);
        }
        if (method == core::StringView{"contains"}) {
            if (!has) return Fail("contains attend un argument");
            Value argument_text;
            if (!ToText(arguments[0], argument_text)) return false;
            result = Value::Bool(TextContains(text, m_values.Text(argument_text)));
            return true;
        }
        if (method == core::StringView{"trim"}) {
            core::BasicText<256> converted;
            converted.Assign(text);
            converted.Trim();
            return MakeText(converted.View(), result);
        }
        if (method == core::StringView{"split"}) {
            if (!has) return Fail("split attend un separateur");
            Value separator_text;
            if (!ToText(arguments[0], separator_text)) return false;
            const core::StringView separator = m_values.Text(separator_text);
            Value items[ValueArena::LIST_CAPACITY]{};
            std::size_t item_count = 0;
            std::size_t start = 0;
            for (std::size_t index = 0; index <= text.Size(); ++index) {
                bool boundary = index == text.Size();
                if (!boundary && !separator.Empty()) {
                    boundary = index + separator.Size() <= text.Size() &&
                               TextContains(text.Sub(index, separator.Size()), separator) &&
                               text.Sub(index, separator.Size()) == separator;
                }
                if (!boundary) continue;
                if (item_count >= ValueArena::LIST_CAPACITY) break;
                if (!MakeText(text.Sub(start, index - start), items[item_count])) {
                    return Fail("arena de textes pleine");
                }
                ++item_count;
                start = index + separator.Size();
                index = start - 1;
            }
            return m_values.MakeList(items, item_count, result);
        }
        if (method == core::StringView{"sub"} ||
            method == core::StringView{"substring"}) {
            if (!has || arguments[0].kind != ValueKind::Int) {
                return Fail("sub attend un index entier");
            }
            std::int64_t start = arguments[0].number;
            if (start < 0) start = 0;
            if (start > static_cast<std::int64_t>(text.Size())) {
                start = static_cast<std::int64_t>(text.Size());
            }
            std::int64_t length = static_cast<std::int64_t>(text.Size()) - start;
            if (count > 1 && arguments[1].kind == ValueKind::Int) {
                length = arguments[1].number - start;
            }
            if (length < 0) length = 0;
            const std::int64_t available =
                static_cast<std::int64_t>(text.Size()) - start;
            if (length > available) length = available;
            return MakeText(
                text.Sub(static_cast<std::size_t>(start),
                         static_cast<std::size_t>(length)),
                result);
        }
        return Fail("methode de texte inconnue");
    }

    if (object.kind == ValueKind::Table) {
        if (method == core::StringView{"length"} || method == core::StringView{"size"} ||
            method == core::StringView{"count"}) {
            result = Value::Int(
                static_cast<std::int64_t>(m_values.TableCount(object)));
            return true;
        }
        if (method == core::StringView{"has"}) {
            if (!has || arguments[0].kind != ValueKind::Text) {
                return Fail("has attend une cle texte");
            }
            const NameId key = m_names.Find(m_values.Text(arguments[0]));
            Value ignored;
            result = Value::Bool(key != INVALID_NAME &&
                                 m_values.TableGet(object, key, ignored));
            return true;
        }
        if (method == core::StringView{"keys"} ||
            method == core::StringView{"values"}) {
            Value items[ValueArena::LIST_CAPACITY]{};
            std::size_t item_count = 0;
            const std::size_t table_count = m_values.TableCount(object);
            for (std::size_t index = 0;
                 index < table_count && item_count < ValueArena::LIST_CAPACITY;
                 ++index) {
                const TableEntry entry = m_values.TableAt(object, index);
                if (method == core::StringView{"keys"}) {
                    if (!MakeText(m_names.At(entry.key), items[item_count])) {
                        return Fail("arena de textes pleine");
                    }
                } else {
                    items[item_count] = entry.value;
                }
                ++item_count;
            }
            return m_values.MakeList(items, item_count, result);
        }
        return Fail("methode de table inconnue");
    }

    if (object.kind == ValueKind::List) {
        if (method == core::StringView{"length"} || method == core::StringView{"size"} ||
            method == core::StringView{"count"}) {
            result = Value::Int(static_cast<std::int64_t>(m_values.Count(object)));
            return true;
        }
        if (method == core::StringView{"push"} || method == core::StringView{"add"}) {
            if (!has) return Fail("push attend un argument");
            if (!m_values.Push(object, arguments[0])) {
                return Fail("liste pleine");
            }
            result = object;
            return true;
        }
        if (method == core::StringView{"get"} || method == core::StringView{"at"}) {
            if (!has || arguments[0].kind != ValueKind::Int) {
                return Fail("get attend un index entier");
            }
            result = m_values.At(object, static_cast<std::size_t>(arguments[0].number));
            return true;
        }
        if (method == core::StringView{"first"}) {
            result = m_values.At(object, 0);
            return true;
        }
        if (method == core::StringView{"last"}) {
            const std::size_t list_count = m_values.Count(object);
            result = list_count != 0 ? m_values.At(object, list_count - 1)
                                     : Value::Nil();
            return true;
        }
        if (method == core::StringView{"contains"}) {
            if (!has) return Fail("contains attend un argument");
            for (std::size_t index = 0; index < m_values.Count(object); ++index) {
                if (ValuesEqual(m_values, m_values.At(object, index), arguments[0])) {
                    result = Value::Bool(true);
                    return true;
                }
            }
            result = Value::Bool(false);
            return true;
        }
        if (method == core::StringView{"join"}) {
            core::BasicText<256> joined;
            core::StringView separator;
            Value separator_text;
            if (has && ToText(arguments[0], separator_text)) {
                separator = m_values.Text(separator_text);
            }
            const std::size_t list_count = m_values.Count(object);
            for (std::size_t index = 0; index < list_count; ++index) {
                if (index != 0) joined.Append(separator);
                Value item_text;
                if (!ToText(m_values.At(object, index), item_text)) return false;
                joined.Append(m_values.Text(item_text));
                if (joined.Size() > 200) break;
            }
            return MakeText(joined.View(), result);
        }
        return Fail("methode de liste inconnue");
    }

    if (object.kind == ValueKind::Object) {
        const NameId method_name = m_names.Find(method);
        if (method_name == INVALID_NAME) {
            return Fail("methode inconnue");
        }
        const ObjectNode& instance = m_values.Object(object);
        std::uint16_t function = 0;
        std::uint16_t owner = 0;
        if (!FindMethod(instance.class_index, method_name, function, &owner)) {
            return Fail("methode inconnue");
        }
        const FunctionDefinition& definition = m_functions[function];
        if (count > definition.parameter_count) {
            return Fail("trop d'arguments pour la methode");
        }
        PushFrame();
        const NameId self_name = m_names.Intern("this");
        const NameId super_name = m_names.Intern("super");
        if (!Bind(self_name, object) ||
            !Bind(super_name, Value::Super(object.index, owner))) {
            PopFrame();
            return Fail("trop de variables locales");
        }
        NodeId parameter = definition.parameters;
        std::size_t index = 0;
        while (parameter != INVALID_NODE) {
            const Node& parameter_node = m_nodes.At(parameter);
            if (!Bind(parameter_node.name, index < count ? arguments[index]
                                                         : Value::Nil())) {
                PopFrame();
                return Fail("trop de variables locales");
            }
            ++index;
            parameter = parameter_node.next;
        }
        Flow flow = Flow::Normal;
        if (!ExecuteList(definition.body, flow)) {
            PopFrame();
            return false;
        }
        result = flow == Flow::Return ? m_return_value : Value::Nil();
        m_return_value = Value::Nil();
        PopFrame();
        return true;
    }

    return Fail("methode sur un type non pris en charge");
}

// ============================================================================
// NATIF
// ============================================================================

bool Interpreter::CallNative(NativeNamespace ns, core::StringView method,
                             const Value* arguments, std::size_t count,
                             Value& result) {
    if (m_host == nullptr) {
        return Fail("aucun hote systeme lie");
    }
    core::Text error;
    if (!m_host->Call(ns, method, arguments, count, m_values, result, error)) {
        return Fail(error.CStr());
    }
    return true;
}

bool Interpreter::CallBuiltin(Builtin builtin, const Value* arguments,
                              std::size_t count, Value& result) {
    switch (builtin) {
    case Builtin::Echo: {
        if (m_output == nullptr) {
            result = Value::Nil();
            return true;
        }
        for (std::size_t index = 0; index < count; ++index) {
            if (index != 0) m_output->Append(' ');
            Value text;
            if (!ToText(arguments[index], text)) return false;
            m_output->Append(m_values.Text(text));
        }
        m_output->Append('\n');
        result = Value::Nil();
        return true;
    }
    case Builtin::Count:
    case Builtin::Length: {
        if (count == 0) {
            result = Value::Int(0);
            return true;
        }
        const Value value = arguments[0];
        std::int64_t length = 0;
        if (value.kind == ValueKind::List) {
            length = static_cast<std::int64_t>(m_values.Count(value));
        } else if (value.kind == ValueKind::Table) {
            length = static_cast<std::int64_t>(m_values.TableCount(value));
        } else if (value.kind == ValueKind::Text) {
            length = static_cast<std::int64_t>(m_values.Text(value).Size());
        } else if (value.kind == ValueKind::Object) {
            length = m_values.Object(value).field_count;
        } else if (!value.IsNil()) {
            length = 1;
        }
        result = Value::Int(length);
        return true;
    }
    case Builtin::Str: {
        if (count == 0) {
            result = Value::Nil();
            return true;
        }
        return ToText(arguments[0], result);
    }
    case Builtin::Int: {
        if (count == 0) {
            result = Value::Int(0);
            return true;
        }
        if (arguments[0].kind == ValueKind::Int) {
            result = arguments[0];
            return true;
        }
        if (arguments[0].kind == ValueKind::Bool) {
            result = Value::Int(arguments[0].number);
            return true;
        }
        if (arguments[0].kind == ValueKind::Text) {
            std::int64_t parsed = 0;
            if (!core::ParseInt(m_values.Text(arguments[0]), parsed)) {
                return Fail("conversion entiere impossible");
            }
            result = Value::Int(parsed);
            return true;
        }
        return Fail("conversion entiere impossible");
    }
    case Builtin::Type: {
        if (count == 0) {
            result = Value::Nil();
            return true;
        }
        if (!MakeText(core::StringView{KindName(arguments[0].kind)}, result)) {
            return Fail("arena de textes pleine");
        }
        return true;
    }
    case Builtin::Range: {
        if (count == 0 || arguments[0].kind != ValueKind::Int) {
            return Fail("range attend un entier");
        }
        const std::int64_t limit = arguments[0].number;
        Value items[ValueArena::LIST_CAPACITY]{};
        std::size_t item_count = 0;
        for (std::int64_t value = 0;
             value < limit && item_count < ValueArena::LIST_CAPACITY; ++value) {
            items[item_count++] = Value::Int(value);
        }
        return m_values.MakeList(items, item_count, result);
    }
    case Builtin::Help: {
        static const char HELP_TEXT[] =
            "Commandes Aura Shell\n"
            "  system.info()  system.uptime()  system.sleep(ms)  system.cpu()\n"
            "  system.poweroff()  system.reboot()\n"
            "  memory.info()  device.list()   driver.list()\n"
            "  file.read(path)  file.write(path, texte)  file.info(path)\n"
            "  directory.create(path)  directory.list(path)\n"
            "  task.list()  date.info()  help()\n"
            "  app.list()  app.count()  app.info(id)  app.launch(id, arg)\n"
            "  display.info()  display.width()  display.logical_width()\n"
            "  service.list()  service.status(unit)  service.start(unit)\n"
            "  service.stop(unit)  service.restart(unit)  service.journal()\n"
            "  var x = 1  const y = 2  for n in liste { }  do { } while cond\n"
            "  switch x { case 1 { } case 2 { } }  break  continue  xor : a ^ b\n"
            "Syntaxe : let x = 1 ; fn f(a) { return a+1 } ; class C { let x=0 fn m() { return this.x } }\n"
            "Tube : device.list() | count";
        return MakeText(core::StringView{HELP_TEXT}, result);
    }
    case Builtin::Assert: {
        if (count == 0 || !Truthy(m_values, arguments[0])) {
            return Fail("assertion echouee");
        }
        result = Value::Nil();
        return true;
    }
    case Builtin::Keys:
    case Builtin::Values: {
        if (count == 0 || arguments[0].kind != ValueKind::Table) {
            return Fail("keys/values attendent une table");
        }
        Value items[ValueArena::LIST_CAPACITY]{};
        std::size_t item_count = 0;
        const std::size_t table_count = m_values.TableCount(arguments[0]);
        for (std::size_t index = 0;
             index < table_count && item_count < ValueArena::LIST_CAPACITY;
             ++index) {
            const TableEntry entry = m_values.TableAt(arguments[0], index);
            if (builtin == Builtin::Keys) {
                if (!MakeText(m_names.At(entry.key), items[item_count])) {
                    return Fail("arena de textes pleine");
                }
            } else {
                items[item_count] = entry.value;
            }
            ++item_count;
        }
        return m_values.MakeList(items, item_count, result)
                   ? true
                   : Fail("arena de listes pleine");
    }
    case Builtin::Has: {
        if (count < 2 || arguments[0].kind != ValueKind::Table ||
            arguments[1].kind != ValueKind::Text) {
            return Fail("has attend une table et une cle texte");
        }
        const NameId key = m_names.Find(m_values.Text(arguments[1]));
        Value ignored;
        result = Value::Bool(key != INVALID_NAME &&
                             m_values.TableGet(arguments[0], key, ignored));
        return true;
    }
    case Builtin::Join: {
        if (count == 0 || arguments[0].kind != ValueKind::List) {
            return Fail("join attend une liste");
        }
        core::BasicText<256> separator;
        if (count > 1) {
            Value text;
            if (!ToText(arguments[1], text)) return false;
            separator.Append(m_values.Text(text));
        }
        core::BasicText<256> joined;
        const std::size_t list_count = m_values.Count(arguments[0]);
        for (std::size_t index = 0; index < list_count; ++index) {
            if (index != 0) joined.Append(separator.View());
            Value item;
            if (!ToText(m_values.At(arguments[0], index), item)) return false;
            joined.Append(m_values.Text(item));
            if (joined.Size() > 220) break;
        }
        return MakeText(joined.View(), result);
    }
    case Builtin::Format: {
        if (count == 0 || arguments[0].kind != ValueKind::Text) {
            return Fail("format attend un texte");
        }
        const core::StringView format = m_values.Text(arguments[0]);
        core::BasicText<256> output;
        std::size_t argument = 1;
        for (std::size_t index = 0; index < format.Size(); ++index) {
            if (format[index] == '{' && index + 1 < format.Size() &&
                format[index + 1] == '}') {
                if (argument < count) {
                    Value text;
                    if (!ToText(arguments[argument], text)) return false;
                    output.Append(m_values.Text(text));
                    ++argument;
                }
                ++index;
                continue;
            }
            output.Append(format[index]);
            if (output.Size() > 220) break;
        }
        return MakeText(output.View(), result);
    }
    }
    return Fail("fonction native inconnue");
}

// ============================================================================
// CONVERSIONS
// ============================================================================

bool Interpreter::ToText(Value value, Value& text) {
    if (value.kind == ValueKind::Text) {
        text = value;
        return true;
    }
    core::BasicText<256> description;
    if (!Describe(m_values, m_names, value, description)) {
        return Fail("valeur non convertible");
    }
    return MakeText(description.View(), text);
}

bool Interpreter::MakeText(core::StringView text, Value& value) {
    if (!m_values.MakeText(text, value)) {
        return Fail("arena de textes pleine");
    }
    return true;
}

} /* namespace aura::shell::lang */
