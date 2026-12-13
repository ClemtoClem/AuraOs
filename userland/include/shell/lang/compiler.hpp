#pragma once

/**
 * @file compiler.hpp
 * @brief Compilateur d'Aura Shell : IR a registres, optimiseur, verificateur,
 *        moteurs d'execution et fichiers `.auc`.
 *
 * ## Chaine
 * ```text
 * texte -> lexer -> parser -> AST -> Sema (types, diagnostics)
 *       -> Compiler (IR par instance) -> Optimize -> Verify
 *       -> moteur : natif (code machine) | bytecode (IR interprete) | arbre
 * ```
 *
 * ## Semantique identique a l'interpreteur
 * Le code compile partage l'etat de l'interpreteur : les variables locales
 * restent des liaisons de la portee courante (reservees a l'entree, invisibles
 * tant que leur `let` n'a pas eu lieu : la portee dynamique est conservee),
 * les affectations passent par `Store` (types, pointeurs RAII), les appels par
 * `CallValue`. Les operations typees (`AddInt`...) ont un chemin rapide garde :
 * si les valeurs n'ont pas le type prouve, l'operation generique s'applique.
 * Une construction que l'IR ne decrit pas (classe, `own`, membre...) est
 * evaluee par l'interpreteur (`EvalNode`, `ExecNode`) : la couverture est
 * totale, le gain se concentre sur les boucles et le calcul.
 *
 * ## Monomorphisation
 * Une unite est produite par instance de l'analyse (fonction + types des
 * arguments, templates compris) et une unite generique par fonction. A l'appel,
 * l'unite dont la signature correspond aux types des arguments est choisie.
 *
 * ## Fichier .auc
 * IR verifie, noeuds de l'AST (relogeables : les identifiants sont relatifs),
 * noms, textes et source, sous une somme CRC32 : `run("x.auc")` verifie et
 * execute sans analyser le texte. Le fichier ne contient jamais de code
 * machine : celui-ci est regenere a la volee pour l'architecture courante.
 */

#include <cstddef>
#include <cstdint>

#include "lib/string.hpp"
#include "lib/text.hpp"
#include "lib/vector.hpp"
#include "shell/lang/ast.hpp"
#include "shell/lang/lexer.hpp"
#include "shell/lang/value.hpp"

namespace aura::shell::lang {

    class Interpreter;
    class Sema;

    /**
     * Operations de l'IR. Valeurs stockees dans les fichiers .auc : ajouter en
     * fin uniquement.
     *
     * | op          | operandes                       | effet                                   |
     * |-------------|---------------------------------|-----------------------------------------|
     * | LoadNil     | a                               | r[a] = nil                              |
     * | LoadBool    | a, imm                          | r[a] = imm != 0                         |
     * | LoadInt     | a, imm                          | r[a] = imm (int64)                      |
     * | LoadConst   | a, imm = constante              | r[a] = k[imm]                           |
     * | Move        | a, b                            | r[a] = r[b]                             |
     * | LoadLocal   | a, b = locale                   | r[a] = locale b (sinon recherche)       |
     * | StoreLocal  | a = source, b = locale          | affectation `x = r[a]`                  |
     * | LoadName    | a, imm = nom                    | r[a] = recherche dynamique              |
     * | StoreName   | a = source, imm = nom           | affectation dynamique                   |
     * | Let         | a = source, imm = noeud Let     | declaration (type, const)               |
     * | SetLast     | a                               | resultat de la commande = r[a]          |
     * | Binary      | a, b, c, imm = operateur        | r[a] = r[b] op r[c]                     |
     * | Unary       | a, b, imm = operateur           | r[a] = op r[b]                          |
     * | AddInt...   | a, b, c                         | int64 verifie, sinon generique          |
     * | AddIntImm   | a, b, imm                       | r[a] = r[b] + imm                       |
     * | CompareInt  | a, b, c, imm = operateur        | r[a] = r[b] op r[c] (booleen)           |
     * | Jump        | imm = cible                     |                                         |
     * | JumpIfFalse | a, imm                          | saut si r[a] est faux                   |
     * | JumpIfTrue  | a, imm                          | saut si r[a] est vrai                   |
     * | BranchInt   | a = operateur, b, c, imm        | saut si (r[b] op r[c]) est faux         |
     * | Call        | a, b = appele, c = nb, imm = 1er| r[a] = r[b](r[imm]..r[imm+c-1])          |
     * | IterPrepare | a                               | r[a] iterable, r[a+1] nombre, r[a+2] = 0|
     * | IterNext    | a, b = nom, imm = sortie        | lie l'element suivant, sinon saute      |
     * | EvalNode    | a, imm = noeud                  | r[a] = evaluation par l'interpreteur    |
     * | ExecNode    | imm = noeud, puis 2 Data        | instruction par l'interpreteur          |
     * | Data        | imm                             | cible de break / continue d'un ExecNode |
     * | Return      | a                               | retourne r[a]                           |
     * | ReturnNil   |                                 | retourne nil                            |
     * | ToBool      | a, b                            | r[a] = booleen de r[b]                  |
     *
     * Les operations generiques (Binary, Unary, repli d'AddInt...) signalent
     * leurs erreurs a la ligne du noeud d'origine (`Unit::origins`).
     */
    enum class Op : std::uint8_t {
        Nop,
        LoadNil,
        LoadBool,
        LoadInt,
        LoadConst,
        Move,
        LoadLocal,
        StoreLocal,
        LoadName,
        StoreName,
        Let,
        SetLast,
        Binary,
        Unary,
        AddInt,
        SubInt,
        MulInt,
        AddIntImm,
        CompareInt,
        Jump,
        JumpIfFalse,
        JumpIfTrue,
        BranchInt,
        Call,
        IterPrepare,
        IterNext,
        EvalNode,
        ExecNode,
        Data,
        Return,
        ReturnNil,
        ToBool,
        Count_,
    };

