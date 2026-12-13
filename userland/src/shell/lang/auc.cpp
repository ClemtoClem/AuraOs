/**
 * @file auc.cpp
 * @brief Fichiers compiles `.auc` : ecriture par compile(), chargement par run().
 *
 * ## Format (petit-boutiste, version 1)
 * ```text
 * en-tete   "AUC1" | version u16 | reserve u16 | taille u32 | crc32 u32 (du reste)
 * noms      nombre u16, puis longueur u8 + octets
 * source    longueur u32 + octets (texte du script)
 * arbre     noeuds u16 | empreinte u32 | programme u16 (relatif)
 * unites    nombre u16, puis pour chacune :
 *           fonction u16 (relative, FFFF : programme) | arguments u8 | signature 8 x u8
 *           generique u8 | registres u8 | taille source u16
 *           instructions u16 + 8 octets chacune | origines (u16 relatives)
 *           constantes u16 + (nature u8, aux u16, nombre i64, haut i64 ; texte :
 *           nombre = noeud TextLiteral relatif) | noms u16 + index | locales u16 + index
 * ```
 *
 * ## Confiance
 * Un fichier peut avoir ete fabrique a la main : rien de ce qu'il contient
 * n'est cru sur parole. L'arbre n'y figure pas : le parseur le reconstruit a
 * partir du source (rapide et deterministe), son empreinte doit egaler celle
 * du fichier, ce qui garantit que l'IR designe les memes noeuds. Chaque unite
 * passe ensuite par `Verify` (registres, cibles, constantes, natures des
 * noeuds). Ni l'analyse statique ni la compilation ne sont refaites.
 */

#include <cstdint>

#include "shell/lang/compiler.hpp"
#include "shell/lang/interpreter.hpp"
#include "shell/lang/parser.hpp"

namespace aura::shell::lang {

namespace {

    using aura::kernel::lib::String;
    using aura::kernel::lib::StringView;

    constexpr char MAGIC[4] = {'A', 'U', 'C', '1'};
    constexpr std::uint16_t VERSION = 1;
    constexpr std::size_t HEADER = 16;

