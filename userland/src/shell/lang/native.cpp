/**
 * @file native.cpp
 * @brief Moteur natif d'Aura Shell : traduction de l'IR en code machine
 *        x86_64, aarch64 et riscv64 (JIT par gabarits).
 *
 * ## Principe
 * Chaque instruction de l'IR devient une sequence de code machine :
 * - en ligne : constantes, copies, entiers int64 (addition, soustraction,
 *   increment, comparaison et branchement) avec garde de nature et detection
 *   du debordement, sauts directs et etape du budget sur les sauts arriere ;
 * - sinon, et des qu'une garde echoue : appel de `NativeHelpers::execute`,
 *   qui execute l'instruction exactement comme le bytecode (`ExecuteOne`).
 * La semantique est donc celle du bytecode, a la vitesse du code machine sur
 * les chemins chauds. Les sauts dont la cible depend de l'execution (repli
 * d'un branchement, iteration, instruction deleguee) passent par une table
 * d'adresses, une entree par instruction.
 *
 * ## Registres reserves
 * | role            | x86_64 | aarch64 | riscv64 |
 * |-----------------|--------|---------|---------|
 * | NativeFrame*    | rbx    | x19     | s1      |
 * | registres IR    | r12    | x20     | s2      |
 * | table des sauts | r13    | x21     | s3      |
 * | execute         | r14    | x22     | s4      |
 * | tick            | r15    | x23     | s5      |
 *
 * ## Memoire
 * Le code est ecrit dans le tas du noyau, mappe lecture-ecriture-execution
 * (kernel_space.cpp). aarch64 nettoie le cache de donnees et invalide celui
 * d'instructions par adresse (diffuse a tous les coeurs) ; riscv64 execute
 * `fence.i` apres la generation et avant chaque entree (le cache
 * d'instructions n'est synchronise que pour le hart courant).
 */

#include <cstddef>
#include <cstdint>
#include <initializer_list>

#include "lib/vector.hpp"
#include "shell/lang/compiler.hpp"
#include "shell/lang/interpreter.hpp"

namespace aura::shell::lang {

namespace {

    using aura::kernel::lib::Vector;

    static_assert(sizeof(Value) == 24, "le code natif suppose des valeurs de 24 octets");
    static_assert(__builtin_offsetof(Value, kind) == 0, "Value::kind a l'offset 0");
    static_assert(__builtin_offsetof(Value, number) == 8, "Value::number a l'offset 8");
    static_assert(__builtin_offsetof(Value, high) == 16, "Value::high a l'offset 16");
    static_assert(__builtin_offsetof(NativeFrame, registers) == 0, "NativeFrame::registers a l'offset 0");

    // Champs lus directement par le code genere.
    constexpr std::int32_t FRAME_SLOTS = 24;
    constexpr std::int32_t FRAME_LAST = 32;
    constexpr std::int32_t FRAME_CONSTANTS = 40;
    static_assert(__builtin_offsetof(NativeFrame, slots) == FRAME_SLOTS, "NativeFrame::slots");
    static_assert(__builtin_offsetof(NativeFrame, last) == FRAME_LAST, "NativeFrame::last");
    static_assert(__builtin_offsetof(NativeFrame, constants) == FRAME_CONSTANTS, "NativeFrame::constants");

    using Binding = Interpreter::Binding;
    constexpr std::int32_t BINDING_VALUE = 8;
    constexpr std::int32_t BINDING_CONSTANT = 32;
    constexpr std::int32_t BINDING_BOUND = 33;
    constexpr std::int32_t BINDING_TYPE_KIND = 36;
    constexpr std::int32_t BINDING_TYPE_POINTER = 37;
    constexpr std::int32_t BINDING_TYPE_CONCEPT = 39;
    static_assert(__builtin_offsetof(Binding, value) == BINDING_VALUE, "Binding::value");
    static_assert(__builtin_offsetof(Binding, constant) == BINDING_CONSTANT, "Binding::constant");
    static_assert(__builtin_offsetof(Binding, bound) == BINDING_BOUND, "Binding::bound");
    static_assert(__builtin_offsetof(Binding, type) + __builtin_offsetof(TypeTag, kind) == BINDING_TYPE_KIND,
                  "Binding::type.kind");
    static_assert(__builtin_offsetof(Binding, type) + __builtin_offsetof(TypeTag, pointer) == BINDING_TYPE_POINTER,
                  "Binding::type.pointer");
    static_assert(__builtin_offsetof(Binding, type) + __builtin_offsetof(TypeTag, constraint) == BINDING_TYPE_CONCEPT,
                  "Binding::type.constraint");
    static_assert(static_cast<int>(Concept::None) == 0 && static_cast<int>(ValueKind::Nil) == 0,
                  "Concept::None et ValueKind::Nil valent 0");

    constexpr std::int32_t KIND_INT = static_cast<std::int32_t>(ValueKind::Int);
    constexpr std::int32_t KIND_BOOL = static_cast<std::int32_t>(ValueKind::Bool);
    /// Octets reserves par instruction de l'IR (la plus longue sequence).
    constexpr std::size_t BYTES_PER_INSTRUCTION = 224;
    constexpr std::size_t FIXED_BYTES = 384;

    /// Tampon de code avec etiquettes et corrections differees.
    class Assembler {
    public:
        struct Fixup {
            std::size_t at;
            std::size_t label;
            std::uint8_t kind;
        };

        Assembler(std::uint8_t* code, std::size_t capacity) : m_code(code), m_capacity(capacity) {}

        void U8(std::uint8_t value) {
            if (m_size < m_capacity) {
                m_code[m_size] = value;
            } else {
                m_overflow = true;
            }
            ++m_size;
        }
        void U32(std::uint32_t value) {
            for (int byte = 0; byte < 4; ++byte) U8(static_cast<std::uint8_t>(value >> (8 * byte)));
        }
        void U64(std::uint64_t value) {
            U32(static_cast<std::uint32_t>(value));
            U32(static_cast<std::uint32_t>(value >> 32));
        }
        void Bytes(std::initializer_list<std::uint8_t> bytes) {
            for (const std::uint8_t byte : bytes) U8(byte);
        }

        std::size_t NewLabel() {
            m_labels.PushBack(-1);
            return m_labels.GetSize() - 1;
        }
        void Bind(std::size_t label) { m_labels[label] = static_cast<std::int64_t>(m_size); }
        void Use(std::size_t label, std::uint8_t kind) { m_fixups.PushBack(Fixup{m_size, label, kind}); }
        [[nodiscard]] std::int64_t LabelOffset(std::size_t label) const { return m_labels[label]; }

        [[nodiscard]] std::size_t Size() const { return m_size; }
        [[nodiscard]] bool Overflow() const { return m_overflow; }
        [[nodiscard]] std::uint8_t* Code() const { return m_code; }
        [[nodiscard]] const Vector<Fixup>& Fixups() const { return m_fixups; }