    struct Instruction {
        Op op = Op::Nop;
        std::uint8_t a = 0;
        std::uint8_t b = 0;
        std::uint8_t c = 0;
        std::int32_t imm = 0;
    };
    static_assert(sizeof(Instruction) == 8, "Instruction : 8 octets");

    [[nodiscard]] const char* OpName(Op op);

    /// Code machine d'une unite (moteur natif).
    struct NativeCode {
        std::uint8_t* code = nullptr;
        std::size_t size = 0;
        bool tried = false;  ///< generation deja tentee (reussie ou non)
    };

    /**
     * Contexte passe au code machine (premier argument). Disposition figee :
     * le code genere lit `registers` a l'offset 0.
     */
    struct NativeFrame {
        Value* registers = nullptr;   ///< +0
        Interpreter* vm = nullptr;    ///< +8
        const struct Unit* unit = nullptr;
        const void* slots = nullptr;  ///< +24 liaisons des locales (Interpreter::Binding* const*)
        Value* last = nullptr;        ///< +32 resultat de la commande (SetLast)
        const Value* constants = nullptr;  ///< +40 constantes de l'unite
        std::uint8_t flow = 0;        ///< Interpreter::Flow
    };

    /// Point d'entree : 1 si l'unite s'est terminee normalement, 0 en erreur.
    using NativeEntry = std::int64_t (*)(NativeFrame*);

    /// Fonctions appelees par le code machine.
    struct NativeHelpers {
        /// Execute l'instruction `pc` : suivante (>= 0), -1 erreur, -2 fin.
        std::int64_t (*execute)(NativeFrame*, std::uint64_t) = nullptr;
        /// Etape du budget (sauts arriere) : 0 si le budget est epuise.
        std::int64_t (*tick)(NativeFrame*) = nullptr;
    };

    /// Unite compilee : une fonction (instance) ou le programme d'un texte.
    struct Unit {
        static constexpr std::uint8_t ANY = 0xFF;
        static constexpr std::size_t MAX_REGISTERS = 120;