    [[nodiscard]] std::uint32_t Crc32(const std::uint8_t* data, std::size_t size, std::uint32_t crc = 0) {
        crc = ~crc;
        for (std::size_t index = 0; index < size; ++index) {
            crc ^= data[index];
            for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
        return ~crc;
    }

    class Writer {
    public:
        explicit Writer(String& output) : m_output(output) {}
        void U8(std::uint8_t value) { m_output.PushBack(static_cast<char>(value)); }
        void U16(std::uint16_t value) {
            U8(static_cast<std::uint8_t>(value));
            U8(static_cast<std::uint8_t>(value >> 8));
        }
        void U32(std::uint32_t value) {
            U16(static_cast<std::uint16_t>(value));
            U16(static_cast<std::uint16_t>(value >> 16));
        }
        void U64(std::uint64_t value) {
            U32(static_cast<std::uint32_t>(value));
            U32(static_cast<std::uint32_t>(value >> 32));
        }
        void Bytes(StringView text) { m_output.Append(text); }

    private:
        String& m_output;
    };

    class Reader {
    public:
        Reader(const std::uint8_t* data, std::size_t size) : m_data(data), m_size(size) {}
        [[nodiscard]] bool Ok() const { return m_ok; }
        std::uint8_t U8() {
            if (m_position >= m_size) {
                m_ok = false;
                return 0;
            }
            return m_data[m_position++];
        }
        std::uint16_t U16() {
            const std::uint16_t low = U8();
            return static_cast<std::uint16_t>(low | (static_cast<std::uint16_t>(U8()) << 8));
        }
        std::uint32_t U32() {
            const std::uint32_t low = U16();
            return low | (static_cast<std::uint32_t>(U16()) << 16);
        }
        std::uint64_t U64() {
            const std::uint64_t low = U32();
            return low | (static_cast<std::uint64_t>(U32()) << 32);
        }
        StringView Bytes(std::size_t count) {
            if (count > m_size - m_position) {
                m_ok = false;
                return StringView{};
            }
            const StringView view{reinterpret_cast<const char*>(m_data + m_position), count};
            m_position += count;
            return view;
        }
        [[nodiscard]] bool AtEnd() const { return m_position == m_size; }

    private:
        const std::uint8_t* m_data;
        std::size_t m_size;
        std::size_t m_position = 0;
        bool m_ok = true;
    };

    /// Champ `field` (0 = a ... 3 = d) d'un noeud de nature `kind` : reference
    /// a un noeud (relative dans l'empreinte) ou drapeau (brut).
    [[nodiscard]] bool IsNodeField(NodeKind kind, int field) {
        switch (field) {
        case 0: return true;
        case 1: return kind != NodeKind::ClassDecl;
        case 2:
            return kind == NodeKind::If || kind == NodeKind::FunctionDecl || kind == NodeKind::Lambda ||
                   kind == NodeKind::ClassDecl || kind == NodeKind::NewClass;
        default: return kind == NodeKind::FunctionDecl;
        }
    }

    /// Empreinte de l'arbre [start, end) : nature, ligne, tous les champs
    /// (references relatives, drapeaux bruts) et noms. Les identifiants de
    /// noms et de textes changent d'une session a l'autre, pas leur contenu.
    [[nodiscard]] std::uint32_t Fingerprint(const NodeArena& nodes, const NamePool& names, NodeId start, NodeId end) {
        std::uint32_t crc = 0;
        for (NodeId id = start; id < end; ++id) {
            const Node& node = nodes.At(id);
            std::uint8_t fields[24]{};
            fields[0] = static_cast<std::uint8_t>(node.kind);
            fields[1] = static_cast<std::uint8_t>(node.line);
            fields[2] = static_cast<std::uint8_t>(node.line >> 8);
            fields[3] = static_cast<std::uint8_t>(node.count);
            fields[4] = static_cast<std::uint8_t>(node.count >> 8);
            const std::uint16_t next = node.next == INVALID_NODE ? INVALID_NODE : static_cast<std::uint16_t>(node.next - start);
            fields[5] = static_cast<std::uint8_t>(next);
            fields[6] = static_cast<std::uint8_t>(next >> 8);
            const auto number = static_cast<std::uint64_t>(node.number);
            for (int byte = 0; byte < 8; ++byte) fields[7 + byte] = static_cast<std::uint8_t>(number >> (8 * byte));
            const std::uint16_t raw[4] = {node.a, node.b, node.c, node.d};
            for (int field = 0; field < 4; ++field) {
                std::uint16_t value = raw[field];
                if (IsNodeField(node.kind, field) && value != INVALID_NODE) value = static_cast<std::uint16_t>(value - start);
                fields[15 + 2 * field] = static_cast<std::uint8_t>(value);
                fields[16 + 2 * field] = static_cast<std::uint8_t>(value >> 8);
            }
            crc = Crc32(fields, 23, crc);
            if (node.name != INVALID_NAME) {
                const StringView name = names.At(node.name);
                crc = Crc32(reinterpret_cast<const std::uint8_t*>(name.Data()), name.Size(), crc);
            }
            const std::uint8_t separator = 0;
            crc = Crc32(&separator, 1, crc);
        }
        return crc;
    }

    [[nodiscard]] bool EndsWith(StringView text, StringView suffix) {
        return text.Size() >= suffix.Size() && text.Sub(text.Size() - suffix.Size(), suffix.Size()) == suffix;
    }

} /* namespace */

bool IsCompiledPath(StringView path) { return EndsWith(path, StringView{".auc"}); }

bool Interpreter::WriteCompiled(StringView path, StringView source, NodeId program, NodeId start, NodeId end,
                                aura::kernel::lib::Text& error) {
    if (m_host == nullptr) {
        error.Assign("aucun hote systeme lie");
        return false;
    }
    // Table des noms : ceux des unites (variables, locales).
    aura::kernel::lib::Vector<NameId> names;
    const auto name_index = [&names](NameId name) {
        for (std::size_t index = 0; index < names.GetSize(); ++index) {
            if (names[index] == name) return static_cast<std::uint16_t>(index);
        }
        names.PushBack(name);
        return static_cast<std::uint16_t>(names.GetSize() - 1);
    };
    const auto relative = [start, end](NodeId node) {
        return node == INVALID_NODE || node < start || node >= end ? INVALID_NODE
                                                                   : static_cast<NodeId>(node - start);
    };

    aura::kernel::lib::Vector<const Unit*> units;
    if (m_pending_program != nullptr) units.PushBack(m_pending_program);
    for (std::size_t index = 0; index < m_units.GetSize(); ++index) {
        if (m_units[index]->function >= start && m_units[index]->function < end) units.PushBack(m_units[index]);
    }

    String body;
    Writer unit_writer(body);
    unit_writer.U16(static_cast<std::uint16_t>(units.GetSize()));
    for (std::size_t index = 0; index < units.GetSize(); ++index) {
        const Unit& unit = *units[index];
        unit_writer.U16(unit.function == INVALID_NODE ? INVALID_NODE : relative(unit.function));
        unit_writer.U8(unit.argument_count);
        for (const std::uint8_t kind : unit.signature) unit_writer.U8(kind);
        unit_writer.U8(unit.generic ? 1 : 0);
        unit_writer.U8(unit.registers);
        unit_writer.U16(unit.source_size);
        unit_writer.U16(static_cast<std::uint16_t>(unit.code.GetSize()));
        for (std::size_t pc = 0; pc < unit.code.GetSize(); ++pc) {
            const Instruction& instruction = unit.code[pc];
            unit_writer.U8(static_cast<std::uint8_t>(instruction.op));
            unit_writer.U8(instruction.a);
            unit_writer.U8(instruction.b);
            unit_writer.U8(instruction.c);
            // Noeuds designes par l'instruction : relatifs.
            std::int32_t imm = instruction.imm;
            if ((instruction.op == Op::Let || instruction.op == Op::EvalNode || instruction.op == Op::ExecNode) &&
                imm >= 0) {
                imm = relative(static_cast<NodeId>(imm));
            }
            unit_writer.U32(static_cast<std::uint32_t>(imm));
        }
        for (std::size_t pc = 0; pc < unit.origins.GetSize(); ++pc) unit_writer.U16(relative(unit.origins[pc]));
        unit_writer.U16(static_cast<std::uint16_t>(unit.constants.GetSize()));
        for (std::size_t constant = 0; constant < unit.constants.GetSize(); ++constant) {
            const Value value = unit.constants[constant];
            std::int64_t number = value.number;
            if (value.kind == ValueKind::Text) {
                // Le texte est celui d'un litteral : on designe son noeud.
                number = -1;
                for (NodeId node = start; node < end; ++node) {
                    const Node& literal = m_nodes.At(node);
                    if (literal.kind == NodeKind::TextLiteral && literal.text == value.index) {
                        number = node - start;
                        break;
                    }
                }
                if (number < 0) {
                    error.Assign("compile : constante texte sans litteral");
                    return false;
                }
            }
            unit_writer.U8(static_cast<std::uint8_t>(value.kind));
            unit_writer.U16(value.aux);
            unit_writer.U64(static_cast<std::uint64_t>(number));
            unit_writer.U64(static_cast<std::uint64_t>(value.high));
        }
        unit_writer.U16(static_cast<std::uint16_t>(unit.names.GetSize()));
        for (std::size_t name = 0; name < unit.names.GetSize(); ++name) unit_writer.U16(name_index(unit.names[name]));
        unit_writer.U16(static_cast<std::uint16_t>(unit.locals.GetSize()));
        for (std::size_t local = 0; local < unit.locals.GetSize(); ++local) unit_writer.U16(name_index(unit.locals[local]));
    }
    if (names.GetSize() > 0xFFFF) {
        error.Assign("compile : trop de noms");
        return false;
    }

    String rest;
    Writer writer(rest);
    writer.U16(static_cast<std::uint16_t>(names.GetSize()));
    for (std::size_t index = 0; index < names.GetSize(); ++index) {
        const StringView name = m_names.At(names[index]);
        writer.U8(static_cast<std::uint8_t>(name.Size() > 255 ? 255 : name.Size()));
        writer.Bytes(name.Sub(0, 255));
    }
    writer.U32(static_cast<std::uint32_t>(source.Size()));
    writer.Bytes(source);
    writer.U16(static_cast<std::uint16_t>(end - start));
    writer.U32(Fingerprint(m_nodes, m_names, start, end));
    writer.U16(relative(program));
    writer.Bytes(body.View());
    if (rest.GetLength() + HEADER > MAX_COMPILED_BYTES) {
        error.Assign("compile : fichier compile trop grand");
        return false;
    }

    String file;
    Writer header(file);
    header.Bytes(StringView{MAGIC, 4});
    header.U16(VERSION);
    header.U16(0);
    header.U32(static_cast<std::uint32_t>(rest.GetLength() + HEADER));
    header.U32(Crc32(reinterpret_cast<const std::uint8_t*>(rest.View().Data()), rest.GetLength()));
    file.Append(rest.View());
    return m_host->WriteFile(path, file.View(), error);
}

bool Interpreter::RunCompiled(StringView bytes, Value& result) {
    result = Value::Nil();
    const auto* data = reinterpret_cast<const std::uint8_t*>(bytes.Data());
    if (bytes.Size() < HEADER || StringView{bytes.Data(), 4} != StringView{MAGIC, 4}) {
        return Fail("fichier .auc invalide : signature absente");
    }
    Reader header(data, HEADER);
    (void)header.Bytes(4);
    const std::uint16_t version = header.U16();
    (void)header.U16();
    const std::uint32_t size = header.U32();
    const std::uint32_t crc = header.U32();
    if (version != VERSION) return Fail("fichier .auc d'une autre version : recompilez-le");
    if (size != bytes.Size()) return Fail("fichier .auc tronque");
    if (Crc32(data + HEADER, bytes.Size() - HEADER) != crc) return Fail("fichier .auc corrompu (somme CRC32)");

    Reader reader(data + HEADER, bytes.Size() - HEADER);
    const std::uint16_t name_count = reader.U16();
    aura::kernel::lib::Vector<NameId> names;
    for (std::uint16_t index = 0; index < name_count && reader.Ok(); ++index) {
        const StringView name = reader.Bytes(reader.U8());
        const NameId id = reader.Ok() ? m_names.Intern(name) : INVALID_NAME;
        if (id == INVALID_NAME) return Fail("fichier .auc invalide : noms");
        names.PushBack(id);
    }
    const std::uint32_t source_size = reader.U32();
    if (source_size > MAX_SCRIPT_BYTES) return Fail("fichier .auc invalide : source trop long");
    const String source{reader.Bytes(source_size)};
    const std::uint16_t node_count = reader.U16();
    const std::uint32_t fingerprint = reader.U32();
    const std::uint16_t program_offset = reader.U16();
    if (!reader.Ok()) return Fail("fichier .auc tronque");

    // Arbre reconstruit par le parseur, compare a l'empreinte.
    m_lexer.Reset(source.View());
    if (!m_lexer.Scan()) return Fail("fichier .auc invalide : source illisible");
    const std::size_t start = m_nodes.Count();
    NodeId program = INVALID_NODE;
    {
        Parser parser(m_lexer, m_nodes, m_names, m_values);
        if (!parser.Parse(program)) {
            m_nodes.Rewind(start);
            return Fail("fichier .auc invalide : source illisible");
        }
    }
    const std::size_t end = m_nodes.Count();
    const auto fail = [this, start](const char* message) {
        m_nodes.Rewind(start);
        return Fail(message);
    };
    if (end - start != node_count ||
        (program == INVALID_NODE ? program_offset != INVALID_NODE : program - start != program_offset) ||
        Fingerprint(m_nodes, m_names, static_cast<NodeId>(start), static_cast<NodeId>(end)) != fingerprint) {
        return fail("fichier .auc d'une autre version du langage : recompilez-le");
    }
    if (m_sources.GetSize() >= MAX_SOURCES) return fail("trop de scripts lances par une meme commande");

    const auto absolute = [start, end](std::uint32_t relative, NodeId& node) {
        if (relative == INVALID_NODE) {
            node = INVALID_NODE;
            return true;
        }
        if (relative >= end - start) return false;
        node = static_cast<NodeId>(start + relative);
        return true;
    };

    aura::kernel::lib::Vector<Unit*> loaded;
    Unit* program_unit = nullptr;
    const auto discard = [&loaded, &program_unit]() {
        for (std::size_t index = 0; index < loaded.GetSize(); ++index) delete loaded[index];
        delete program_unit;
    };
    const std::uint16_t unit_count = reader.U16();
    for (std::uint16_t index = 0; index < unit_count && reader.Ok(); ++index) {
        auto* unit = new Unit();
        if (unit == nullptr) {
            discard();
            return fail("memoire insuffisante");
        }
        bool valid = absolute(reader.U16(), unit->function);
        unit->argument_count = reader.U8();
        for (std::uint8_t& kind : unit->signature) kind = reader.U8();
        unit->generic = reader.U8() != 0;
        unit->registers = reader.U8();
        unit->source_size = reader.U16();
        const std::uint16_t code_size = reader.U16();
        for (std::uint16_t pc = 0; pc < code_size && reader.Ok(); ++pc) {
            Instruction instruction;
            const std::uint8_t op = reader.U8();
            valid = valid && op < static_cast<std::uint8_t>(Op::Count_);
            instruction.op = static_cast<Op>(op);
            instruction.a = reader.U8();
            instruction.b = reader.U8();
            instruction.c = reader.U8();
            instruction.imm = static_cast<std::int32_t>(reader.U32());
            if ((instruction.op == Op::Let || instruction.op == Op::EvalNode || instruction.op == Op::ExecNode)) {
                NodeId node = INVALID_NODE;
                valid = valid && instruction.imm >= 0 && absolute(static_cast<std::uint32_t>(instruction.imm), node) &&
                        node != INVALID_NODE;
                instruction.imm = node;
            }
            unit->code.PushBack(instruction);
        }
        for (std::uint16_t pc = 0; pc < code_size && reader.Ok(); ++pc) {
            NodeId origin = INVALID_NODE;
            valid = valid && absolute(reader.U16(), origin);
            unit->origins.PushBack(origin);
        }
        const std::uint16_t constant_count = reader.U16();
        for (std::uint16_t constant = 0; constant < constant_count && reader.Ok(); ++constant) {
            Value value;
            value.kind = static_cast<ValueKind>(reader.U8());
            value.aux = reader.U16();
            value.number = static_cast<std::int64_t>(reader.U64());
            value.high = static_cast<std::int64_t>(reader.U64());
            if (value.kind == ValueKind::Text) {
                NodeId literal = INVALID_NODE;
                valid = valid && value.number >= 0 && absolute(static_cast<std::uint32_t>(value.number), literal) &&
                        literal != INVALID_NODE && m_nodes.At(literal).kind == NodeKind::TextLiteral;
                value = valid ? Value::Text(m_nodes.At(literal).text) : Value::Nil();
            } else if (!IsNumberKind(value.kind) && value.kind != ValueKind::Bool && value.kind != ValueKind::Nil) {
                valid = false;
            }
            unit->constants.PushBack(value);
        }
        const std::uint16_t unit_names = reader.U16();
        for (std::uint16_t name = 0; name < unit_names && reader.Ok(); ++name) {
            const std::uint16_t at = reader.U16();
            valid = valid && at < names.GetSize();
            unit->names.PushBack(at < names.GetSize() ? names[at] : INVALID_NAME);
        }
        const std::uint16_t locals = reader.U16();
        valid = valid && locals + 8u < MAX_BINDINGS;
        for (std::uint16_t local = 0; local < locals && reader.Ok(); ++local) {
            const std::uint16_t at = reader.U16();
            valid = valid && at < names.GetSize();
            unit->locals.PushBack(at < names.GetSize() ? names[at] : INVALID_NAME);
        }
        if (unit->function == INVALID_NODE) {
            valid = valid && unit->locals.GetSize() == 0;  // le programme n'a pas de locales
        } else {
            const NodeKind kind = m_nodes.At(unit->function).kind;
            valid = valid && (kind == NodeKind::FunctionDecl || kind == NodeKind::Lambda) && unit->argument_count <= 8;
        }
        aura::kernel::lib::BasicText<96> problem;
        if (!valid || !reader.Ok() || !Verify(*unit, m_nodes, problem)) {
            delete unit;
            discard();
            aura::kernel::lib::BasicText<160> message;
            message.Append("fichier .auc invalide : ");
            message.Append(problem.Empty() ? StringView{"unite mal formee"} : problem.View());
            return fail(message.CStr());
        }
        if (unit->function == INVALID_NODE) {
            if (program_unit != nullptr) {
                delete unit;
                discard();
                return fail("fichier .auc invalide : deux programmes");
            }
            program_unit = unit;
        } else {
            loaded.PushBack(unit);
        }
    }
    if (!reader.Ok() || !reader.AtEnd()) {
        discard();
        return fail("fichier .auc invalide : sections");
    }

    ParsedSource parsed;
    parsed.start = static_cast<NodeId>(start);
    parsed.end = static_cast<NodeId>(end);
    parsed.source = source;
    m_sources.PushBack(static_cast<ParsedSource&&>(parsed));
    for (std::size_t index = 0; index < loaded.GetSize(); ++index) {
        if (m_units.GetSize() >= MAX_UNITS) {
            delete loaded[index];
            continue;
        }
        m_units.PushBack(loaded[index]);
    }

    Flow flow = Flow::Normal;
    bool ran = false;
    bool ok = program_unit == nullptr || RunProgramUnit(*program_unit, flow, ran);
    delete program_unit;
    if (ok && !ran) ok = ExecuteList(program, flow);
    if (!ok) return false;
    if (flow == Flow::Return) result = m_return_value;
    return !m_failed;
}

} /* namespace aura::shell::lang */