        void Patch32(std::size_t at, std::uint32_t value) {
            for (int byte = 0; byte < 4; ++byte) m_code[at + static_cast<std::size_t>(byte)] = static_cast<std::uint8_t>(value >> (8 * byte));
        }
        [[nodiscard]] std::uint32_t Read32(std::size_t at) const {
            std::uint32_t value = 0;
            for (int byte = 0; byte < 4; ++byte) value |= static_cast<std::uint32_t>(m_code[at + static_cast<std::size_t>(byte)]) << (8 * byte);
            return value;
        }
        void Align(std::size_t alignment) {
            while (m_size % alignment != 0) U8(0);
        }

    private:
        std::uint8_t* m_code;
        std::size_t m_capacity;
        std::size_t m_size = 0;
        bool m_overflow = false;
        Vector<std::int64_t> m_labels{};
        Vector<Fixup> m_fixups{};
    };

    /// Instruction dont le successeur depend de l'execution.
    [[nodiscard]] bool IsControl(Op op) {
        return op == Op::Jump || op == Op::JumpIfFalse || op == Op::JumpIfTrue || op == Op::BranchInt ||
               op == Op::IterNext || op == Op::ExecNode || op == Op::Return || op == Op::ReturnNil;
    }

    [[nodiscard]] std::int32_t Offset(std::uint8_t reg, std::int32_t field = 0) {
        return static_cast<std::int32_t>(reg) * 24 + field;
    }

    /// Etiquettes communes a tous les gabarits.
    struct Labels {
        std::size_t first = 0;     ///< etiquette de l'instruction 0 (une par instruction)
        std::size_t negative = 0;  ///< retour negatif de execute : fin ou erreur
        std::size_t ok = 0;
        std::size_t fail = 0;
    };

    // ========================================================================
    // x86_64 (System V)
    // ========================================================================

#if defined(__x86_64__)
    constexpr const char* ARCHITECTURE = "x86_64";
    constexpr std::size_t MAX_NATIVE_REGISTERS = Unit::MAX_REGISTERS;

    class Backend {
    public:
        explicit Backend(Assembler& as) : m_as(as) {}

        enum : std::uint8_t { REL32 = 0 };

        void Prologue(std::uint64_t table, const NativeHelpers& helpers) {
            m_as.Bytes({0x53, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57});  // push rbx, r12-r15
            m_as.Bytes({0x48, 0x89, 0xFB});                                     // mov rbx, rdi
            m_as.Bytes({0x4C, 0x8B, 0x27});                                     // mov r12, [rdi]
            m_as.Bytes({0x49, 0xBD});                                           // mov r13, table
            m_as.U64(table);
            m_as.Bytes({0x49, 0xBE});  // mov r14, execute
            m_as.U64(reinterpret_cast<std::uintptr_t>(helpers.execute));
            m_as.Bytes({0x49, 0xBF});  // mov r15, tick
            m_as.U64(reinterpret_cast<std::uintptr_t>(helpers.tick));
        }

        void Epilogue(const Labels& labels) {
            m_as.Bind(labels.negative);
            m_as.Bytes({0x48, 0x83, 0xF8, 0xFE});  // cmp rax, -2
            Jcc(0x84, labels.ok);                  // je ok
            m_as.Bind(labels.fail);
            m_as.Bytes({0x31, 0xC0});  // xor eax, eax
            const std::size_t out = m_as.NewLabel();
            Jump(out);
            m_as.Bind(labels.ok);
            m_as.Bytes({0xB8, 0x01, 0x00, 0x00, 0x00});  // mov eax, 1
            m_as.Bind(out);
            m_as.Bytes({0x41, 0x5F, 0x41, 0x5E, 0x41, 0x5D, 0x41, 0x5C, 0x5B, 0xC3});  // pop r15-r12, rbx ; ret
        }

        void Generic(std::size_t pc, bool control, const Labels& labels) {
            m_as.Bytes({0x48, 0x89, 0xDF});  // mov rdi, rbx
            m_as.U8(0xBE);                   // mov esi, pc
            m_as.U32(static_cast<std::uint32_t>(pc));
            m_as.Bytes({0x41, 0xFF, 0xD6});  // call r14
            m_as.Bytes({0x48, 0x85, 0xC0});  // test rax, rax
            Jcc(0x88, labels.negative);      // js negative
            if (control) m_as.Bytes({0x41, 0xFF, 0x64, 0xC5, 0x00});  // jmp [r13 + rax*8]
        }

        void Tick(const Labels& labels) {
            m_as.Bytes({0x48, 0x89, 0xDF, 0x41, 0xFF, 0xD7, 0x48, 0x85, 0xC0});  // mov rdi, rbx ; call r15 ; test
            Jcc(0x84, labels.fail);                                              // jz fail
        }

        void Jump(std::size_t label) {
            m_as.U8(0xE9);
            m_as.Use(label, REL32);
            m_as.U32(0);
        }

        void StoreValue(std::uint8_t reg, std::int32_t kind, std::int32_t number) {
            StoreImm(Offset(reg, 0), kind);
            StoreImm(Offset(reg, 8), number);
            StoreImm(Offset(reg, 16), 0);
        }

        void Move(std::uint8_t to, std::uint8_t from) {
            for (std::int32_t field = 0; field < 24; field += 8) {
                Mem(0x8B, Offset(from, field));  // mov rax, [r12+d]
                Mem(0x89, Offset(to, field));    // mov [r12+d], rax
            }
        }

        /// Saute a `slow` si r[reg] n'est pas de nature `kind`.
        void GuardKind(std::uint8_t reg, std::int32_t kind, std::size_t slow) {
            m_as.Bytes({0x41, 0x80, 0xBC, 0x24});  // cmp byte [r12+d], imm8
            m_as.U32(static_cast<std::uint32_t>(Offset(reg)));
            m_as.U8(static_cast<std::uint8_t>(kind));
            Jcc(0x85, slow);  // jne slow
        }

        /// r[a] = r[b] (+|-) r[c], ou r[b] + imm si `immediate`.
        void Arithmetic(Op op, const Instruction& instruction, std::size_t slow) {
            Mem(0x8B, Offset(instruction.b, 8));  // mov rax, [b.number]
            if (op == Op::AddIntImm) {
                m_as.Bytes({0x48, 0x05});  // add rax, imm32
                m_as.U32(static_cast<std::uint32_t>(instruction.imm));
            } else {
                Mem(op == Op::AddInt ? 0x03 : 0x2B, Offset(instruction.c, 8));  // add/sub rax, [c.number]
            }
            Jcc(0x80, slow);  // jo slow
            StoreImm(Offset(instruction.a, 0), KIND_INT);
            Mem(0x89, Offset(instruction.a, 8));
            StoreImm(Offset(instruction.a, 16), 0);
        }

