#include "shell/lang/interpreter.hpp"

#include <cstdint>

#include "shell/lang/compiler.hpp"
#include "shell/lang/number.hpp"
#include "shell/lang/sema.hpp"

#include "shell/catalog.hpp"
#include "shell/lang/parser.hpp"

namespace aura::shell::lang {

namespace {

    [[nodiscard]] bool TextContains(aura::kernel::lib::StringView haystack, aura::kernel::lib::StringView needle) {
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

    [[nodiscard]] int CompareText(aura::kernel::lib::StringView left, aura::kernel::lib::StringView right) {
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
        {"run", Builtin::Run},
        {"alive", Builtin::Alive},
        {"lock", Builtin::Lock},
        {"refs", Builtin::Refs},
        {"compile", Builtin::Compile},
        {"disasm", Builtin::Disasm},
        {"engine", Builtin::Engine},
    };

} /* namespace */

bool FindBuiltin(aura::kernel::lib::StringView name, Builtin& builtin) {
    for (const BuiltinEntry& entry : BUILTINS) {
        if (name == aura::kernel::lib::StringView{entry.name}) {
            builtin = entry.value;
            return true;
        }
    }
    // Conversions numeriques : int8(x), u32(x), float(x)...
    ValueKind kind = ValueKind::Nil;
    if (NumberKindFromName(name, kind)) {
        if (kind == ValueKind::Int) {
            builtin = Builtin::Int;
            return true;
        }
        builtin = static_cast<Builtin>(static_cast<std::uint8_t>(Builtin::CastInt8) +
                                       (static_cast<std::uint8_t>(kind) - static_cast<std::uint8_t>(ValueKind::Int8)));
        return true;
    }
    return false;
}

Interpreter::Interpreter() : m_lexer(aura::kernel::lib::StringView{}, m_names) {
    // Moteur par defaut : code machine si l'architecture en a un.
    m_engine = NativeArchitecture() != nullptr ? ExecutionEngine::Native : ExecutionEngine::Bytecode;
    Reset();
}

void Interpreter::Reset() {
    ClearUnits(0);
    delete m_pending_program;
    m_pending_program = nullptr;
    m_register_top = 0;
    m_names.Reset();
    m_nodes.Reset();
    m_values.Reset();
    m_sources.Clear();
    m_script_depth = 0;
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
    m_answer = Value::Nil();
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

bool Interpreter::Execute(aura::kernel::lib::StringView source, aura::kernel::lib::String& output,
                          aura::kernel::lib::Text& error) {
    output.Clear();
    error.Clear();
    m_warnings.Clear();
    m_output = &output;
    if (m_host != nullptr) m_host->SetOutput(&output);
    m_error = &error;
    m_failed = false;
    m_failure_line = 0;
    m_steps = 0;
    m_last_result = Value::Nil();
    m_return_value = Value::Nil();
    m_frame_count = 0;
    m_has_pipeline = false;
    m_pipeline_target = INVALID_NODE;
    m_script_depth = 0;
    m_register_top = 0;

    // Les valeurs de la commande precedente ne sont plus tenues que par les
    // variables globales : c'est le moment sur de recuperer le reste.
    Collect();

    Value result;
    if (!ParseAndRun(source, result) || m_failed) return false;
    // `answer` reprend le dernier resultat utile, comme `Ans` d'une
    // calculatrice : une commande sans valeur (affectation, appel nul) ne
    // l'efface pas.
    if (m_last_result.kind != ValueKind::Nil) m_answer = m_last_result;
    return true;
}

bool Interpreter::ParseAndRun(aura::kernel::lib::StringView source, Value& result) {
    result = Value::Nil();
    m_lexer.Reset(source);
    if (!m_lexer.Scan()) {
        SetError(m_lexer.ErrorLine(), m_lexer.Error().CStr());
        return false;
    }

    const std::size_t start = m_nodes.Count();
    Parser parser(m_lexer, m_nodes, m_names, m_values);
    NodeId program = INVALID_NODE;
    if (!parser.Parse(program)) {
        // Les noeuds d'une analyse ratee n'appartiennent a personne.
        m_nodes.Rewind(start);
        SetError(parser.ErrorLine(), parser.Error().CStr());
        return false;
    }
    if (m_sources.GetSize() >= MAX_SOURCES) {
        m_nodes.Rewind(start);
        return Fail("trop de scripts lances par une meme commande");
    }
    if (!Analyze(program, static_cast<NodeId>(start), static_cast<NodeId>(m_nodes.Count()))) {
        // Erreur certaine : rien n'est execute, le texte n'est pas garde.
        m_nodes.Rewind(start);
        return false;
    }
    ParsedSource parsed;
    parsed.start = static_cast<NodeId>(start);
    parsed.end = static_cast<NodeId>(m_nodes.Count());
    parsed.source = aura::kernel::lib::String{source};
    m_sources.PushBack(static_cast<ParsedSource&&>(parsed));

    // Unite du programme produite par Analyze : elle n'appartient qu'a ce
    // texte et disparait avec son execution.
    Unit* const unit = m_pending_program;
    m_pending_program = nullptr;
    Flow flow = Flow::Normal;
    bool ran = false;
    bool ok = unit == nullptr || RunProgramUnit(*unit, flow, ran);
    delete unit;
    if (ok && !ran) ok = ExecuteList(program, flow);
    if (!ok) {
        return false;
    }
    if (flow == Flow::Return) result = m_return_value;
    return !m_failed;
}

bool Interpreter::Analyze(NodeId program, NodeId first, NodeId end) {
    delete m_pending_program;
    m_pending_program = nullptr;
    auto* sema = new Sema(*this, SemaMode::Interactive);
    if (sema == nullptr) return true;  // analyse impossible : l'execution verifie
    const bool ok = sema->Analyze(program, first, end);
    const Diagnostic* first_error = nullptr;
    std::size_t errors = 0;
    for (std::size_t index = 0; index < sema->DiagnosticCount(); ++index) {
        const Diagnostic& diagnostic = sema->DiagnosticAt(index);
        if (diagnostic.error) {
            if (first_error == nullptr) first_error = &diagnostic;
            ++errors;
            continue;
        }
        if (m_warnings.GetLength() > 2048) continue;
        if (diagnostic.line != 0) {
            m_warnings.Append("ligne ");
            aura::kernel::lib::BasicText<8> line;
            line.AppendUnsigned(diagnostic.line);
            m_warnings.Append(line.View());
            m_warnings.Append(": ");
        }
        m_warnings.Append("avertissement: ");
        m_warnings.Append(diagnostic.message.View());
        m_warnings.Append("\n");
    }
    if (!ok) {
        aura::kernel::lib::BasicText<192> message;
        if (first_error != nullptr) {
            message.Append(first_error->message.View());
        } else {
            message.Append("erreur d'analyse");
        }
        if (errors > 1) {
            message.Append(" (et ");
            message.AppendUnsigned(errors - 1);
            message.Append(errors > 2 ? " autres erreurs)" : " autre erreur)");
        }
        SetError(first_error != nullptr ? first_error->line : 0, message.CStr());
    } else {
        // Les types prouves servent tant que la Sema existe : on compile ici.
        CompileUnits(*sema);
    }
    delete sema;
    return ok;
}

bool Interpreter::RunScript(aura::kernel::lib::StringView path, Value& result) {
    if (m_host == nullptr) return Fail("aucun hote systeme lie");
    if (m_script_depth >= MAX_SCRIPT_DEPTH) return Fail("run : trop de scripts imbriques");

    aura::kernel::lib::String source;
    aura::kernel::lib::Text error;
    if (!m_host->ReadScript(path, source, error)) {
        return Fail(error.Empty() ? "run : script illisible" : error.CStr());
    }
    const bool compiled = IsCompiledPath(path);
    if (source.GetLength() > (compiled ? MAX_COMPILED_BYTES : MAX_SCRIPT_BYTES)) return Fail("run : script trop long");

    // Le script s'execute dans la portee de l'appelant, comme un `source`
    // de shell : ses fonctions et variables globales restent definies.
    // Il dispose de son propre budget, l'appelant retrouve le sien ensuite.
    const std::uint32_t steps = m_steps;
    const Value pipeline = m_pipeline;
    const bool has_pipeline = m_has_pipeline;
    m_steps = 0;
    ++m_script_depth;
    // `.auc` : IR verifie, execute sans analyse ni compilation (auc.cpp).
    const bool ok = compiled ? RunCompiled(source.View(), result) : ParseAndRun(source.View(), result);
    --m_script_depth;
    m_steps = steps;
    m_pipeline = pipeline;
    m_has_pipeline = has_pipeline;
    m_return_value = Value::Nil();
    if (!ok && m_error != nullptr && !m_error->Empty()) {
        // Le diagnostic indique le fichier : `ligne 3: ...` seul tromperait.
        aura::kernel::lib::Text detail;
        detail.Append(path);
        detail.Append(" : ");
        detail.Append(m_error->View());
        m_error->Assign(detail.View());
    }
    return ok;
}

bool Interpreter::Help(const Value* arguments, std::size_t count, Value& result) {
    result = Value::Nil();
    aura::kernel::lib::StringView topic;
    if (count != 0) {
        if (arguments[0].kind == ValueKind::Text) {
            topic = m_values.Text(arguments[0]);
        } else if (arguments[0].kind == ValueKind::Namespace) {
            topic = aura::kernel::lib::StringView{NamespaceName(arguments[0].Native())};
        } else if (arguments[0].kind == ValueKind::NativeMethod) {
            // help(file.read) : la methode d'un namespace.
            aura::kernel::lib::Text name;
            name.Append(NamespaceName(arguments[0].Native()));
            name.Append('.');
            name.Append(m_values.Text(Value::Text(arguments[0].aux)));
            Value text;
            if (!MakeText(name.View(), text)) return false;
            topic = m_values.Text(text);
        } else if (arguments[0].kind == ValueKind::Builtin) {
            for (const BuiltinEntry& entry : BUILTINS) {
                if (entry.value == static_cast<Builtin>(arguments[0].index)) {
                    topic = aura::kernel::lib::StringView{entry.name};
                    break;
                }
            }
            ValueKind cast = ValueKind::Nil;
            if (topic.Empty() && CastTarget(static_cast<Builtin>(arguments[0].index), cast)) {
                // Une seule fiche decrit toutes les conversions numeriques.
                (void)cast;
                topic = aura::kernel::lib::StringView{"int8"};
            }
        }
    }
    // Terminal graphique : navigateur interactif. Sinon, l'aide en texte.
    if (m_host != nullptr && m_host->OpenHelp(topic)) return true;
    if (m_output != nullptr) {
        aura::kernel::lib::Text text;
        DescribeCatalog(topic, text);
        AppendOutput(*m_output, text.View());
        if (text.Size() == 0 || text.View()[text.Size() - 1] != '\n') AppendOutput(*m_output, "\n");
    }
    return true;
}

// ============================================================================
// RECUPERATION
// ============================================================================

void Interpreter::Collect() {
    CollectValues();
    CollectFunctions();
    // Une reanalyse cree de nouveaux textes litteraux : les anciens, que
    // seuls les noeuds abandonnes tenaient, partent au second passage.
    if (CollectNodes()) {
        // Noeuds tasses : les unites designent d'anciens identifiants.
        ClearUnits(0);
        CollectValues();
    } else {
        ClearUnits(static_cast<NodeId>(m_nodes.Count()));
    }
}

void Interpreter::CollectValues() {
    // Les cellules de pointeurs vivantes que plus rien n'atteint sont
    // finalisees (destructeurs compris) avant le tassement ; leurs
    // destructeurs ont pu toucher aux globales : on remarque.
    MarkRoots();
    if (m_values.LiveCellCount() != 0) {
        FinalizeUnreachable();
        MarkRoots();
    }
    m_values.Compact();

    for (std::uint8_t index = 0; index < m_global_count; ++index) {
        m_globals[index].value = m_values.Relocate(m_globals[index].value);
    }
    m_answer = m_values.Relocate(m_answer);
    for (std::uint16_t index = 0; index < m_class_count; ++index) {
        ClassDefinition& klass = m_classes[index];
        if (!klass.used) continue;
        for (std::uint8_t field = 0; field < klass.static_field_count; ++field) {
            klass.static_fields[field].value = m_values.Relocate(klass.static_fields[field].value);
        }
    }
    for (std::size_t index = 0; index < m_nodes.Count(); ++index) {
        Node& node = m_nodes.At(static_cast<NodeId>(index));
        if (node.kind == NodeKind::TextLiteral) node.text = m_values.RelocateText(node.text);
    }
    RelocateUnits();
    m_last_result = Value::Nil();
}

void Interpreter::CollectFunctions() {
    struct Marks {
        bool live[MAX_FUNCTIONS]{};
        std::uint16_t map[MAX_FUNCTIONS]{};
        std::uint16_t count = 0;
    } marks;
    marks.count = m_function_count;

    const auto mark = [](void* context, Value& value) {
        auto* state = static_cast<Marks*>(context);
        if (value.kind == ValueKind::Function && value.index < state->count) state->live[value.index] = true;
    };
    const auto relocate = [](void* context, Value& value) {
        auto* state = static_cast<Marks*>(context);
        if (value.kind == ValueKind::Function && value.index < state->count && state->live[value.index]) {
            value.index = state->map[value.index];
        }
    };

    for (std::uint8_t index = 0; index < m_global_count; ++index) mark(&marks, m_globals[index].value);
    mark(&marks, m_answer);
    m_values.ForEachStoredValue(mark, &marks);
    for (std::uint16_t index = 0; index < m_class_count; ++index) {
        ClassDefinition& klass = m_classes[index];
        if (!klass.used) continue;
        for (std::uint8_t field = 0; field < klass.static_field_count; ++field) {
            mark(&marks, klass.static_fields[field].value);
        }
        for (std::uint8_t method = 0; method < klass.method_count; ++method) {
            if (klass.methods[method].function < marks.count) marks.live[klass.methods[method].function] = true;
        }
        for (std::uint8_t method = 0; method < klass.static_method_count; ++method) {
            const std::uint16_t function = klass.static_methods[method].function;
            if (function < marks.count) marks.live[function] = true;
        }
    }

    std::uint16_t next = 0;
    for (std::uint16_t index = 0; index < m_function_count; ++index) {
        if (!marks.live[index] || !m_functions[index].used) {
            marks.live[index] = false;
            continue;
        }
        marks.map[index] = next;
        if (next != index) m_functions[next] = m_functions[index];
        ++next;
    }
    for (std::uint16_t index = next; index < m_function_count; ++index) m_functions[index] = FunctionDefinition{};
    m_function_count = next;

    for (std::uint8_t index = 0; index < m_global_count; ++index) relocate(&marks, m_globals[index].value);
    relocate(&marks, m_answer);
    m_values.ForEachStoredValue(relocate, &marks);
    for (std::uint16_t index = 0; index < m_class_count; ++index) {
        ClassDefinition& klass = m_classes[index];
        if (!klass.used) continue;
        for (std::uint8_t field = 0; field < klass.static_field_count; ++field) {
            relocate(&marks, klass.static_fields[field].value);
        }
        for (std::uint8_t method = 0; method < klass.method_count; ++method) {
            klass.methods[method].function = marks.map[klass.methods[method].function];
        }
        for (std::uint8_t method = 0; method < klass.static_method_count; ++method) {
            klass.static_methods[method].function = marks.map[klass.static_methods[method].function];
        }
    }
}

bool Interpreter::RangeIsLive(NodeId start, NodeId end) const {
    const auto inside = [start, end](NodeId node) { return node != INVALID_NODE && node >= start && node < end; };
    for (std::uint16_t index = 0; index < m_function_count; ++index) {
        const FunctionDefinition& function = m_functions[index];
        if (function.used && (inside(function.parameters) || inside(function.body) ||
                              inside(function.return_type) || inside(function.type_params) ||
                              inside(function.declaration) ||
                              inside(function.class_type_params))) {
            return true;
        }
    }
    for (std::uint16_t index = 0; index < m_class_count; ++index) {
        const ClassDefinition& klass = m_classes[index];
        if (!klass.used) continue;
        if (inside(klass.type_params)) return true;
        for (std::uint8_t field = 0; field < klass.field_count; ++field) {
            if (inside(klass.fields[field].initializer) || inside(klass.fields[field].type)) return true;
        }
    }
    return false;
}

bool Interpreter::CollectNodes() {
    // Les analyses dont aucune fonction ni classe ne depend sont oubliees.
    std::size_t kept = 0;
    std::size_t live_nodes = 0;
    for (std::size_t index = 0; index < m_sources.GetSize(); ++index) {
        if (!RangeIsLive(m_sources[index].start, m_sources[index].end)) continue;
        live_nodes += static_cast<std::size_t>(m_sources[index].end) - m_sources[index].start;
        if (kept != index) m_sources[kept] = static_cast<ParsedSource&&>(m_sources[index]);
        ++kept;
    }
    while (m_sources.GetSize() > kept) m_sources.PopBack();

    const std::size_t top = kept == 0 ? 0 : m_sources[kept - 1].end;
    // Cas courant : la derniere commande n'a rien defini, ses noeuds sont
    // simplement rendus. Les trous laisses par d'anciennes definitions ne
    // coutent une reanalyse que lorsque l'arena commence a manquer de place.
    m_nodes.Rewind(top);
    if (top < NodeArena::CAPACITY / 2 || top - live_nodes < NodeArena::CAPACITY / 8) return false;

    // Tassement par reanalyse : l'analyseur est deterministe, le meme texte
    // redonne le meme arbre, decale de `delta`. Seules les racines tenues par
    // les fonctions et les classes sont a translater.
    bool moved[MAX_FUNCTIONS]{};
    bool moved_fields[MAX_CLASSES][MAX_FIELDS]{};
    bool moved_class[MAX_CLASSES]{};
    m_nodes.Rewind(0);
    kept = 0;
    for (std::size_t index = 0; index < m_sources.GetSize(); ++index) {
        ParsedSource& parsed = m_sources[index];
        const NodeId old_start = parsed.start;
        const NodeId old_end = parsed.end;
        const std::size_t new_start = m_nodes.Count();

        bool ok = false;
        m_lexer.Reset(parsed.source.View());
        if (m_lexer.Scan()) {
            Parser parser(m_lexer, m_nodes, m_names, m_values);
            NodeId program = INVALID_NODE;
            ok = parser.Parse(program) &&
                 m_nodes.Count() - new_start == static_cast<std::size_t>(old_end) - old_start;
        }
        const auto translate = [&](NodeId& node) {
            if (node == INVALID_NODE || node < old_start || node >= old_end) return false;
            node = ok ? static_cast<NodeId>(node - old_start + new_start) : INVALID_NODE;
            return true;
        };
        for (std::uint16_t function = 0; function < m_function_count; ++function) {
            if (moved[function]) continue;
            FunctionDefinition& definition = m_functions[function];
            const bool a = translate(definition.parameters);
            const bool b = translate(definition.body);
            const bool c = translate(definition.return_type);
            const bool d = translate(definition.type_params);
            const bool e = translate(definition.class_type_params);
            const bool f = translate(definition.declaration);
            if (a || b || c || d || e || f) {
                moved[function] = true;
                if (!ok) definition.parameter_count = 0;
            }
        }
        for (std::uint16_t klass = 0; klass < m_class_count; ++klass) {
            if (!moved_class[klass] && translate(m_classes[klass].type_params)) moved_class[klass] = true;
            for (std::uint8_t field = 0; field < m_classes[klass].field_count; ++field) {
                if (moved_fields[klass][field]) continue;
                const bool initializer = translate(m_classes[klass].fields[field].initializer);
                const bool type = translate(m_classes[klass].fields[field].type);
                if (initializer || type) moved_fields[klass][field] = true;
            }
        }
        if (!ok) {
            // Ne devrait pas arriver : la fonction perd son corps plutot que
            // de pointer vers des noeuds reutilises.
            m_nodes.Rewind(new_start);
            continue;
        }
        parsed.start = static_cast<NodeId>(new_start);
        parsed.end = static_cast<NodeId>(m_nodes.Count());
        if (kept != index) m_sources[kept] = static_cast<ParsedSource&&>(parsed);
        ++kept;
    }
    while (m_sources.GetSize() > kept) m_sources.PopBack();
    return true;
}

void Interpreter::ForEachSymbol(SymbolVisitor visit, void* context) const {
    if (visit == nullptr) return;
    for (std::uint8_t index = 0; index < m_global_count; ++index) {
        const Binding& binding = m_globals[index];
        SymbolKind kind = SymbolKind::Variable;
        if (binding.value.kind == ValueKind::Function) kind = SymbolKind::Function;
        if (binding.value.kind == ValueKind::Class) kind = SymbolKind::Class;
        visit(context, m_names.At(binding.name), kind);
    }
    for (std::uint16_t index = 0; index < m_class_count; ++index) {
        if (m_classes[index].used) visit(context, m_names.At(m_classes[index].name), SymbolKind::Class);
    }
}

bool Interpreter::PushFrame() {
    if (m_frame_count >= MAX_FRAMES) {
        // Autrefois silencieux : la portee la plus haute etait partagee et les
        // variables d'un appel ecrasaient celles de l'appelant.
        return Fail("appels imbriques trop profonds");
    }
    m_frames[m_frame_count] = Frame{};
    ++m_frame_count;
    return true;
}

void Interpreter::PopFrame(Value* result) {
    if (m_frame_count == 0) {
        return;
    }
    Frame& frame = m_frames[m_frame_count - 1];
    // `return p` d'un proprietaire local : la propriete passe a l'appelant
    // au lieu d'etre detruite avec la portee (comme le retour d'un
    // unique_ptr local en C++).
    if (result != nullptr && result->IsOwning() && !result->InTransfer()) {
        for (std::uint8_t index = 0; index < frame.count; ++index) {
            Binding& binding = frame.bindings[index];
            if (binding.bound && binding.value.kind == ValueKind::Pointer &&
                binding.value.index == result->index && binding.value.aux == result->aux &&
                binding.value.Pointee() == result->Pointee()) {
                binding.value = Value::Mark(MARK_MOVED, 0);
                result->number |= Value::POINTER_TRANSFER;
                break;
            }
        }
    }
    // RAII : les proprietaires sont liberes dans l'ordre inverse de leur
    // liaison. Un destructeur appele ici empile ses portees au-dessus de
    // celle-ci, qui n'est retiree qu'ensuite.
    for (std::uint8_t index = frame.count; index != 0; --index) {
        Binding& binding = frame.bindings[index - 1];
        if (!binding.bound || !binding.value.IsOwning()) continue;
        const Value old = binding.value;
        binding.value = Value::Nil();
        (void)Release(old);
    }
    --m_frame_count;
    m_frames[m_frame_count] = Frame{};
}

Interpreter::Binding* Interpreter::FindBinding(NameId name) {
    for (std::uint8_t frame_index = m_frame_count; frame_index != 0; --frame_index) {
        Frame& frame = m_frames[frame_index - 1];
        for (std::uint8_t index = 0; index < frame.count; ++index) {
            if (frame.bindings[index].bound && frame.bindings[index].name == name) {
                return &frame.bindings[index];
            }
        }
    }
    for (std::uint8_t index = 0; index < m_global_count; ++index) {
        if (m_globals[index].name == name) {
            return &m_globals[index];
        }
    }
    return nullptr;
}

bool Interpreter::Bind(NameId name, Value value, bool constant, const TypeTag* type, bool checked) {
    Binding* target = nullptr;
    if (m_frame_count != 0) {
        Frame& frame = m_frames[m_frame_count - 1];
        for (std::uint8_t index = 0; index < frame.count; ++index) {
            if (frame.bindings[index].name == name) {
                target = &frame.bindings[index];
                break;
            }
        }
        if (target == nullptr) {
            if (frame.count >= MAX_BINDINGS) {
                return false;
            }
            target = &frame.bindings[frame.count++];
            *target = Binding{name, Value::Nil(), false, false};
        }
    } else {
        for (std::uint8_t index = 0; index < m_global_count; ++index) {
            if (m_globals[index].name == name) {
                target = &m_globals[index];
                break;
            }
        }
        if (target == nullptr) {
            if (m_global_count >= MAX_GLOBALS) {
                return false;
            }
            target = &m_globals[m_global_count++];
            *target = Binding{name, Value::Nil(), false, false};
        }
    }
    const bool was_constant = target->bound && target->constant;
    if (was_constant && !constant) {
        return false;
    }
    target->constant = was_constant || constant;
    if (!target->bound) {
        target->value = Value::Nil();
        target->bound = true;
    }
    // Une nouvelle declaration (`let`) fixe le type de la variable ; une
    // liaison sans annotation (parametre, boucle) garde celui qu'elle avait.
    if (type != nullptr) target->type = *type;
    return Store(target->value, value, checked ? &target->type : nullptr, name);
}

bool Interpreter::IsConstant(NameId name) const {
    for (std::uint8_t frame_index = m_frame_count; frame_index != 0; --frame_index) {
        const Frame& frame = m_frames[frame_index - 1];
        for (std::uint8_t index = 0; index < frame.count; ++index) {
            if (frame.bindings[index].bound && frame.bindings[index].name == name) {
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
    if (Binding* binding = FindBinding(name)) {
        if (binding->constant) {
            return false;
        }
        return Store(binding->value, value, &binding->type, name);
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
                        return Store(object.fields[index].value, value, &object.fields[index].type, name);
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
            if (frame.bindings[index].bound && frame.bindings[index].name == name) {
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

    const aura::kernel::lib::StringView text = m_names.At(name);
    NativeNamespace native = NativeNamespace::None;
    if (ParseNamespace(text, native)) {
        value = Value::Namespace(native);
        return true;
    }
    Builtin builtin = Builtin::Echo;
    if (FindBuiltin(text, builtin)) {
        value = Value::Builtin(builtin);
        return true;
    }

    // Champ d'un objet courant, sans `this.` explicite.
    const NameId self_name = m_names.Find("this");
    if (self_name != INVALID_NAME) {
        Value self;
        for (std::uint8_t frame_index = m_frame_count; frame_index != 0; --frame_index) {
            const Frame& frame = m_frames[frame_index - 1];
            bool found = false;
            for (std::uint8_t index = 0; index < frame.count; ++index) {
                if (frame.bindings[index].bound && frame.bindings[index].name == self_name) {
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
        TypeTag type{};
        if (statement.b != INVALID_NODE && !ResolveType(statement.b, type)) {
            return false;
        }
        Value value;
        if (!EvaluateTyped(statement.a, &type, value)) {
            return false;
        }
        const Node& initializer = m_nodes.At(statement.a);
        const bool uninitialized =
            initializer.kind == NodeKind::NilLiteral && initializer.number == UNINITIALIZED;
        if (!Bind(statement.name, value, statement.c != 0, &type, !uninitialized)) {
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
        const aura::kernel::lib::StringView text =
            iterable.kind == ValueKind::Text ? m_values.Text(iterable)
                                             : aura::kernel::lib::StringView{};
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
    case NodeKind::Drop:
        return DropTarget(statement.a);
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
        if (!PushFrame()) {
            return false;
        }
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
            if (!frame.bindings[index].bound) continue;
            if (!CheckContainer(frame.bindings[index].value, node)) {
                PopFrame();
                return false;
            }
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
        const bool text_enum = (statement.number & ENUM_TEXT) != 0;
        if (text_enum) table.aux = Value::ENUM_TEXT_TYPE;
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
            if (!m_values.MakeTable(entries, 3, member)) {
                return Fail(current, "enum trop grand");
            }
            if (text_enum) member.aux = Value::ENUM_TEXT_ITEM;
            if (!m_values.TableSet(table, item.name, member) ||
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
    function.declaration = node;
    function.parameters = declaration.a;
    function.body = declaration.b;
    function.parameter_count = static_cast<std::uint8_t>(declaration.count);
    function.return_type = declaration.c;
    function.type_params = declaration.kind == NodeKind::FunctionDecl ? declaration.d : INVALID_NODE;
    function.class_type_params = INVALID_NODE;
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
    klass.type_params = declaration.c;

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
            m_functions[function].class_type_params = declaration.c;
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
                    FieldDefinition{item.name, item.a, item.b};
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
    case NodeKind::Answer:
        value = m_answer;
        return true;
    case NodeKind::BoolLiteral:
        value = Value::Bool(expression.number != 0);
        return true;
    case NodeKind::IntLiteral:
        value = IntegerLiteral(node, false);
        return true;
    case NodeKind::FloatLiteral:
        value = Value::Make(ValueKind::Float64, 0, 0, expression.number);
        return true;
    case NodeKind::TextLiteral:
        value = Value::Text(expression.text);
        return true;
    case NodeKind::Variable:
        if (!Lookup(expression.name, value)) {
            aura::kernel::lib::BasicText<120> message;
            message.Append("variable inconnue : ");
            message.Append(m_names.At(expression.name));
            return Fail(node, message.CStr());
        }
        if (value.IsMark()) {
            return FailMark(value, expression.name, node);
        }
        return true;
    case NodeKind::PointerNew: {
        Value target;
        if (!Evaluate(expression.a, target)) {
            return false;
        }
        return MakePointer(target, static_cast<PointerKind>(expression.c), value, node);
    }
    case NodeKind::PointerWeak:
    case NodeKind::PointerRef: {
        Value pointer;
        if (!Evaluate(expression.a, pointer)) {
            return false;
        }
        return BorrowPointer(pointer,
                             expression.kind == NodeKind::PointerWeak ? PointerKind::Weak : PointerKind::Ref,
                             value, node);
    }
    case NodeKind::Move:
        return MoveTarget(expression.a, value);
    case NodeKind::Deref: {
        Value pointer;
        if (!Evaluate(expression.a, pointer)) {
            return false;
        }
        if (!pointer.IsPointer()) {
            return Fail(node, "* attend un pointeur");
        }
        if (!Deref(pointer, value, node)) {
            return false;
        }
        // Lire a travers un pointeur ne transfere rien.
        if (value.IsPointer()) value.number &= ~Value::POINTER_TRANSFER;
        return true;
    }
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
        NormalizeIndex(index);
        if (object.IsPointer() && !Deref(object, object, node)) {
            return false;
        }
        if (object.kind == ValueKind::Table) {
            NameId key = INVALID_NAME;
            if (index.kind == ValueKind::Text) {
                key = m_names.Intern(m_values.Text(index));
            } else if (index.kind == ValueKind::Int) {
                aura::kernel::lib::BasicText<32> text;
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
            const aura::kernel::lib::StringView text = m_values.Text(object);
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
    if (object.IsPointer() && !Deref(object, object, node)) {
        return false;
    }
    const aura::kernel::lib::StringView name = m_names.At(member.name);

    if (object.kind == ValueKind::Namespace) {
        Value method_name;
        if (!MakeText(name, method_name)) {
            return Fail(node, "arena de textes pleine");
        }
        value = Value::NativeMethod(object.Native(), method_name.index);
        return true;
    }
    if (object.kind == ValueKind::Object) {
        if (!CheckObject(object, node)) {
            return false;
        }
        const ObjectNode& instance = m_values.Object(object);
        for (std::uint8_t index = 0; index < instance.field_count; ++index) {
            if (instance.fields[index].name == member.name) {
                value = instance.fields[index].value;
                if (value.IsMark()) {
                    return FailMark(value, member.name, node);
                }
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
    if (object.kind == ValueKind::Text && (name == aura::kernel::lib::StringView{"length"} ||
                                           name == aura::kernel::lib::StringView{"size"})) {
        value = Value::Int(static_cast<std::int64_t>(m_values.Text(object).Size()));
        return true;
    }
    if (object.kind == ValueKind::List && (name == aura::kernel::lib::StringView{"length"} ||
                                           name == aura::kernel::lib::StringView{"size"})) {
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
    if (op == TokenType::Minus && m_nodes.At(expression.a).kind == NodeKind::IntLiteral) {
        // `-9223372036854775808` : le litteral negatif prend le plus petit
        // type signe qui le contient.
        value = IntegerLiteral(expression.a, true);
        if (value.kind != ValueKind::Nil) return true;
        return Fail(node, "litteral entier negatif trop grand (int128 au plus)");
    }
    return UnaryValue(node, op, operand, value);
}

bool Interpreter::UnaryValue(NodeId node, TokenType op, Value operand, Value& value) {
    if (op == TokenType::Not) {
        value = Value::Bool(!Truthy(m_values, operand));
        return true;
    }
    if (!IsNumberKind(operand.kind)) {
        return Fail(node, "operande numerique attendu");
    }
    if (op != TokenType::Minus) {
        value = operand;
        return true;
    }
    if (operand.kind == ValueKind::Int && operand.number != INT64_MIN) {
        value = Value::Int(-operand.number);
        return true;
    }
    aura::kernel::lib::BasicText<96> error;
    return NumberNegate(operand, value, error) ? true : Fail(node, error.CStr());
}

void Interpreter::NormalizeIndex(Value& index) {
    // Tout entier sert d'index : uint8, int32... ramenes a int64.
    if (IsIntegerKind(index.kind) && index.kind != ValueKind::Int) {
        aura::kernel::lib::BasicText<96> ignored;
        Value converted;
        if (ConvertNumber(index, ValueKind::Int, Conversion::Explicit, converted, ignored)) index = converted;
    }
}

Value Interpreter::IntegerLiteral(NodeId node, bool negative) const {
    const Node& literal = m_nodes.At(node);
    WideInteger integer;
    integer.negative = negative;
    integer.magnitude = static_cast<std::uint64_t>(literal.number);
    if (literal.count == 1 && literal.a != INVALID_NODE) {
        integer.magnitude |= static_cast<num::Uint128>(static_cast<std::uint64_t>(m_nodes.At(literal.a).number)) << 64;
    }
    // int64 d'abord (le type des litteraux), puis uint64, int128, uint128.
    static constexpr ValueKind ORDER[] = {ValueKind::Int, ValueKind::Uint64, ValueKind::Int128, ValueKind::Uint128};
    for (const ValueKind kind : ORDER) {
        if (Fits(kind, integer)) return MakeInteger(kind, integer);
    }
    return Value::Nil();
}

bool Interpreter::EvaluateTyped(NodeId node, const TypeTag* type, Value& value) {
    if (type != nullptr && type->pointer == 0 && type->kind == static_cast<std::uint8_t>(ValueKind::Float128) &&
        node != INVALID_NODE) {
        // Litteral decimal vers float128 : motif exact garde par le parseur,
        // sans l'arrondi intermediaire en float64.
        const Node* literal = &m_nodes.At(node);
        bool negative = false;
        if (literal->kind == NodeKind::Unary && static_cast<TokenType>(literal->c) == TokenType::Minus &&
            literal->a != INVALID_NODE && m_nodes.At(literal->a).kind == NodeKind::FloatLiteral) {
            negative = true;
            literal = &m_nodes.At(literal->a);
        }
        if (literal->kind == NodeKind::FloatLiteral && literal->a != INVALID_NODE && literal->b != INVALID_NODE) {
            if (!Step()) return false;
            const num::Uint128 bits =
                (static_cast<num::Uint128>(static_cast<std::uint64_t>(m_nodes.At(literal->b).number)) << 64) |
                static_cast<std::uint64_t>(m_nodes.At(literal->a).number);
            value = MakeFloat(ValueKind::Float128, negative ? num::Negate(num::Float::F128, bits) : bits);
            return true;
        }
    }
    return Evaluate(node, value);
}

bool Interpreter::Arithmetic(NodeId node, TokenType op, Value left, Value right, Value& value) {
    if (left.kind == ValueKind::Int && right.kind == ValueKind::Int && op != TokenType::PowBinary) {
        // Chemin rapide int64, verifie (pas de debordement silencieux).
        std::int64_t result = 0;
        bool overflow = false;
        switch (op) {
        case TokenType::Plus: overflow = __builtin_add_overflow(left.number, right.number, &result); break;
        case TokenType::Minus: overflow = __builtin_sub_overflow(left.number, right.number, &result); break;
        case TokenType::Star: overflow = __builtin_mul_overflow(left.number, right.number, &result); break;
        case TokenType::Slash:
        case TokenType::Percent:
            if (right.number == 0) {
                return Fail(node, op == TokenType::Slash ? "division par zero" : "modulo par zero");
            }
            if (right.number == -1) {
                overflow = op == TokenType::Slash && left.number == INT64_MIN;
                result = op == TokenType::Slash && !overflow ? -left.number : 0;
            } else {
                result = op == TokenType::Slash ? left.number / right.number : left.number % right.number;
            }
            break;
        default: result = left.number ^ right.number; break;
        }
        if (overflow) {
            return Fail(node, "depassement d'entier (int64)");
        }
        value = Value::Int(result);
        return true;
    }
    if (!IsNumberKind(left.kind) || !IsNumberKind(right.kind)) {
        return Fail(node, "operation arithmetique sur des nombres attendue");
    }
    aura::kernel::lib::BasicText<96> error;
    return NumberArithmetic(op, left, right, value, error) ? true : Fail(node, error.CStr());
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

    Value right;
    if (!Evaluate(expression.b, right)) {
        return false;
    }
    return BinaryValues(node, op, left, right, value);
}

bool Interpreter::BinaryValues(NodeId node, TokenType op, Value left, Value right, Value& value) {
    if (op == TokenType::XorBinary) {
        if (IsIntegerKind(left.kind) && IsIntegerKind(right.kind)) {
            return Arithmetic(node, op, left, right, value);
        }
        value = Value::Bool(Truthy(m_values, left) != Truthy(m_values, right));
        return true;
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
        if (left.IsPointer()) {
            Value target;
            if (m_values.LiveCell(left) != nullptr && Deref(left, target, node) &&
                target.kind == ValueKind::Object) {
                class_index = m_values.Object(target).class_index;
            }
        } else if (left.kind == ValueKind::Object) {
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
        } else if (IsNumberKind(left.kind) && IsNumberKind(right.kind)) {
            aura::kernel::lib::BasicText<96> error;
            if (!NumberCompare(left, right, comparison, error)) {
                return Fail(node, error.CStr());
            }
            if (comparison == 2) {
                // NaN : non ordonne, toute comparaison est fausse.
                value = Value::Bool(false);
                return true;
            }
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
        aura::kernel::lib::BasicText<256> text;
        text.Append(m_values.Text(left_text));
        text.Append(m_values.Text(right_text));
        return MakeText(text.View(), value)
                   ? true
                   : Fail(node, "arena de textes pleine");
    }

    if (op == TokenType::PowBinary) {
        if (!IsIntegerKind(left.kind) || !IsIntegerKind(right.kind)) {
            return Fail(node, "puissance entiere positive attendue");
        }
        return Arithmetic(node, op, left, right, value);
    }

    if (op == TokenType::Plus) {
        if (IsNumberKind(left.kind) && IsNumberKind(right.kind)) {
            return Arithmetic(node, op, left, right, value);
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
        aura::kernel::lib::BasicText<256> text;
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

    if (op != TokenType::Minus && op != TokenType::Star && op != TokenType::Slash && op != TokenType::Percent) {
        return Fail(node, "operateur inconnu");
    }
    return Arithmetic(node, op, left, right, value);
}

bool Interpreter::EvaluateAssignment(NodeId node, Value& value) {
    const Node& assignment = m_nodes.At(node);
    const Node& target = m_nodes.At(assignment.a);

    if (target.kind == NodeKind::Variable) {
        if (IsConstant(target.name)) {
            return Fail(node, "affectation d'une constante");
        }
        const Binding* existing = FindBinding(target.name);
        const TypeTag declared = existing != nullptr ? existing->type : TypeTag{};
        if (!EvaluateTyped(assignment.b, &declared, value)) {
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
        if (object.IsPointer() && !Deref(object, object, node)) {
            return false;
        }
        if (object.kind == ValueKind::Table) {
            if (!CheckContainer(value, node)) {
                return false;
            }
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
        if (!CheckObject(object, node)) {
            return false;
        }
        ObjectNode& instance = m_values.MutableObject(object);
        for (std::uint8_t index = 0; index < instance.field_count; ++index) {
            if (instance.fields[index].name == target.name) {
                return Store(instance.fields[index].value, value, &instance.fields[index].type, target.name);
            }
        }
        if (instance.field_count >= ObjectNode::MAX_FIELDS) {
            return Fail(node, "trop de champs dans l'objet");
        }
        instance.fields[instance.field_count++] = Field{target.name, Value::Nil(), TypeTag{}};
        return Store(instance.fields[instance.field_count - 1].value, value);
    }

    if (target.kind == NodeKind::Deref) {
        Value pointer;
        if (!Evaluate(target.a, pointer)) {
            return false;
        }
        if (!Evaluate(assignment.b, value)) {
            return false;
        }
        if (!pointer.IsPointer()) {
            return Fail(node, "* attend un pointeur");
        }
        PointerCell* cell = m_values.LiveCell(pointer);
        if (cell == nullptr) {
            Value ignored;
            return Deref(pointer, ignored, node);
        }
        return Store(cell->target, value);
    }

    if (target.kind == NodeKind::Index) {
        Value object;
        Value index;
        if (!Evaluate(target.a, object) || !Evaluate(target.b, index)) {
            return false;
        }
        NormalizeIndex(index);
        if (!Evaluate(assignment.b, value)) {
            return false;
        }
        if (object.IsPointer() && !Deref(object, object, node)) {
            return false;
        }
        if (!CheckContainer(value, node)) {
            return false;
        }
        if (object.kind == ValueKind::Table) {
            NameId key = INVALID_NAME;
            if (index.kind == ValueKind::Text) {
                key = m_names.Intern(m_values.Text(index));
            } else if (index.kind == ValueKind::Int) {
                aura::kernel::lib::BasicText<32> text;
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
        if (!Evaluate(item.a, items[count]) || !CheckContainer(items[count], current)) {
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
        if (!Evaluate(item.a, entries[count].value) || !CheckContainer(entries[count].value, current)) {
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
        if (object.IsPointer() && !Deref(object, object, call.a)) {
            return false;
        }
        const aura::kernel::lib::StringView method = m_names.At(member->name);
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
            if (method == aura::kernel::lib::StringView{"from"} &&
                (method_name == INVALID_NAME || !m_values.TableGet(object, method_name, callee))) {
                return EnumFrom(object, arguments, count, value, node);
            }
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

bool Interpreter::EnumFrom(Value table, const Value* arguments, std::size_t count, Value& result, NodeId node) {
    if (table.aux != Value::ENUM_TEXT_TYPE) {
        return Fail(node, "from(nom) exige un enum declare avec @text");
    }
    if (count != 1 || arguments[0].kind != ValueKind::Text) {
        return Fail(node, "from attend le nom d'une valeur (texte)");
    }
    // Valeur dont le nom est le texte donne, nil sinon (comme un optionnel).
    result = Value::Nil();
    Value values;
    const NameId values_name = m_names.Find("values");
    if (values_name == INVALID_NAME || !m_values.TableGet(table, values_name, values) ||
        values.kind != ValueKind::List) {
        return true;
    }
    const aura::kernel::lib::StringView wanted = m_values.Text(arguments[0]);
    for (std::size_t index = 0; index < m_values.Count(values); ++index) {
        const Value item = m_values.At(values, index);
        aura::kernel::lib::StringView name;
        if (EnumItemName(m_values, item, name) && name == wanted) {
            result = item;
            return true;
        }
    }
    return true;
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

bool Interpreter::BindParameters(std::uint16_t function_index, const Value* arguments,
                                 std::size_t count) {
    const FunctionDefinition& function = m_functions[function_index];
    NodeId parameter = function.parameters;
    std::size_t index = 0;
    while (parameter != INVALID_NODE) {
        const Node& definition = m_nodes.At(parameter);
        TypeTag type{};
        if (definition.b != INVALID_NODE && !ResolveType(definition.b, type)) {
            return false;
        }
        if (!Bind(definition.name, index < count ? arguments[index] : Value::Nil(), false, &type)) {
            return Fail("trop de variables locales");
        }
        ++index;
        parameter = definition.next;
    }
    return true;
}

bool Interpreter::ExecuteBody(std::uint16_t function_index, Flow& flow) {
    // Unite compilee si le moteur en a une pour ces types d'arguments,
    // l'arbre sinon (meme semantique : engine.cpp).
    bool ran = false;
    if (!RunCompiledBody(function_index, flow, ran)) return false;
    if (ran) return !m_failed;
    return ExecuteList(m_functions[function_index].body, flow);
}

bool Interpreter::InvokeFunction(std::uint16_t function_index, const Value* self, std::uint16_t owner,
                                 const Value* arguments, std::size_t count, Value& result,
                                 const char* too_many) {
    result = Value::Nil();
    if (function_index >= m_function_count) {
        return Fail("fonction inconnue");
    }
    if (count > m_functions[function_index].parameter_count) {
        return Fail(too_many);
    }
    if (!PushFrame()) {
        return false;
    }
    m_frames[m_frame_count - 1].type_params[0] = m_functions[function_index].type_params;
    m_frames[m_frame_count - 1].type_params[1] = m_functions[function_index].class_type_params;
    if (self != nullptr) {
        const NameId self_name = m_names.Intern("this");
        const NameId super_name = m_names.Intern("super");
        if (!Bind(self_name, *self) || !Bind(super_name, Value::Super(self->index, owner))) {
            PopFrame();
            return Fail("trop de variables locales");
        }
    }
    if (!BindParameters(function_index, arguments, count)) {
        PopFrame();
        return false;
    }
    Flow flow = Flow::Normal;
    const bool ok = ExecuteBody(function_index, flow);
    if (ok && flow == Flow::Return) {
        result = m_return_value;
    }
    m_return_value = Value::Nil();
    // Le type de retour se resout dans la portee de la fonction (parametres
    // de template), avant qu'elle ne se ferme.
    TypeTag returned{};
    const bool typed = ok && m_functions[function_index].return_type != INVALID_NODE;
    const bool resolved = !typed || ResolveType(m_functions[function_index].return_type, returned);
    PopFrame(ok ? &result : nullptr);
    if (typed && resolved && !m_failed && !Conforms(returned, result)) {
        const Value rejected = result;
        result = Value::Nil();
        (void)FailType(returned, rejected, INVALID_NAME, "valeur de retour");
        if (rejected.IsOwning() && rejected.InTransfer()) (void)Release(rejected);
        return false;
    }
    return ok && resolved && !m_failed;
}

bool Interpreter::CallFunction(std::uint16_t function_index,
                               const Value* arguments, std::size_t count,
                               Value& result) {
    return InvokeFunction(function_index, nullptr, 0, arguments, count, result,
                          "trop d'arguments pour la fonction");
}

bool Interpreter::CallClass(std::uint16_t class_index, const Value* arguments,
                            std::size_t count, Value& result) {
    return Instantiate(class_index, arguments, count, result);
}

bool Interpreter::EvaluateField(const FieldDefinition& field, const TypeTag& type, Value& value) {
    value = Value::Nil();
    return field.initializer == INVALID_NODE || EvaluateTyped(field.initializer, &type, value);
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

    if (!PushFrame()) {
        return false;
    }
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
        m_frames[m_frame_count - 1].type_params[0] = klass.type_params;
        for (std::uint8_t field_index = 0; field_index < klass.field_count;
             ++field_index) {
            const FieldDefinition& field = klass.fields[field_index];
            TypeTag type{};
            if (field.type != INVALID_NODE && !ResolveType(field.type, type)) {
                PopFrame();
                return false;
            }
            Value initial = Value::Nil();
            if (!EvaluateField(field, type, initial)) {
                PopFrame();
                return false;
            }
            ObjectNode& instance = m_values.MutableObject(object);
            Value* slot = nullptr;
            TypeTag* slot_type = nullptr;
            for (std::uint8_t index = 0; index < instance.field_count; ++index) {
                if (instance.fields[index].name == field.name) {
                    slot = &instance.fields[index].value;
                    slot_type = &instance.fields[index].type;
                    break;
                }
            }
            if (slot == nullptr) {
                if (instance.field_count >= ObjectNode::MAX_FIELDS) {
                    PopFrame();
                    return Fail("trop de champs dans l'objet");
                }
                instance.fields[instance.field_count] = Field{field.name, Value::Nil(), TypeTag{}};
                slot_type = &instance.fields[instance.field_count].type;
                slot = &instance.fields[instance.field_count++].value;
            }
            // Un champ redeclare par une classe derivee prend son type.
            if (field.type != INVALID_NODE) *slot_type = type;
            if (!Store(*slot, initial, slot_type, field.name)) {
                PopFrame();
                return false;
            }
        }
    }

    const NameId init_name = m_names.Intern("init");
    std::uint16_t init_function = 0;
    std::uint16_t init_owner = 0;
    if (FindMethod(class_index, init_name, init_function, &init_owner)) {
        if (count > m_functions[init_function].parameter_count) {
            PopFrame();
            return Fail("trop d'arguments pour init");
        }
        const NameId super_name = m_names.Intern("super");
        if (!Bind(super_name, Value::Super(object.index, init_owner))) {
            PopFrame();
            return Fail("trop de variables locales");
        }
        if (!BindParameters(init_function, arguments, count)) {
            PopFrame();
            return false;
        }
        Flow flow = Flow::Normal;
        if (!ExecuteBody(init_function, flow)) {
            PopFrame();
            return false;
        }
        m_return_value = Value::Nil();
    }

    PopFrame();
    result = object;
    return !m_failed;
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
                return Store(klass.static_fields[index].value, value);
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

bool Interpreter::CallSuperMethod(Value super, aura::kernel::lib::StringView method,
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
    const Value self = Value::Object(super.index);
    return InvokeFunction(function, &self, defining, arguments, count, result,
                          "trop d'arguments pour la methode de super");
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

bool Interpreter::CallValueMethod(Value object, aura::kernel::lib::StringView method,
                                  const Value* arguments, std::size_t count,
                                  Value& result) {
    const bool has = count != 0;

    if (object.kind == ValueKind::Text) {
        const aura::kernel::lib::StringView text = m_values.Text(object);
        if (method == aura::kernel::lib::StringView{"length"} || method == aura::kernel::lib::StringView{"size"}) {
            result = Value::Int(static_cast<std::int64_t>(text.Size()));
            return true;
        }
        if (method == aura::kernel::lib::StringView{"to_string"} || method == aura::kernel::lib::StringView{"str"}) {
            result = object;
            return true;
        }
        if (method == aura::kernel::lib::StringView{"upper"} || method == aura::kernel::lib::StringView{"lower"}) {
            aura::kernel::lib::BasicText<256> converted;
            const bool upper = method == aura::kernel::lib::StringView{"upper"};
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
        if (method == aura::kernel::lib::StringView{"contains"}) {
            if (!has) return Fail("contains attend un argument");
            Value argument_text;
            if (!ToText(arguments[0], argument_text)) return false;
            result = Value::Bool(TextContains(text, m_values.Text(argument_text)));
            return true;
        }
        if (method == aura::kernel::lib::StringView{"trim"}) {
            aura::kernel::lib::BasicText<256> converted;
            converted.Assign(text);
            converted.Trim();
            return MakeText(converted.View(), result);
        }
        if (method == aura::kernel::lib::StringView{"split"}) {
            if (!has) return Fail("split attend un separateur");
            Value separator_text;
            if (!ToText(arguments[0], separator_text)) return false;
            const aura::kernel::lib::StringView separator = m_values.Text(separator_text);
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
        if (method == aura::kernel::lib::StringView{"sub"} ||
            method == aura::kernel::lib::StringView{"substring"}) {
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
        if (method == aura::kernel::lib::StringView{"length"} || method == aura::kernel::lib::StringView{"size"} ||
            method == aura::kernel::lib::StringView{"count"}) {
            result = Value::Int(
                static_cast<std::int64_t>(m_values.TableCount(object)));
            return true;
        }
        if (method == aura::kernel::lib::StringView{"has"}) {
            if (!has || arguments[0].kind != ValueKind::Text) {
                return Fail("has attend une cle texte");
            }
            const NameId key = m_names.Find(m_values.Text(arguments[0]));
            Value ignored;
            result = Value::Bool(key != INVALID_NAME &&
                                 m_values.TableGet(object, key, ignored));
            return true;
        }
        if (method == aura::kernel::lib::StringView{"keys"} ||
            method == aura::kernel::lib::StringView{"values"}) {
            Value items[ValueArena::LIST_CAPACITY]{};
            std::size_t item_count = 0;
            const std::size_t table_count = m_values.TableCount(object);
            for (std::size_t index = 0;
                 index < table_count && item_count < ValueArena::LIST_CAPACITY;
                 ++index) {
                const TableEntry entry = m_values.TableAt(object, index);
                if (method == aura::kernel::lib::StringView{"keys"}) {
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
        if (method == aura::kernel::lib::StringView{"length"} || method == aura::kernel::lib::StringView{"size"} ||
            method == aura::kernel::lib::StringView{"count"}) {
            result = Value::Int(static_cast<std::int64_t>(m_values.Count(object)));
            return true;
        }
        if (method == aura::kernel::lib::StringView{"push"} || method == aura::kernel::lib::StringView{"add"}) {
            if (!has) return Fail("push attend un argument");
            if (!CheckContainer(arguments[0])) return false;
            if (!m_values.Push(object, arguments[0])) {
                return Fail("liste pleine");
            }
            result = object;
            return true;
        }
        if (method == aura::kernel::lib::StringView{"get"} || method == aura::kernel::lib::StringView{"at"}) {
            if (!has || arguments[0].kind != ValueKind::Int) {
                return Fail("get attend un index entier");
            }
            result = m_values.At(object, static_cast<std::size_t>(arguments[0].number));
            return true;
        }
        if (method == aura::kernel::lib::StringView{"first"}) {
            result = m_values.At(object, 0);
            return true;
        }
        if (method == aura::kernel::lib::StringView{"last"}) {
            const std::size_t list_count = m_values.Count(object);
            result = list_count != 0 ? m_values.At(object, list_count - 1)
                                     : Value::Nil();
            return true;
        }
        if (method == aura::kernel::lib::StringView{"contains"}) {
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
        if (method == aura::kernel::lib::StringView{"join"}) {
            aura::kernel::lib::BasicText<256> joined;
            aura::kernel::lib::StringView separator;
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
        if (!CheckObject(object)) {
            return false;
        }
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
        return InvokeFunction(function, &object, owner, arguments, count, result,
                              "trop d'arguments pour la methode");
    }

    return Fail("methode sur un type non pris en charge");
}

// ============================================================================
// NATIF
// ============================================================================

bool Interpreter::CallNative(NativeNamespace ns, aura::kernel::lib::StringView method,
                             const Value* arguments, std::size_t count,
                             Value& result) {
    if (m_host == nullptr) {
        return Fail("aucun hote systeme lie");
    }
    aura::kernel::lib::Text error;
    if (!m_host->Call(ns, method, arguments, count, m_values, result, error)) {
        return Fail(error.CStr());
    }
    return true;
}

bool Interpreter::CastBuiltin(ValueKind target, const Value* arguments, std::size_t count, Value& result) {
    if (count == 0) {
        result = MakeInteger(target, WideInteger{});
        if (IsFloatKind(target)) result = MakeFloat(target, 0);
        return true;
    }
    aura::kernel::lib::BasicText<96> error;
    const Value argument = arguments[0];
    if (argument.kind == ValueKind::Text) {
        if (!ParseNumber(m_values.Text(argument), target, result, error)) return Fail(error.CStr());
        return true;
    }
    if (!ConvertNumber(argument, target, Conversion::Explicit, result, error)) return Fail(error.CStr());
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
            if (index != 0) AppendOutput(*m_output, " ");
            Value text;
            if (!ToText(arguments[index], text)) return false;
            AppendOutput(*m_output, m_values.Text(text));
        }
        AppendOutput(*m_output, "\n");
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
        if (IsNumberKind(arguments[0].kind)) {
            return CastBuiltin(ValueKind::Int, arguments, count, result);
        }
        if (arguments[0].kind == ValueKind::Text) {
            std::int64_t parsed = 0;
            if (!aura::kernel::lib::ParseInt(m_values.Text(arguments[0]), parsed)) {
                return Fail("conversion entiere impossible");
            }
            result = Value::Int(parsed);
            return true;
        }
        return Fail("conversion entiere impossible");
    }
    case Builtin::Alive:
    case Builtin::Lock:
    case Builtin::Refs:
        return PointerBuiltin(builtin, arguments, count, result);
    case Builtin::Compile:
    case Builtin::Disasm:
    case Builtin::Engine:
        return CompilerBuiltin(builtin, arguments, count, result);
    case Builtin::Type: {
        if (count == 0) {
            result = Value::Nil();
            return true;
        }
        if (arguments[0].IsPointer()) {
            static constexpr const char* NAMES[4] = {"own", "share", "weak", "ref"};
            return MakeText(aura::kernel::lib::StringView{NAMES[static_cast<std::size_t>(arguments[0].Pointee())]},
                            result);
        }
        if (!MakeText(aura::kernel::lib::StringView{KindName(arguments[0].kind)}, result)) {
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
    case Builtin::Help:
        return Help(arguments, count, result);
    case Builtin::Run: {
        if (count != 1 || arguments[0].kind != ValueKind::Text) {
            return Fail("run attend un chemin : run(\"script.aura\")");
        }
        return RunScript(m_values.Text(arguments[0]), result);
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
        aura::kernel::lib::BasicText<256> separator;
        if (count > 1) {
            Value text;
            if (!ToText(arguments[1], text)) return false;
            separator.Append(m_values.Text(text));
        }
        aura::kernel::lib::BasicText<256> joined;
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
        const aura::kernel::lib::StringView format = m_values.Text(arguments[0]);
        aura::kernel::lib::BasicText<256> output;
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
    default: {
        ValueKind cast = ValueKind::Nil;
        if (CastTarget(builtin, cast)) {
            return CastBuiltin(cast, arguments, count, result);
        }
        break;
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
    aura::kernel::lib::BasicText<256> description;
    if (!Describe(m_values, m_names, value, description)) {
        return Fail("valeur non convertible");
    }
    return MakeText(description.View(), text);
}

bool Interpreter::MakeText(aura::kernel::lib::StringView text, Value& value) {
    if (!m_values.MakeText(text, value)) {
        return Fail("arena de textes pleine");
    }
    return true;
}

} /* namespace aura::shell::lang */