        NodeId function = INVALID_NODE;      ///< FunctionDecl ou Lambda ; INVALID : programme
        std::uint8_t argument_count = 0;
        std::uint8_t signature[8]{};         ///< ValueKind attendu par argument, ANY : quelconque
        bool generic = true;
        std::uint8_t registers = 0;
        std::uint16_t source_size = 0;       ///< instructions avant optimisation
        aura::kernel::lib::Vector<Instruction> code{};
        aura::kernel::lib::Vector<NodeId> origins{};  ///< noeud source de chaque instruction
        aura::kernel::lib::Vector<Value> constants{};
        aura::kernel::lib::Vector<NameId> names{};   ///< LoadName, StoreName, IterNext
        aura::kernel::lib::Vector<NameId> locals{};  ///< liaisons reservees (LoadLocal, StoreLocal)
        mutable NativeCode native{};  ///< genere a la demande (moteur natif)

        Unit() = default;
        Unit(const Unit&) = delete;
        Unit& operator=(const Unit&) = delete;
        ~Unit();
    };

    /**
     * @brief Traduit l'AST en IR.
     *
     * `sema` (facultatif) fournit les types prouves : sans lui, toutes les
     * operations sont generiques (unite generique).
     */
    class Compiler {
    public:
        Compiler(Interpreter& vm, const Sema* sema, std::size_t instance);

        /// Corps d'une fonction (FunctionDecl ou Lambda).
        bool CompileFunction(NodeId function, Unit& unit);
        /// Instructions de premier niveau d'un texte (variables globales).
        bool CompileProgram(NodeId first, Unit& unit);
        [[nodiscard]] const char* Error() const { return m_error; }

    private:
        struct Loop {
            aura::kernel::lib::Vector<std::size_t> breaks{};
            aura::kernel::lib::Vector<std::size_t> continues{};
            std::int32_t continue_target = -1;  ///< connu d'avance (while), sinon a reporter
        };

        bool Statements(NodeId first);
        bool Statement(NodeId node);
        bool Expression(NodeId node, std::uint8_t target);
        bool Condition(NodeId node, std::size_t& jump);  ///< saut si faux, a reporter
        bool Fallback(NodeId node);                      ///< ExecNode + cibles
        bool AllocateTemp(std::uint8_t& reg);
        std::size_t Emit(Op op, std::uint8_t a = 0, std::uint8_t b = 0, std::uint8_t c = 0, std::int32_t imm = 0);
        void Patch(std::size_t at, std::size_t target);
        bool Constant(Value value, std::int32_t& index);
        bool NameIndex(NameId name, std::int32_t& index);
        [[nodiscard]] int LocalIndex(NameId name) const;
        void CollectLocals(NodeId first, std::uint8_t depth);
        bool AddLocal(NameId name);
        [[nodiscard]] bool IsInt(NodeId node) const;
        bool Fail(const char* message);

        Interpreter& m_vm;
        const Sema* m_sema;
        std::size_t m_instance;
        Unit* m_unit = nullptr;
        std::uint8_t m_top = 0;
        NodeId m_origin = INVALID_NODE;
        bool m_program = false;
        Loop* m_loops[16]{};
        std::uint8_t m_loop_depth = 0;
        const char* m_error = nullptr;
    };

    /// Pliage de constantes, sauts enchaines, code mort, fusions (AddIntImm, BranchInt).
    void Optimize(Unit& unit);
    /// Verifie la structure d'une unite (registres, cibles, constantes, noeuds).
    [[nodiscard]] bool Verify(const Unit& unit, const NodeArena& nodes, aura::kernel::lib::BasicText<96>& error);
    /// Desassemblage lisible (une instruction par ligne).
    void Disassemble(const Unit& unit, const NamePool& names, const ValueArena& values,
                     aura::kernel::lib::String& output);

    // --- Moteur natif (native.cpp) ---
    /// Genere le code machine de l'unite. `false` : l'unite reste en bytecode.
    bool NativeCompile(const Unit& unit, const NativeHelpers& helpers);
    /// Nom de l'architecture du moteur natif (x86_64, aarch64, riscv64), nul sinon.
    [[nodiscard]] const char* NativeArchitecture();
    /// Avant d'entrer dans du code genere (riscv64 : fence.i du hart courant).
    void PrepareNativeCall(const NativeCode& code);
    /// Memoire executable du code genere (surchargee par les tests hote).
    [[nodiscard]] std::uint8_t* AllocateExecutable(std::size_t size);
    void ReleaseExecutable(std::uint8_t* code, std::size_t size);

} /* namespace aura::shell::lang */