        /// Saute a `target` si (r[b] op r[c]) est faux.
        void BranchUnless(TokenType op, std::uint8_t left, std::uint8_t right, std::size_t target) {
            Mem(0x8B, Offset(left, 8));   // mov rax, [left.number]
            Mem(0x3B, Offset(right, 8));  // cmp rax, [right.number]
            std::uint8_t condition = 0x85;
            switch (op) {
            case TokenType::Less: condition = 0x8D; break;          // jge
            case TokenType::LessEqual: condition = 0x8F; break;     // jg
            case TokenType::Greater: condition = 0x8E; break;       // jle
            case TokenType::GreaterEqual: condition = 0x8C; break;  // jl
            case TokenType::Equal: condition = 0x85; break;         // jne
            default: condition = 0x84; break;                       // je
            }
            Jcc(condition, target);
        }

        /// Saute a `target` si le booleen r[reg] vaut `value`.
        void BranchIfBool(std::uint8_t reg, bool value, std::size_t target) {
            m_as.Bytes({0x49, 0x83, 0xBC, 0x24});  // cmp qword [r12+d], 0
            m_as.U32(static_cast<std::uint32_t>(Offset(reg, 8)));
            m_as.U8(0);
            Jcc(value ? 0x85 : 0x84, target);
        }

        void Resolve(Assembler& as) {
            for (std::size_t index = 0; index < as.Fixups().GetSize(); ++index) {
                const Assembler::Fixup& fixup = as.Fixups()[index];
                const std::int64_t target = as.LabelOffset(fixup.label);
                as.Patch32(fixup.at, static_cast<std::uint32_t>(target - static_cast<std::int64_t>(fixup.at + 4)));
            }
        }

        static void Synchronize(std::uint8_t*, std::size_t) {}

        // --- Pointeur de travail P (rcx) ---
        void FramePointer(std::int32_t offset) {
            m_as.Bytes({0x48, 0x8B, 0x8B});  // mov rcx, [rbx+d]
            m_as.U32(static_cast<std::uint32_t>(offset));
        }
        void PointerLoad(std::int32_t offset) {
            m_as.Bytes({0x48, 0x8B, 0x89});  // mov rcx, [rcx+d]
            m_as.U32(static_cast<std::uint32_t>(offset));
        }
        /// Exige l'octet [P+offset] == value (`equal`) ou != value.
        void GuardPointerByte(std::int32_t offset, std::int32_t value, bool equal, std::size_t slow) {
            m_as.Bytes({0x80, 0xB9});  // cmp byte [rcx+d], imm8
            m_as.U32(static_cast<std::uint32_t>(offset));
            m_as.U8(static_cast<std::uint8_t>(value));
            Jcc(equal ? 0x85 : 0x84, slow);
        }
        /// Exige l'octet [P+offset] == first ou == second.
        void GuardPointerByteEither(std::int32_t offset, std::int32_t first, std::int32_t second, std::size_t slow) {
            const std::size_t ok = m_as.NewLabel();
            m_as.Bytes({0x80, 0xB9});
            m_as.U32(static_cast<std::uint32_t>(offset));
            m_as.U8(static_cast<std::uint8_t>(first));
            Jcc(0x84, ok);
            GuardPointerByte(offset, second, true, slow);
            m_as.Bind(ok);
        }
        void CopyFromPointer(std::uint8_t reg, std::int32_t offset) {
            for (std::int32_t field = 0; field < 24; field += 8) {
                m_as.Bytes({0x48, 0x8B, 0x81});  // mov rax, [rcx+d]
                m_as.U32(static_cast<std::uint32_t>(offset + field));
                Mem(0x89, Offset(reg, field));
            }
        }
        void CopyToPointer(std::int32_t offset, std::uint8_t reg) {
            for (std::int32_t field = 0; field < 24; field += 8) {
                Mem(0x8B, Offset(reg, field));
                m_as.Bytes({0x48, 0x89, 0x81});  // mov [rcx+d], rax
                m_as.U32(static_cast<std::uint32_t>(offset + field));
            }
        }
        [[nodiscard]] static bool PointerOffsetFits(std::int32_t) { return true; }

        void Multiply(const Instruction& instruction, std::size_t slow) {
            Mem(0x8B, Offset(instruction.b, 8));
            m_as.Bytes({0x49, 0x0F, 0xAF, 0x84, 0x24});  // imul rax, [r12+d]
            m_as.U32(static_cast<std::uint32_t>(Offset(instruction.c, 8)));
            Jcc(0x80, slow);  // jo slow
            StoreImm(Offset(instruction.a, 0), KIND_INT);
            Mem(0x89, Offset(instruction.a, 8));
            StoreImm(Offset(instruction.a, 16), 0);
        }

    private:
        void Jcc(std::uint8_t condition, std::size_t label) {
            m_as.Bytes({0x0F, condition});
            m_as.Use(label, REL32);
            m_as.U32(0);
        }
        /// Operation `opcode` entre rax et [r12 + displacement].
        void Mem(std::uint8_t opcode, std::int32_t displacement) {
            m_as.Bytes({0x49, opcode, 0x84, 0x24});
            m_as.U32(static_cast<std::uint32_t>(displacement));
        }
        void StoreImm(std::int32_t displacement, std::int32_t value) {
            m_as.Bytes({0x49, 0xC7, 0x84, 0x24});  // mov qword [r12+d], imm32
            m_as.U32(static_cast<std::uint32_t>(displacement));
            m_as.U32(static_cast<std::uint32_t>(value));
        }

        Assembler& m_as;
    };

    // ========================================================================
    // aarch64 (AAPCS64)
    // ========================================================================

#elif defined(__aarch64__)
    constexpr const char* ARCHITECTURE = "aarch64";
    constexpr std::size_t MAX_NATIVE_REGISTERS = Unit::MAX_REGISTERS;

    class Backend {
    public:
        explicit Backend(Assembler& as) : m_as(as) {}

        enum : std::uint8_t { B26 = 0, B19 = 1 };
        enum : std::uint32_t { X0 = 0, X1 = 1, X2 = 2, X3 = 3, P = 9, X16 = 16, FRAME = 19, REGS = 20, TABLE = 21, EXEC = 22, TICK = 23, XZR = 31, SP = 31 };

        void Prologue(std::uint64_t table, const NativeHelpers& helpers) {
            Emit(0xA9BC7BFDu);                                  // stp x29, x30, [sp, #-64]!
            Emit(0x910003FDu);                                  // mov x29, sp
            Emit(0xA9000000u | (2u << 15) | (REGS << 10) | (SP << 5) | FRAME);  // stp x19, x20, [sp, #16]
            Emit(0xA9000000u | (4u << 15) | (EXEC << 10) | (SP << 5) | TABLE);  // stp x21, x22, [sp, #32]
            Emit(0xF9000000u | (6u << 10) | (SP << 5) | TICK);                 // str x23, [sp, #48]
            Emit(0xAA0003E0u | (X0 << 16) | FRAME);                             // mov x19, x0
            Emit(0xF9400000u | (X0 << 5) | REGS);                               // ldr x20, [x0]
            LoadImm(TABLE, table);
            LoadImm(EXEC, reinterpret_cast<std::uintptr_t>(helpers.execute));
            LoadImm(TICK, reinterpret_cast<std::uintptr_t>(helpers.tick));
        }

