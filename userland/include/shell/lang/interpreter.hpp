#pragma once

/**
 * @file interpreter.hpp
 * @brief Evaluateur du langage Aura Shell.
 *
 * ## Modele
 * Arbre syntaxique interprete directement, avec un budget d'etapes. Ce dernier
 * n'est pas une precaution theorique : un `while true { }` saisi par erreur
 * doit rendre la main au terminal, pas figer le service qui execute toutes les
 * commandes. Le budget rend chaque commande terminairement bornee.
 *
 * ## Sepakers
 * L'interpreteur ne connait ni fichier, ni processus, ni framebuffer. Il
 * appelle un `ShellHost` pour les namespaces natifs (`file`, `system`, ...).
 * Les tests peuvent donc fournir un hote factice et verifier le langage sans
 * demarrer un systeme de fichiers.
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

    /// Sortie maximale d'une commande : au-dela, elle est tronquee (une boucle
    /// d'`echo` ne doit pas epuiser le tas du noyau).
    inline constexpr std::size_t MAX_OUTPUT = 256 * 1024;

    /// Ajoute `text` a `output` en respectant `MAX_OUTPUT`.
    inline void AppendOutput(aura::kernel::lib::String& output, aura::kernel::lib::StringView text) {
        if (output.GetLength() >= MAX_OUTPUT) return;
        const std::size_t room = MAX_OUTPUT - output.GetLength();
        if (text.Size() <= room) {
            output.Append(text);
            return;
        }
        output.Append(text.Sub(0, room));
        output.Append("\n[sortie tronquee]\n");
    }

    class ShellHost {
    public:
        virtual ~ShellHost() = default;

        /// Sortie de la commande en cours, pour les methodes qui affichent
        /// beaucoup (history.list) plutot que de rendre une valeur.
        void SetOutput(aura::kernel::lib::String* output) { m_output = output; }

        /**
         * @brief Appelle une methode d'un namespace.
         * @returns `false` si la methode n'existe pas ; l'interpreteur ajoute
         *          alors un diagnostic.
         */
        virtual bool Call(NativeNamespace ns, aura::kernel::lib::StringView method,
                          const Value* arguments, std::size_t count,
                          ValueArena& arena, Value& result,
                          aura::kernel::lib::Text& error) = 0;

        /**
         * @brief `help(sujet)` : ouvre l'aide interactive du terminal.
         * @returns `false` si aucune aide interactive n'est disponible (shell
         *          non interactif, tests) ; l'interpreteur ecrit alors l'aide
         *          en texte dans la sortie.
         */
        virtual bool OpenHelp(aura::kernel::lib::StringView topic) {
            (void)topic;
            return false;
        }

        /**
         * @brief `run(chemin)` : lit le texte d'un script.
         * @returns `false` avec un diagnostic si le fichier est illisible.
         */
        virtual bool ReadScript(aura::kernel::lib::StringView path, aura::kernel::lib::String& source,
                                aura::kernel::lib::Text& error) {
            (void)path;
            (void)source;
            error.Assign("scripts indisponibles");
            return false;
        }

        /**
         * @brief `compile(source, "x.auc")` : ecrit un fichier (octets bruts).
         * @returns `false` avec un diagnostic si l'ecriture est impossible.
         */
        virtual bool WriteFile(aura::kernel::lib::StringView path, aura::kernel::lib::StringView bytes,
                               aura::kernel::lib::Text& error) {
            (void)path;
            (void)bytes;
            error.Assign("ecriture de fichiers indisponible");
            return false;
        }

    protected:
        void Write(aura::kernel::lib::StringView text) {
            if (m_output != nullptr) AppendOutput(*m_output, text);
        }

    private:
        aura::kernel::lib::String* m_output = nullptr;
    };

    struct Unit;
    struct NativeFrame;
    struct NativeHelpers;
    class Sema;

    /// Moteur d'execution des fonctions et des commandes (voir compiler.hpp).
    enum class ExecutionEngine : std::uint8_t { Native, Bytecode, Tree };

    /// Chemin d'un fichier compile (`.auc`).
    [[nodiscard]] bool IsCompiledPath(aura::kernel::lib::StringView path);

    /// Fonction native designee par `name` (echo, count...).
    [[nodiscard]] bool FindBuiltin(aura::kernel::lib::StringView name, Builtin& builtin);

    class Interpreter {
        friend class Sema;
        friend class Compiler;

    public:
        static constexpr std::size_t MAX_FUNCTIONS = 64;
        static constexpr std::size_t MAX_CLASSES = 16;
        static constexpr std::size_t MAX_METHODS = 8;
        static constexpr std::size_t MAX_FIELDS = 8;
        static constexpr std::size_t MAX_FRAMES = 16;
        static constexpr std::size_t MAX_BINDINGS = 48;
        static constexpr std::size_t MAX_GLOBALS = 96;
        static constexpr std::size_t MAX_PARAMS = 8;
        static constexpr std::size_t STEP_BUDGET = 50000;
        /// `run()` imbriques : un script peut en lancer un autre, pas a l'infini.
        static constexpr std::size_t MAX_SCRIPT_DEPTH = 4;
        static constexpr std::size_t MAX_SCRIPT_BYTES = 64 * 1024;
        /// Fichier `.auc` : source, IR et tables (auc.cpp).
        static constexpr std::size_t MAX_COMPILED_BYTES = 256 * 1024;
        /// Analyses retenues par commande (commande + scripts lances).
        static constexpr std::size_t MAX_SOURCES = 128;

        /// Nature d'un nom global, pour la completion.
        enum class SymbolKind : std::uint8_t { Variable, Function, Class };
        using SymbolVisitor = void (*)(void* context, aura::kernel::lib::StringView name, SymbolKind kind);

        Interpreter();
        ~Interpreter();
        Interpreter(const Interpreter&) = delete;
        Interpreter& operator=(const Interpreter&) = delete;

        void SetHost(ShellHost* host) { m_host = host; }
        [[nodiscard]] ShellHost* Host() const { return m_host; }

        /**
         * @brief Analyse et execute une commande.
         *
         * @param source Commande UTF-8.
         * @param output Recoit ce que le script ecrit (`echo`).
         * @param error  Recoit le diagnostic en cas d'echec.
         * @returns `true` si l'analyse et l'execution ont abouti.
         */
        [[nodiscard]] bool Execute(aura::kernel::lib::StringView source, aura::kernel::lib::String& output,
                                   aura::kernel::lib::Text& error);

        /// Efface variables, fonctions, classes et valeurs allouees.
        void Reset();

        /**
         * @brief Avertissements de l'analyse statique de la derniere commande
         *        (« ligne N: avertissement: ... », un par ligne).
         *
         * Les erreurs de l'analyse bloquent l'execution et passent par
         * `error` ; les avertissements n'empechent rien et restent a part,
         * pour ne pas se meler a la sortie du script.
         */
        [[nodiscard]] const aura::kernel::lib::String& Warnings() const { return m_warnings; }

        /**
         * @brief Recupere la memoire des commandes precedentes.
         *
         * Appelee au debut de chaque `Execute` : textes, listes, tables et
         * objets inatteignables depuis les variables globales sont liberes,
         * les fonctions qui ne sont plus referencees aussi, et les noeuds des
         * commandes qui n'ont rien defini de durable sont rendus. Une session
         * interactive peut ainsi enchainer les commandes sans epuiser ses
         * reservoirs. Publique pour les tests.
         */
        void Collect();

        /// Visite les variables, fonctions et classes globales.
        void ForEachSymbol(SymbolVisitor visit, void* context) const;

        [[nodiscard]] ValueArena& Arena() { return m_values; }
        [[nodiscard]] const ValueArena& Arena() const { return m_values; }
        [[nodiscard]] NamePool& Names() { return m_names; }
        [[nodiscard]] NodeArena& Nodes() { return m_nodes; }
        [[nodiscard]] Value LastResult() const { return m_last_result; }
        // Valeur de `answer` : resultat non nul de la derniere commande reussie.
        [[nodiscard]] Value Answer() const { return m_answer; }
        [[nodiscard]] std::uint32_t StepsUsed() const { return m_steps; }
        /// Cellules de pointeurs vivantes (tests, diagnostics).
        [[nodiscard]] std::size_t LivePointers() const { return m_values.LiveCellCount(); }
        [[nodiscard]] std::size_t FunctionCount() const { return m_function_count; }

        /// Moteur courant : natif, bytecode (IR interprete) ou arbre (reference).
        [[nodiscard]] ExecutionEngine CurrentEngine() const { return m_engine; }
        /// `false` si le moteur demande n'existe pas sur cette architecture.
        bool SetEngine(ExecutionEngine engine);
        /// Unites compilees retenues (fonctions des commandes precedentes).
        [[nodiscard]] std::size_t UnitCount() const { return m_units.GetSize(); }
        /// Appels executes par une unite compilee depuis la creation (tests).
        [[nodiscard]] std::uint32_t CompiledRuns() const { return m_compiled_runs; }

    private:
        struct FunctionDefinition {
            NameId name = INVALID_NAME;
            NodeId declaration = INVALID_NODE;  ///< FunctionDecl ou Lambda (templates)
            NodeId parameters = INVALID_NODE;
            NodeId body = INVALID_NODE;
            NodeId return_type = INVALID_NODE;
            NodeId type_params = INVALID_NODE;
            NodeId class_type_params = INVALID_NODE;  ///< methode d'une classe template
            std::uint8_t parameter_count = 0;
            bool used = false;
        };

        struct MethodDefinition {
            NameId name = INVALID_NAME;
            std::uint16_t function = 0;
        };

        struct FieldDefinition {
            NameId name = INVALID_NAME;
            NodeId initializer = INVALID_NODE;
            NodeId type = INVALID_NODE;
        };

        struct ClassDefinition {
            NameId name = INVALID_NAME;
            NameId parent_name = INVALID_NAME;
            std::int16_t parent = -1;
            MethodDefinition methods[MAX_METHODS]{};
            std::uint8_t method_count = 0;
            FieldDefinition fields[MAX_FIELDS]{};
            std::uint8_t field_count = 0;
            struct StaticField {
                NameId name = INVALID_NAME;
                Value value{};
            };
            StaticField static_fields[MAX_FIELDS]{};
            std::uint8_t static_field_count = 0;
            MethodDefinition static_methods[MAX_METHODS]{};
            std::uint8_t static_method_count = 0;
            NodeId type_params = INVALID_NODE;
            bool abstract = false;
            bool used = false;
        };

    public:
        /**
         * @brief Liaison d'un nom dans une portee.
         *
         * Le code compile reserve d'avance une liaison par variable locale
         * (`bound` faux) : il y accede alors par son index, sans chercher le
         * nom. Une liaison non liee est invisible pour la recherche par nom, ce
         * qui garde la portee dynamique de l'interpreteur.
         */
        struct Binding {
            NameId name = INVALID_NAME;
            Value value{};
            bool constant = false;
            bool bound = true;
            TypeTag type{};
        };
    private:

        struct Frame {
            Binding bindings[MAX_BINDINGS]{};
            std::uint8_t count = 0;
            /// Parametres de template visibles (fonction, classe) : leurs noms
            /// sont des types, pas des variables.
            NodeId type_params[2] = {INVALID_NODE, INVALID_NODE};
        };

        enum class Flow : std::uint8_t { Normal, Return, Break, Continue };

        /// Texte analyse dont les noeuds occupent [start, end) : conserve tant
        /// qu'une fonction ou une classe y pointe, pour pouvoir le reanalyser
        /// lors d'un tassement des noeuds.
        struct ParsedSource {
            NodeId start = 0;
            NodeId end = 0;
            aura::kernel::lib::String source{};
        };

        // --- Analyse et scripts ---
        bool ParseAndRun(aura::kernel::lib::StringView source, Value& result);
        /// Analyse statique d'un texte qui vient d'etre lu (sema.hpp).
        bool Analyze(NodeId program, NodeId first, NodeId end);
        bool RunScript(aura::kernel::lib::StringView path, Value& result);
        bool Help(const Value* arguments, std::size_t count, Value& result);

        // --- Recuperation ---
        void CollectValues();
        void CollectFunctions();
        bool CollectNodes();
        [[nodiscard]] bool RangeIsLive(NodeId start, NodeId end) const;

        // --- Instructions ---
        bool ExecuteList(NodeId first, Flow& flow);
        bool ExecuteNode(NodeId node, Flow& flow);
        bool ExecuteBlock(NodeId first, Flow& flow);

        // --- Expressions ---
        bool Evaluate(NodeId node, Value& value);
        bool EvaluateCall(NodeId node, Value& value);
        bool EvaluateMember(NodeId node, Value& value);
        bool EvaluateBinary(NodeId node, Value& value);
        /// Operateur binaire sur deux valeurs deja evaluees (hors `|`, `&&`, `||`).
        bool BinaryValues(NodeId node, TokenType op, Value left, Value right, Value& value);
        bool UnaryValue(NodeId node, TokenType op, Value operand, Value& value);
        bool Arithmetic(NodeId node, TokenType op, Value left, Value right, Value& value);
        [[nodiscard]] Value IntegerLiteral(NodeId node, bool negative) const;
        bool EvaluateTyped(NodeId node, const TypeTag* type, Value& value);
        bool CastBuiltin(ValueKind target, const Value* arguments, std::size_t count, Value& result);
        static void NormalizeIndex(Value& index);
        bool EvaluateUnary(NodeId node, Value& value);
        bool EvaluateAssignment(NodeId node, Value& value);
        bool EvaluateArguments(NodeId first, Value* arguments, std::size_t capacity,
                               std::size_t& count);
        bool EvaluateList(NodeId node, Value& value);
        bool EvaluateTable(NodeId node, Value& value);

        // --- Appels ---
        bool EnumFrom(Value table, const Value* arguments, std::size_t count, Value& result, NodeId node);
        bool CallValue(Value callee, const Value* arguments, std::size_t count,
                       Value& result);
        bool CallFunction(std::uint16_t function, const Value* arguments,
                          std::size_t count, Value& result);
        bool CallClass(std::uint16_t class_index, const Value* arguments,
                       std::size_t count, Value& result);
        bool CallBuiltin(Builtin builtin, const Value* arguments, std::size_t count,
                         Value& result);
        bool CallNative(NativeNamespace ns, aura::kernel::lib::StringView method,
                        const Value* arguments, std::size_t count, Value& result);
        bool CallValueMethod(Value object, aura::kernel::lib::StringView method,
                             const Value* arguments, std::size_t count,
                             Value& result);

        // --- Objets ---
        bool Instantiate(std::uint16_t class_index, const Value* arguments,
                         std::size_t count, Value& result);
        bool FindMethod(std::uint16_t class_index, NameId name,
                        std::uint16_t& function,
                        std::uint16_t* owner = nullptr) const;
        bool FindStaticMethod(std::uint16_t class_index, NameId name,
                              std::uint16_t& function) const;
        bool FindStaticField(std::uint16_t class_index, NameId name,
                             Value& value) const;
        bool SetStaticField(std::uint16_t class_index, NameId name, Value value);
        bool CallStaticMethod(std::uint16_t class_index, NameId name,
                              const Value* arguments, std::size_t count,
                              Value& result);
        bool CallSuperMethod(Value super, aura::kernel::lib::StringView method,
                             const Value* arguments, std::size_t count,
                             Value& result);
        [[nodiscard]] bool DerivesFrom(std::uint16_t class_index,
                                       std::uint16_t target) const;
        bool HasField(Value object, NameId name, std::size_t& index) const;
        /// Valeur initiale d'un champ d'instance (nil sans initialiseur).
        bool EvaluateField(const FieldDefinition& field, const TypeTag& type, Value& value);

        // --- Definitions ---
        bool DefineFunction(NodeId node, std::uint16_t& index);
        bool DefineClass(NodeId node);

        // --- Environnement ---
        [[nodiscard]] bool PushFrame();
        /// Ferme la portee : libere ses proprietaires (RAII). Si `result`
        /// designe un proprietaire local, sa propriete passe a l'appelant.
        void PopFrame(Value* result = nullptr);
        [[nodiscard]] Binding* FindBinding(NameId name);
        bool BindParameters(std::uint16_t function, const Value* arguments, std::size_t count);
        bool ExecuteBody(std::uint16_t function, Flow& flow);
        /// Appel d'une fonction ou d'une methode (`self` non nul) dans une
        /// nouvelle portee. `owner` : classe qui definit la methode (super).
        bool InvokeFunction(std::uint16_t function, const Value* self, std::uint16_t owner,
                            const Value* arguments, std::size_t count, Value& result,
                            const char* too_many);

        // --- Pointeurs RAII (interpreter_memory.cpp) ---
        /// Range `value` dans un emplacement possedant (variable, champ) :
        /// adopte une propriete en transit, compte une copie de `share`,
        /// degrade la copie d'un `own` en emprunt. Relache l'ancienne valeur.
        bool Store(Value& slot, Value value, const TypeTag* type = nullptr, NameId name = INVALID_NAME);
        bool Release(Value old);
        bool Destroy(std::size_t cell);
        bool FinalizeObject(Value object, std::uint16_t* pending, std::size_t& pending_count);
        bool RunDestructor(Value object);
        bool Deref(Value pointer, Value& target, NodeId node = INVALID_NODE);
        bool CheckContainer(Value value, NodeId node = INVALID_NODE);
        bool CheckObject(Value object, NodeId node = INVALID_NODE);
        bool MakePointer(Value target, PointerKind kind, Value& pointer, NodeId node);
        bool BorrowPointer(Value pointer, PointerKind kind, Value& result, NodeId node);
        bool MoveTarget(NodeId target, Value& value);
        bool DropTarget(NodeId target);
        bool MoveSlot(Value& slot, NameId name, std::uint16_t line, Value& value);
        bool DropSlot(Value& slot, NameId name, std::uint16_t line);
        bool FailMark(Value mark, NameId name, NodeId node);
        bool PointerBuiltin(Builtin builtin, const Value* arguments, std::size_t count, Value& result);
        /// compile(), disasm(), engine() (engine.cpp).
        bool CompilerBuiltin(Builtin builtin, const Value* arguments, std::size_t count, Value& result);
        void FinalizeUnreachable();
        void MarkRoots();

        // --- Moteur compile (engine.cpp) ---
        static constexpr std::size_t MAX_UNITS = 192;
        static constexpr std::size_t REGISTER_STACK = 2048;
        /// Compile les instances analysees par `sema` (fonctions et programme).
        void CompileUnits(const Sema& sema);
        /// Execute le corps de la fonction par une unite compilee ; `ran`
        /// faux : aucune unite ne convient, l'arbre s'en charge.
        bool RunCompiledBody(std::uint16_t function, Flow& flow, bool& ran);
        bool RunProgramUnit(Unit& unit, Flow& flow, bool& ran);
        bool RunUnit(const Unit& unit, Binding* const* slots, Flow& flow);
        static constexpr std::int64_t FAILED = -1;  ///< ExecuteOne : erreur
        static constexpr std::int64_t STOP = -2;    ///< ExecuteOne : fin de l'unite
        /// Execute l'instruction `pc` : indice suivant, FAILED ou STOP.
        std::int64_t ExecuteOne(const Unit& unit, Binding* const* slots, Value* r, std::size_t pc, Flow& flow);
        static std::int64_t NativeExecute(NativeFrame* frame, std::uint64_t pc);
        static std::int64_t NativeTick(NativeFrame* frame);
        [[nodiscard]] static NativeHelpers Helpers();
        /// Oublie les unites dont la fonction est a partir du noeud `from`.
        void ClearUnits(NodeId from);
        /// Textes constants deplaces par un tassement des valeurs.
        void RelocateUnits();
        bool CompileReport(aura::kernel::lib::StringView path, aura::kernel::lib::StringView output_path,
                           Value& result);
        // --- Fichiers .auc (auc.cpp) ---
        bool WriteCompiled(aura::kernel::lib::StringView path, aura::kernel::lib::StringView source, NodeId program,
                           NodeId start, NodeId end, aura::kernel::lib::Text& error);
        bool RunCompiled(aura::kernel::lib::StringView bytes, Value& result);
        void DisassembleFunction(NodeId declaration, aura::kernel::lib::String& output) const;
        /// `checked` faux : `let x: int` sans valeur lie nil sans verifier le
        /// type (l'analyse statique interdit de lire x avant de l'affecter).
        bool Bind(NameId name, Value value, bool constant = false, const TypeTag* type = nullptr,
                  bool checked = true);

        // --- Types (interpreter_types.cpp) ---
        /// Traduit une annotation en type verifiable ; les parametres de
        /// template visibles deviennent `any` avec leur contrainte.
        bool ResolveType(NodeId type, TypeTag& tag);
        [[nodiscard]] bool Conforms(const TypeTag& tag, Value value) const;
        /// Echec « x : int attendu, text obtenu ».
        bool FailType(const TypeTag& tag, Value value, NameId name, const char* what = nullptr);
        void DescribeType(const TypeTag& tag, aura::kernel::lib::BasicText<64>& text) const;
        [[nodiscard]] bool IsTypeParameter(NameId name, Concept& constraint, std::uint16_t& klass);
        bool Assign(NameId name, Value value);
        [[nodiscard]] bool IsConstant(NameId name) const;
        bool Lookup(NameId name, Value& value) const;

        // --- Aides ---
        [[nodiscard]] bool Step();
        bool Fail(NodeId node, const char* message);
        bool Fail(const char* message);
        [[nodiscard]] bool ToText(Value value, Value& text);
        [[nodiscard]] bool MakeText(aura::kernel::lib::StringView text, Value& value);
        void SetError(std::uint16_t line, const char* message);

        NamePool m_names{};
        NodeArena m_nodes{};
        ValueArena m_values{};
        Lexer m_lexer;
        ShellHost* m_host = nullptr;

        FunctionDefinition m_functions[MAX_FUNCTIONS]{};
        std::uint16_t m_function_count = 0;
        ClassDefinition m_classes[MAX_CLASSES]{};
        std::uint16_t m_class_count = 0;

        Binding m_globals[MAX_GLOBALS]{};
        std::uint8_t m_global_count = 0;
        Frame m_frames[MAX_FRAMES]{};
        std::uint8_t m_frame_count = 0;

        aura::kernel::lib::String* m_output = nullptr;
        aura::kernel::lib::Text* m_error = nullptr;
        aura::kernel::lib::String m_warnings{};
        Value m_last_result{};
        Value m_answer{};
        std::uint32_t m_steps = 0;

        Value m_pipeline{};
        bool m_has_pipeline = false;
        NodeId m_pipeline_target = INVALID_NODE;
        NameId m_pipeline_name = INVALID_NAME;
        Value m_return_value{};

        bool m_failed = false;
        std::uint16_t m_failure_line = 0;
        /// Finalisation entre deux commandes : un destructeur en erreur ne
        /// fait pas echouer la commande suivante, il est signale.
        bool m_finalizing = false;

        aura::kernel::lib::Vector<ParsedSource> m_sources{};
        std::uint8_t m_script_depth = 0;

        ExecutionEngine m_engine = ExecutionEngine::Bytecode;
        aura::kernel::lib::Vector<Unit*> m_units{};
        Unit* m_pending_program = nullptr;  ///< unite du texte qui vient d'etre analyse
        Value* m_registers = nullptr;       ///< pile des registres des unites
        std::size_t m_register_top = 0;
        std::uint32_t m_compiled_runs = 0;
    };

} /* namespace aura::shell::lang */