        void Epilogue(const Labels& labels) {
            m_as.Bind(labels.negative);
            Emit(0xB100001Fu | (2u << 10) | (X0 << 5));  // cmn x0, #2
            BranchCond(0, labels.ok);                    // b.eq ok
            m_as.Bind(labels.fail);
            Emit(0xD2800000u | X0);  // mov x0, #0
            const std::size_t out = m_as.NewLabel();
            Jump(out);
            m_as.Bind(labels.ok);
            Emit(0xD2800000u | (1u << 5) | X0);  // mov x0, #1
            m_as.Bind(out);
            Emit(0xF9400000u | (6u << 10) | (SP << 5) | TICK);                 // ldr x23, [sp, #48]
            Emit(0xA9400000u | (4u << 15) | (EXEC << 10) | (SP << 5) | TABLE);  // ldp x21, x22, [sp, #32]
            Emit(0xA9400000u | (2u << 15) | (REGS << 10) | (SP << 5) | FRAME);  // ldp x19, x20, [sp, #16]
            Emit(0xA8C47BFDu);                                                 // ldp x29, x30, [sp], #64
            Emit(0xD65F03C0u);                                                 // ret
        }

        void Generic(std::size_t pc, bool control, const Labels& labels) {
            Emit(0xAA0003E0u | (FRAME << 16) | X0);                                  // mov x0, x19
            Emit(0xD2800000u | (static_cast<std::uint32_t>(pc & 0xFFFF) << 5) | X1);  // mov x1, #pc
            Emit(0xD63F0000u | (EXEC << 5));                                         // blr x22
            Emit(0xF100001Fu | (X0 << 5));                                           // cmp x0, #0
            BranchCond(11, labels.negative);                                         // b.lt negative
            if (control) {
                Emit(0xF8607800u | (X0 << 16) | (TABLE << 5) | X16);  // ldr x16, [x21, x0, lsl #3]
                Emit(0xD61F0000u | (X16 << 5));                       // br x16
            }
        }

        void Tick(const Labels& labels) {
            Emit(0xAA0003E0u | (FRAME << 16) | X0);  // mov x0, x19
            Emit(0xD63F0000u | (TICK << 5));         // blr x23
            m_as.Use(labels.fail, B19);              // cbz x0, fail
            Emit(0xB4000000u | X0);
        }

        void Jump(std::size_t label) {
            m_as.Use(label, B26);
            Emit(0x14000000u);
        }

        void StoreValue(std::uint8_t reg, std::int32_t kind, std::int32_t number) {
            LoadImm(X0, static_cast<std::uint64_t>(static_cast<std::int64_t>(kind)));
            Store(X0, Offset(reg, 0));
            LoadImm(X1, static_cast<std::uint64_t>(static_cast<std::int64_t>(number)));
            Store(X1, Offset(reg, 8));
            Store(XZR, Offset(reg, 16));
        }

        void Move(std::uint8_t to, std::uint8_t from) {
            for (std::int32_t field = 0; field < 24; field += 8) {
                Load(X0, Offset(from, field));
                Store(X0, Offset(to, field));
            }
        }

        void GuardKind(std::uint8_t reg, std::int32_t kind, std::size_t slow) {
            Emit(0x39400000u | (static_cast<std::uint32_t>(Offset(reg)) << 10) | (REGS << 5) | X0);  // ldrb w0, [x20, #d]
            Emit(0x7100001Fu | (static_cast<std::uint32_t>(kind) << 10) | (X0 << 5));                // cmp w0, #kind
            BranchCond(1, slow);                                                                     // b.ne slow
        }

        void Arithmetic(Op op, const Instruction& instruction, std::size_t slow) {
            Load(X0, Offset(instruction.b, 8));
            if (op == Op::AddIntImm) {
                LoadImm(X1, static_cast<std::uint64_t>(static_cast<std::int64_t>(instruction.imm)));
            } else {
                Load(X1, Offset(instruction.c, 8));
            }
            const std::uint32_t base = op == Op::SubInt ? 0xEB000000u : 0xAB000000u;  // subs / adds
            Emit(base | (X1 << 16) | (X0 << 5) | X0);
            BranchCond(6, slow);  // b.vs slow
            LoadImm(X2, static_cast<std::uint64_t>(KIND_INT));
            Store(X2, Offset(instruction.a, 0));
            Store(X0, Offset(instruction.a, 8));
            Store(XZR, Offset(instruction.a, 16));
        }

        void BranchUnless(TokenType op, std::uint8_t left, std::uint8_t right, std::size_t target) {
            Load(X0, Offset(left, 8));
            Load(X1, Offset(right, 8));
            Emit(0xEB00001Fu | (X1 << 16) | (X0 << 5));  // cmp x0, x1
            std::uint32_t condition = 0;
            switch (op) {
            case TokenType::Less: condition = 10; break;          // ge
            case TokenType::LessEqual: condition = 12; break;     // gt
            case TokenType::Greater: condition = 13; break;       // le
            case TokenType::GreaterEqual: condition = 11; break;  // lt
            case TokenType::Equal: condition = 1; break;          // ne
            default: condition = 0; break;                        // eq
            }
            BranchCond(condition, target);
        }

        void BranchIfBool(std::uint8_t reg, bool value, std::size_t target) {
            Load(X0, Offset(reg, 8));
            m_as.Use(target, B19);
            Emit((value ? 0xB5000000u : 0xB4000000u) | X0);  // cbnz / cbz x0, target
        }

        void Resolve(Assembler& as) {
            for (std::size_t index = 0; index < as.Fixups().GetSize(); ++index) {
                const Assembler::Fixup& fixup = as.Fixups()[index];
                const std::int64_t words = (as.LabelOffset(fixup.label) - static_cast<std::int64_t>(fixup.at)) / 4;
                std::uint32_t word = as.Read32(fixup.at);
                if (fixup.kind == B26) {
                    word |= static_cast<std::uint32_t>(words) & 0x03FFFFFFu;
                } else {
                    word |= (static_cast<std::uint32_t>(words) & 0x7FFFFu) << 5;
                }
                as.Patch32(fixup.at, word);
            }
        }

        static void Synchronize(std::uint8_t* code, std::size_t size) {
            std::uint64_t ctr = 0;
            asm volatile("mrs %0, ctr_el0" : "=r"(ctr));
            const std::uintptr_t data_line = 4u << ((ctr >> 16) & 0xF);
            const std::uintptr_t instruction_line = 4u << (ctr & 0xF);
            const auto start = reinterpret_cast<std::uintptr_t>(code);
            const std::uintptr_t end = start + size;
            for (std::uintptr_t line = start & ~(data_line - 1); line < end; line += data_line) {
                asm volatile("dc cvau, %0" : : "r"(line) : "memory");
            }
            asm volatile("dsb ish" : : : "memory");
            for (std::uintptr_t line = start & ~(instruction_line - 1); line < end; line += instruction_line) {
                asm volatile("ic ivau, %0" : : "r"(line) : "memory");
            }
            asm volatile("dsb ish\n isb" : : : "memory");
        }

        // --- Pointeur de travail P (x9) ---
        void FramePointer(std::int32_t offset) {
            Emit(0xF9400000u | (static_cast<std::uint32_t>(offset / 8) << 10) | (FRAME << 5) | P);
        }
        void PointerLoad(std::int32_t offset) {
            Emit(0xF9400000u | (static_cast<std::uint32_t>(offset / 8) << 10) | (P << 5) | P);
        }
        void GuardPointerByte(std::int32_t offset, std::int32_t value, bool equal, std::size_t slow) {
            Emit(0x39400000u | (static_cast<std::uint32_t>(offset) << 10) | (P << 5) | X0);   // ldrb w0, [x9, #d]
            Emit(0x7100001Fu | (static_cast<std::uint32_t>(value) << 10) | (X0 << 5));      // cmp w0, #value
            BranchCond(equal ? 1u : 0u, slow);                                             // b.ne / b.eq slow
        }
        void GuardPointerByteEither(std::int32_t offset, std::int32_t first, std::int32_t second, std::size_t slow) {
            const std::size_t ok = m_as.NewLabel();
            Emit(0x39400000u | (static_cast<std::uint32_t>(offset) << 10) | (P << 5) | X0);
            Emit(0x7100001Fu | (static_cast<std::uint32_t>(first) << 10) | (X0 << 5));
            BranchCond(0, ok);  // b.eq ok
            Emit(0x7100001Fu | (static_cast<std::uint32_t>(second) << 10) | (X0 << 5));
            BranchCond(1, slow);  // b.ne slow
            m_as.Bind(ok);
        }
        void CopyFromPointer(std::uint8_t reg, std::int32_t offset) {
            for (std::int32_t field = 0; field < 24; field += 8) {
                Emit(0xF9400000u | (static_cast<std::uint32_t>((offset + field) / 8) << 10) | (P << 5) | X0);
                Store(X0, Offset(reg, field));
            }
        }
        void CopyToPointer(std::int32_t offset, std::uint8_t reg) {
            for (std::int32_t field = 0; field < 24; field += 8) {
                Load(X0, Offset(reg, field));
                Emit(0xF9000000u | (static_cast<std::uint32_t>((offset + field) / 8) << 10) | (P << 5) | X0);
            }
        }
        [[nodiscard]] static bool PointerOffsetFits(std::int32_t offset) { return offset >= 0 && offset + 16 <= 32760; }

        void Multiply(const Instruction& instruction, std::size_t slow) {
            Load(X0, Offset(instruction.b, 8));
            Load(X1, Offset(instruction.c, 8));
            Emit(0x9B007C00u | (X1 << 16) | (X0 << 5) | X2);   // mul x2, x0, x1
            Emit(0x9B407C00u | (X1 << 16) | (X0 << 5) | X3);   // smulh x3, x0, x1
            Emit(0xEB80FC7Fu | (X2 << 16));                    // cmp x3, x2, asr #63
            BranchCond(1, slow);                               // b.ne slow
            LoadImm(X0, static_cast<std::uint64_t>(KIND_INT));
            Store(X0, Offset(instruction.a, 0));
            Store(X2, Offset(instruction.a, 8));
            Store(XZR, Offset(instruction.a, 16));
        }

    private:
        void Emit(std::uint32_t word) { m_as.U32(word); }
        void BranchCond(std::uint32_t condition, std::size_t label) {
            m_as.Use(label, B19);
            Emit(0x54000000u | condition);
        }
        void Load(std::uint32_t rt, std::int32_t offset) {
            Emit(0xF9400000u | (static_cast<std::uint32_t>(offset / 8) << 10) | (REGS << 5) | rt);
        }
        void Store(std::uint32_t rt, std::int32_t offset) {
            Emit(0xF9000000u | (static_cast<std::uint32_t>(offset / 8) << 10) | (REGS << 5) | rt);
        }
        void LoadImm(std::uint32_t rd, std::uint64_t value) {
            Emit(0xD2800000u | (static_cast<std::uint32_t>(value & 0xFFFF) << 5) | rd);  // movz
            for (std::uint32_t half = 1; half < 4; ++half) {
                const auto part = static_cast<std::uint32_t>((value >> (16 * half)) & 0xFFFF);
                if (part != 0) Emit(0xF2800000u | (half << 21) | (part << 5) | rd);  // movk
            }
        }

        Assembler& m_as;
    };

    // ========================================================================
    // riscv64 (RV64IMAC, LP64)
    // ========================================================================

#elif defined(__riscv) && __riscv_xlen == 64
    constexpr const char* ARCHITECTURE = "riscv64";
    /// ld/sd n'adressent que 2047 octets : registres 0 a 83 (83 * 24 + 16).
    constexpr std::size_t MAX_NATIVE_REGISTERS = 84;

    class Backend {
    public:
        explicit Backend(Assembler& as) : m_as(as) {}

        enum : std::uint8_t { JAL = 0 };
        enum : std::uint32_t {
            ZERO = 0, RA = 1, SP = 2, T0 = 5, T1 = 6, T2 = 7, FRAME = 9, A0 = 10, A1 = 11,
            REGS = 18, TABLE = 19, EXEC = 20, TICK = 21, T3 = 28, T4 = 29, P = 31,
        };

        void Prologue(std::uint64_t table, const NativeHelpers& helpers) {
            Addi(SP, SP, -48);
            Sd(RA, SP, 40);
            Sd(FRAME, SP, 32);
            Sd(REGS, SP, 24);
            Sd(TABLE, SP, 16);
            Sd(EXEC, SP, 8);
            Sd(TICK, SP, 0);
            Addi(FRAME, A0, 0);
            Ld(REGS, A0, 0);
            LoadImm64(TABLE, table);
            LoadImm64(EXEC, reinterpret_cast<std::uintptr_t>(helpers.execute));
            LoadImm64(TICK, reinterpret_cast<std::uintptr_t>(helpers.tick));
        }

        void Epilogue(const Labels& labels) {
            m_as.Bind(labels.negative);
            Addi(T0, ZERO, -2);
            SkipIf(1, A0, T0);  // bne a0, t0, +8
            Jump(labels.ok);
            m_as.Bind(labels.fail);
            Addi(A0, ZERO, 0);
            const std::size_t out = m_as.NewLabel();
            Jump(out);
            m_as.Bind(labels.ok);
            Addi(A0, ZERO, 1);
            m_as.Bind(out);
            Ld(TICK, SP, 0);
            Ld(EXEC, SP, 8);
            Ld(TABLE, SP, 16);
            Ld(REGS, SP, 24);
            Ld(FRAME, SP, 32);
            Ld(RA, SP, 40);
            Addi(SP, SP, 48);
            Emit(0x00008067u);  // ret (jalr x0, 0(ra))
        }

        void Generic(std::size_t pc, bool control, const Labels& labels) {
            Addi(A0, FRAME, 0);
            LoadImm32(A1, static_cast<std::int32_t>(pc));
            Emit(0x000000E7u | (EXEC << 15));  // jalr ra, 0(s4)
            SkipIf(5, A0, ZERO);           // bge a0, zero, +8
            Jump(labels.negative);
            if (control) {
                Emit(0x00001013u | (T0 << 7) | (A0 << 15) | (3u << 20));       // slli t0, a0, 3
                Emit(0x00000033u | (T0 << 7) | (TABLE << 15) | (T0 << 20));    // add t0, s3, t0
                Ld(T0, T0, 0);
                Emit(0x00000067u | (T0 << 15));  // jr t0
            }
        }

        void Tick(const Labels& labels) {
            Addi(A0, FRAME, 0);
            Emit(0x000000E7u | (TICK << 15));  // jalr ra, 0(s5)
            SkipIf(1, A0, ZERO);               // bne a0, zero, +8 : budget restant
            Jump(labels.fail);
        }

        void Jump(std::size_t label) {
            m_as.Use(label, JAL);
            Emit(0x0000006Fu);  // jal x0, label
        }

        void StoreValue(std::uint8_t reg, std::int32_t kind, std::int32_t number) {
            Addi(T0, ZERO, kind);
            Sd(T0, REGS, Offset(reg, 0));
            LoadImm32(T1, number);
            Sd(T1, REGS, Offset(reg, 8));
            Sd(ZERO, REGS, Offset(reg, 16));
        }

        void Move(std::uint8_t to, std::uint8_t from) {
            for (std::int32_t field = 0; field < 24; field += 8) {
                Ld(T0, REGS, Offset(from, field));
                Sd(T0, REGS, Offset(to, field));
            }
        }

        void GuardKind(std::uint8_t reg, std::int32_t kind, std::size_t slow) {
            Emit(0x00004003u | (T0 << 7) | (REGS << 15) | (static_cast<std::uint32_t>(Offset(reg)) << 20));  // lbu t0
            Addi(T1, ZERO, kind);
            SkipIf(0, T0, T1);  // beq t0, t1, +8
            Jump(slow);
        }

        void Arithmetic(Op op, const Instruction& instruction, std::size_t slow) {
            Ld(T0, REGS, Offset(instruction.b, 8));
            if (op == Op::AddIntImm) {
                LoadImm32(T1, instruction.imm);
            } else {
                Ld(T1, REGS, Offset(instruction.c, 8));
            }
            if (op == Op::SubInt) {
                Emit(0x40000033u | (T2 << 7) | (T0 << 15) | (T1 << 20));  // sub t2, t0, t1
                Emit(0x00002033u | (T3 << 7) | (T2 << 15) | (T0 << 20));  // slt t3, t2, t0
                Emit(0x00002033u | (T4 << 7) | (ZERO << 15) | (T1 << 20));  // slt t4, zero, t1
            } else {
                Emit(0x00000033u | (T2 << 7) | (T0 << 15) | (T1 << 20));  // add t2, t0, t1
                Emit(0x00002033u | (T3 << 7) | (T2 << 15) | (T0 << 20));  // slt t3, t2, t0
                Emit(0x00002013u | (T4 << 7) | (T1 << 15));               // slti t4, t1, 0
            }
            // Debordement si le signe du resultat contredit celui de l'operande.
            SkipIf(0, T3, T4);  // beq t3, t4, +8 : pas de debordement
            Jump(slow);
            Addi(T0, ZERO, KIND_INT);
            Sd(T0, REGS, Offset(instruction.a, 0));
            Sd(T2, REGS, Offset(instruction.a, 8));
            Sd(ZERO, REGS, Offset(instruction.a, 16));
        }

        void BranchUnless(TokenType op, std::uint8_t left, std::uint8_t right, std::size_t target) {
            Ld(T0, REGS, Offset(left, 8));
            Ld(T1, REGS, Offset(right, 8));
            // Condition vraie : on saute par-dessus le saut vers `target`.
            switch (op) {
            case TokenType::Less: SkipIf(4, T0, T1); break;          // blt t0, t1
            case TokenType::LessEqual: SkipIf(5, T1, T0); break;     // bge t1, t0
            case TokenType::Greater: SkipIf(4, T1, T0); break;       // blt t1, t0
            case TokenType::GreaterEqual: SkipIf(5, T0, T1); break;  // bge t0, t1
            case TokenType::Equal: SkipIf(0, T0, T1); break;         // beq
            default: SkipIf(1, T0, T1); break;                       // bne
            }
            Jump(target);
        }

        void BranchIfBool(std::uint8_t reg, bool value, std::size_t target) {
            Ld(T0, REGS, Offset(reg, 8));
            // value vrai : saut si t0 != 0, donc on saute le saut si t0 == 0.
            SkipIf(value ? 0u : 1u, T0, ZERO);
            Jump(target);
        }

        void Resolve(Assembler& as) {
            for (std::size_t index = 0; index < as.Fixups().GetSize(); ++index) {
                const Assembler::Fixup& fixup = as.Fixups()[index];
                const auto offset = static_cast<std::uint32_t>(as.LabelOffset(fixup.label) - static_cast<std::int64_t>(fixup.at));
                std::uint32_t word = as.Read32(fixup.at);
                word |= ((offset >> 20) & 1u) << 31;
                word |= ((offset >> 1) & 0x3FFu) << 21;
                word |= ((offset >> 11) & 1u) << 20;
                word |= ((offset >> 12) & 0xFFu) << 12;
                as.Patch32(fixup.at, word);
            }
        }

        static void Synchronize(std::uint8_t*, std::size_t) { asm volatile("fence.i" : : : "memory"); }

        // --- Pointeur de travail P (t6) ---
        void FramePointer(std::int32_t offset) { Ld(P, FRAME, offset); }
        void PointerLoad(std::int32_t offset) { Ld(P, P, offset); }
        void GuardPointerByte(std::int32_t offset, std::int32_t value, bool equal, std::size_t slow) {
            Emit(0x00004003u | (T0 << 7) | (P << 15) | (static_cast<std::uint32_t>(offset) << 20));  // lbu t0, d(t6)
            Addi(T1, ZERO, value);
            SkipIf(equal ? 0u : 1u, T0, T1);  // condition remplie : on saute le saut vers slow
            Jump(slow);
        }
        void GuardPointerByteEither(std::int32_t offset, std::int32_t first, std::int32_t second, std::size_t slow) {
            Emit(0x00004003u | (T0 << 7) | (P << 15) | (static_cast<std::uint32_t>(offset) << 20));
            Addi(T1, ZERO, first);
            Addi(T2, ZERO, second);
            // t0 == first : saut direct au nop final (+12).
            Emit(0x00000663u | (T0 << 15) | (T1 << 20));  // beq t0, t1, +12
            SkipIf(0, T0, T2);
            Jump(slow);
            Addi(ZERO, ZERO, 0);  // nop (cible des deux branchements)
        }
        void CopyFromPointer(std::uint8_t reg, std::int32_t offset) {
            for (std::int32_t field = 0; field < 24; field += 8) {
                Ld(T0, P, offset + field);
                Sd(T0, REGS, Offset(reg, field));
            }
        }
        void CopyToPointer(std::int32_t offset, std::uint8_t reg) {
            for (std::int32_t field = 0; field < 24; field += 8) {
                Ld(T0, REGS, Offset(reg, field));
                Sd(T0, P, offset + field);
            }
        }
        [[nodiscard]] static bool PointerOffsetFits(std::int32_t offset) { return offset >= 0 && offset + 16 <= 2047; }

        void Multiply(const Instruction& instruction, std::size_t slow) {
            Ld(T0, REGS, Offset(instruction.b, 8));
            Ld(T1, REGS, Offset(instruction.c, 8));
            Emit(0x02000033u | (T2 << 7) | (T0 << 15) | (T1 << 20));  // mul t2, t0, t1
            Emit(0x02001033u | (T3 << 7) | (T0 << 15) | (T1 << 20));  // mulh t3, t0, t1
            Emit(0x40005013u | (T4 << 7) | (T2 << 15) | (63u << 20)); // srai t4, t2, 63
            SkipIf(0, T3, T4);  // beq t3, t4, +8 : pas de debordement
            Jump(slow);
            Addi(T0, ZERO, KIND_INT);
            Sd(T0, REGS, Offset(instruction.a, 0));
            Sd(T2, REGS, Offset(instruction.a, 8));
            Sd(ZERO, REGS, Offset(instruction.a, 16));
        }

    private:
        void Emit(std::uint32_t word) { m_as.U32(word); }
        void Addi(std::uint32_t rd, std::uint32_t rs, std::int32_t imm) {
            Emit(0x00000013u | (rd << 7) | (rs << 15) | ((static_cast<std::uint32_t>(imm) & 0xFFFu) << 20));
        }
        void Ld(std::uint32_t rd, std::uint32_t rs, std::int32_t imm) {
            Emit(0x00003003u | (rd << 7) | (rs << 15) | ((static_cast<std::uint32_t>(imm) & 0xFFFu) << 20));
        }
        void Sd(std::uint32_t rs2, std::uint32_t rs1, std::int32_t imm) {
            const auto value = static_cast<std::uint32_t>(imm);
            Emit(0x00003023u | ((value & 0x1Fu) << 7) | (rs1 << 15) | (rs2 << 20) | (((value >> 5) & 0x7Fu) << 25));
        }
        /// Branchement de +8 (par-dessus l'instruction suivante) si la
        /// condition `funct3` est vraie.
        void SkipIf(std::uint32_t funct3, std::uint32_t rs1, std::uint32_t rs2) {
            Emit(0x00000463u | (funct3 << 12) | (rs1 << 15) | (rs2 << 20));
        }
        void LoadImm32(std::uint32_t rd, std::int32_t value) {
            if (value >= -2048 && value < 2048) {
                Addi(rd, ZERO, value);
                return;
            }
            const std::uint32_t upper = (static_cast<std::uint32_t>(value) + 0x800u) & 0xFFFFF000u;
            const std::int32_t lower = static_cast<std::int32_t>(static_cast<std::uint32_t>(value) - upper);
            Emit(0x00000037u | (rd << 7) | upper);                                                // lui
            Emit(0x0000001Bu | (rd << 7) | (rd << 15) | ((static_cast<std::uint32_t>(lower) & 0xFFFu) << 20));  // addiw
        }
        void LoadImm64(std::uint32_t rd, std::uint64_t value) {
            LoadImm32(rd, static_cast<std::int32_t>(static_cast<std::uint32_t>(value >> 32)));
            Emit(0x00001013u | (rd << 7) | (rd << 15) | (32u << 20));  // slli rd, rd, 32
            LoadImm32(T0, static_cast<std::int32_t>(static_cast<std::uint32_t>(value)));
            Emit(0x00001013u | (T0 << 7) | (T0 << 15) | (32u << 20));  // slli t0, t0, 32
            Emit(0x00005013u | (T0 << 7) | (T0 << 15) | (32u << 20));  // srli t0, t0, 32
            Emit(0x00000033u | (rd << 7) | (rd << 15) | (T0 << 20));   // add rd, rd, t0
        }

        Assembler& m_as;
    };
#endif

} /* namespace */

#if defined(__x86_64__) || defined(__aarch64__) || (defined(__riscv) && __riscv_xlen == 64)

const char* NativeArchitecture() { return ARCHITECTURE; }

bool NativeCompile(const Unit& unit, const NativeHelpers& helpers) {
    unit.native.tried = true;
    const std::size_t size = unit.code.GetSize();
    if (size == 0 || unit.registers > MAX_NATIVE_REGISTERS || helpers.execute == nullptr || helpers.tick == nullptr) {
        return false;
    }
    const std::size_t code_capacity = FIXED_BYTES + size * BYTES_PER_INSTRUCTION;
    const std::size_t total = code_capacity + (size + 1) * sizeof(std::uint64_t);
    std::uint8_t* memory = AllocateExecutable(total);
    if (memory == nullptr) return false;
    // Table alignee : la capacite du code est un multiple de 8 et le bloc
    // alloue l'est aussi.
    static_assert(FIXED_BYTES % 8 == 0 && BYTES_PER_INSTRUCTION % 8 == 0, "table des sauts alignee");
    auto* table = static_cast<std::uint64_t*>(static_cast<void*>(memory + code_capacity));

    Assembler as(memory, code_capacity);
    Backend backend(as);
    Labels labels;
    labels.first = as.NewLabel();
    for (std::size_t pc = 1; pc <= size; ++pc) (void)as.NewLabel();  // instruction pc : first + pc
    labels.negative = as.NewLabel();
    labels.ok = as.NewLabel();
    labels.fail = as.NewLabel();
    const auto at = [&labels](std::size_t pc) { return labels.first + pc; };

    backend.Prologue(reinterpret_cast<std::uintptr_t>(table), helpers);
    for (std::size_t pc = 0; pc < size && !as.Overflow(); ++pc) {
        as.Bind(at(pc));
        const Instruction& instruction = unit.code[pc];
        const std::size_t next = at(pc + 1);
        switch (instruction.op) {
        case Op::LoadNil: backend.StoreValue(instruction.a, 0, 0); break;
        case Op::LoadBool: backend.StoreValue(instruction.a, KIND_BOOL, instruction.imm != 0 ? 1 : 0); break;
        case Op::LoadInt: backend.StoreValue(instruction.a, KIND_INT, instruction.imm); break;
        case Op::Move: backend.Move(instruction.a, instruction.b); break;
        case Op::LoadConst: {
            const std::int32_t offset = instruction.imm * 24;
            if (!Backend::PointerOffsetFits(offset)) {
                backend.Generic(pc, false, labels);
                break;
            }
            backend.FramePointer(FRAME_CONSTANTS);
            backend.CopyFromPointer(instruction.a, offset);
            break;
        }
        case Op::SetLast:
            backend.FramePointer(FRAME_LAST);
            backend.CopyToPointer(0, instruction.a);
            break;
        case Op::LoadLocal: {
            // Liaison liee et valeur non nulle (ni nil ni marque de pointeur
            // deplace) : copie directe ; sinon recherche par l'interpreteur.
            const std::size_t slow = as.NewLabel();
            backend.FramePointer(FRAME_SLOTS);
            backend.PointerLoad(static_cast<std::int32_t>(instruction.b) * 8);
            backend.GuardPointerByte(BINDING_BOUND, 0, false, slow);
            backend.GuardPointerByte(BINDING_VALUE, 0, false, slow);
            backend.CopyFromPointer(instruction.a, BINDING_VALUE);
            backend.Jump(next);
            as.Bind(slow);
            backend.Generic(pc, false, labels);
            break;
        }
        case Op::StoreLocal: {
            // int dans une variable int non typee (ou int), liee, non constante :
            // Store se reduit a une copie (ni conversion, ni propriete).
            const std::size_t slow = as.NewLabel();
            backend.GuardKind(instruction.a, KIND_INT, slow);
            backend.FramePointer(FRAME_SLOTS);
            backend.PointerLoad(static_cast<std::int32_t>(instruction.b) * 8);
            backend.GuardPointerByte(BINDING_BOUND, 0, false, slow);
            backend.GuardPointerByte(BINDING_CONSTANT, 0, true, slow);
            backend.GuardPointerByte(BINDING_VALUE, KIND_INT, true, slow);
            backend.GuardPointerByte(BINDING_TYPE_POINTER, 0, true, slow);
            backend.GuardPointerByte(BINDING_TYPE_CONCEPT, 0, true, slow);
            backend.GuardPointerByteEither(BINDING_TYPE_KIND, TypeTag::ANY, KIND_INT, slow);
            backend.CopyToPointer(BINDING_VALUE, instruction.a);
            backend.Jump(next);
            as.Bind(slow);
            backend.Generic(pc, false, labels);
            break;
        }
        case Op::MulInt: {
            const std::size_t slow = as.NewLabel();
            backend.GuardKind(instruction.b, KIND_INT, slow);
            backend.GuardKind(instruction.c, KIND_INT, slow);
            backend.Multiply(instruction, slow);
            backend.Jump(next);
            as.Bind(slow);
            backend.Generic(pc, false, labels);
            break;
        }
        case Op::CompareInt: {
            const std::size_t slow = as.NewLabel();
            const std::size_t no = as.NewLabel();
            backend.GuardKind(instruction.b, KIND_INT, slow);
            backend.GuardKind(instruction.c, KIND_INT, slow);
            backend.BranchUnless(static_cast<TokenType>(instruction.imm), instruction.b, instruction.c, no);
            backend.StoreValue(instruction.a, KIND_BOOL, 1);
            backend.Jump(next);
            as.Bind(no);
            backend.StoreValue(instruction.a, KIND_BOOL, 0);
            backend.Jump(next);
            as.Bind(slow);
            backend.Generic(pc, false, labels);
            break;
        }
        case Op::AddInt:
        case Op::SubInt:
        case Op::AddIntImm: {
            const std::size_t slow = as.NewLabel();
            backend.GuardKind(instruction.b, KIND_INT, slow);
            if (instruction.op != Op::AddIntImm) backend.GuardKind(instruction.c, KIND_INT, slow);
            backend.Arithmetic(instruction.op, instruction, slow);
            backend.Jump(next);
            as.Bind(slow);
            backend.Generic(pc, false, labels);
            break;
        }
        case Op::BranchInt: {
            const std::size_t slow = as.NewLabel();
            backend.GuardKind(instruction.b, KIND_INT, slow);
            backend.GuardKind(instruction.c, KIND_INT, slow);
            backend.BranchUnless(static_cast<TokenType>(instruction.a), instruction.b, instruction.c,
                                 at(static_cast<std::size_t>(instruction.imm)));
            backend.Jump(next);
            as.Bind(slow);
            backend.Generic(pc, true, labels);
            break;
        }
        case Op::Jump: {
            const auto target = static_cast<std::size_t>(instruction.imm);
            if (target <= pc) backend.Tick(labels);
            backend.Jump(at(target));
            break;
        }
        case Op::JumpIfFalse:
        case Op::JumpIfTrue: {
            const auto target = static_cast<std::size_t>(instruction.imm);
            const std::size_t slow = as.NewLabel();
            const std::size_t taken = as.NewLabel();
            backend.GuardKind(instruction.a, KIND_BOOL, slow);
            backend.BranchIfBool(instruction.a, instruction.op == Op::JumpIfTrue, taken);
            backend.Jump(next);
            as.Bind(taken);
            if (target <= pc) backend.Tick(labels);
            backend.Jump(at(target));
            as.Bind(slow);
            backend.Generic(pc, true, labels);
            break;
        }
        default: backend.Generic(pc, IsControl(instruction.op), labels); break;
        }
    }
    as.Bind(at(size));
    backend.Jump(labels.ok);
    backend.Epilogue(labels);
    if (as.Overflow() || as.Size() > code_capacity) {
        ReleaseExecutable(memory, total);
        return false;
    }
    backend.Resolve(as);
    for (std::size_t pc = 0; pc <= size; ++pc) {
        table[pc] = reinterpret_cast<std::uintptr_t>(memory) + static_cast<std::uint64_t>(as.LabelOffset(at(pc)));
    }
    Backend::Synchronize(memory, as.Size());
    unit.native.code = memory;
    unit.native.size = total;
    return true;
}

void PrepareNativeCall(const NativeCode& code) {
#if defined(__riscv)
    // Le cache d'instructions d'un autre hart peut ignorer le code ecrit :
    // on synchronise celui qui va l'executer.
    if (code.code != nullptr) asm volatile("fence.i" : : : "memory");
#else
    (void)code;
#endif
}

#else

const char* NativeArchitecture() { return nullptr; }

bool NativeCompile(const Unit& unit, const NativeHelpers& helpers) {
    (void)helpers;
    unit.native.tried = true;
    return false;
}

void PrepareNativeCall(const NativeCode& code) { (void)code; }

#endif

[[gnu::weak]] std::uint8_t* AllocateExecutable(std::size_t size) { return new std::uint8_t[size]; }

[[gnu::weak]] void ReleaseExecutable(std::uint8_t* code, std::size_t size) {
    (void)size;
    delete[] code;
}

} /* namespace aura::shell::lang */
