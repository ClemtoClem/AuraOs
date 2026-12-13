#pragma once

/**
 * @file sema.hpp
 * @brief Analyse statique d'Aura Shell : types, templates et diagnostics.
 *
 * ## Role
 * Avant toute execution, chaque texte analyse passe par `Sema` :
 * - **inference de types** : chaque expression recoit un type statique,
 *   deduit des litteraux, des annotations, des signatures et des retours ;
 * - **templates** : un appel a une fonction template (ou a une fonction dont
 *   des parametres ne sont pas annotes, comme `auto` en C++20 ou `anytype`
 *   en Zig) deduit ses parametres de type et analyse le corps pour ce jeu de
 *   types : une instance par combinaison, comme la monomorphisation de C++.
 *   Les concepts (`T: comparable`) sont verifies a l'instanciation ;
 * - **diagnostics** inspires de Zig et des profils de surete C++ :
 *   lecture avant initialisation, variable ou parametre inutilise, `var`
 *   jamais modifiee, code inaccessible, boucle sans sortie, division par
 *   zero et depassement constants, utilisation apres `move` ou `drop`,
 *   double liberation, emprunt qui survit a son proprietaire, pointeur
 *   possedant range dans un conteneur, emprunt d'une valeur temporaire...
 *
 * ## Severite
 * Mode interactif (commande du terminal) : les erreurs certaines bloquent,
 * le reste est un avertissement. Mode strict (`compile()`, fichiers .auc) :
 * tout diagnostic bloque, et chaque variable doit avoir un type connu.
 *
 * ## Sortie pour le compilateur
 * Le type de chaque noeud est conserve par instance (fonction + types des
 * parametres) : le compilateur genere une unite par instance et choisit les
 * operations typees (`AddInt`...) la ou les types sont prouves.
 */

#include <cstddef>
#include <cstdint>

#include "lib/text.hpp"
#include "lib/vector.hpp"
#include "shell/lang/ast.hpp"
#include "shell/lang/lexer.hpp"
#include "shell/lang/value.hpp"

namespace aura::shell::lang {

    class Interpreter;

    /// Nature statique d'une expression.
    enum class SKind : std::uint8_t {
        Unknown,    ///< valeur dynamique (native, table...) : type inconnu
        Dependent,  ///< depend d'un parametre de template non encore deduit
        Nil,
        Bool,
        Int8,   Int16,   Int32,   Int64,   Int128,
        Uint8,  Uint16,  Uint32,  Uint64,  Uint128,
        Float8, Float16, Float32, Float64, Float128,
        Text,
        List,
        Table,
        Fn,
        Object,
        Class,
        Pointer,
        Enum,       ///< l'enum lui-meme (`Color`)
        EnumItem,   ///< une de ses valeurs (`Color.Red`)
        Namespace,
        Builtin,
        Super,
        Void,       ///< pas de valeur (instruction)
    };

    struct SType {
        static constexpr std::uint16_t NONE = 0xFFFF;
        SKind kind = SKind::Unknown;
        std::uint8_t pointer = 0;     ///< Pointer : PointerKind + 1
        SKind elem = SKind::Unknown;  ///< List : elements ; Pointer : cible
        std::uint8_t reserved = 0;
        std::uint16_t klass = NONE;   ///< Object, Class, cible Object : classe (voir Sema::ClassRef)
        std::uint16_t ref = NONE;     ///< Fn : fonction ; Builtin : builtin ; Enum : enum ; Object : arguments de template

        [[nodiscard]] static constexpr SType Of(SKind kind) {
            SType type;
            type.kind = kind;
            return type;
        }
        [[nodiscard]] constexpr bool Known() const { return kind != SKind::Unknown && kind != SKind::Dependent; }
        [[nodiscard]] constexpr bool IsOwning() const {
            return kind == SKind::Pointer && (pointer == 1 || pointer == 2);
        }
        [[nodiscard]] constexpr bool IsBorrow() const {
            return kind == SKind::Pointer && (pointer == 3 || pointer == 4);
        }
    };
    static_assert(sizeof(SType) == 8, "SType : 8 octets");

    [[nodiscard]] bool SameType(const SType& left, const SType& right);

    enum class SemaMode : std::uint8_t { Interactive, Strict };

    struct Diagnostic {
        std::uint16_t line = 0;
        bool error = false;
        aura::kernel::lib::BasicText<160> message{};
    };

    /**
     * @brief Instance analysee d'une fonction (ou du programme, `function ==
     *        INVALID_NODE`) : types de ses noeuds, pour le compilateur.
     */
    struct SemaInstance {
        NodeId function = INVALID_NODE;      ///< FunctionDecl ou Lambda
        NodeId first = 0;                    ///< premier noeud de la plage typee
        NodeId end = 0;                      ///< fin (exclue)
        SType arguments[8]{};                ///< types des parametres
        std::uint8_t argument_count = 0;
        SType result{};                      ///< type de retour deduit
        SType bindings[8]{};                 ///< parametres de template deduits (4 premiers : fonction, 4 suivants : classe)
        bool generic = false;                ///< instance generique (parametres non deduits)
        bool analyzing = false;              ///< en cours (recursion)
        aura::kernel::lib::Vector<SType> types{};
    };

    class Sema {
    public:
        static constexpr std::size_t MAX_DIAGNOSTICS = 24;
        static constexpr std::size_t MAX_INSTANCES = 48;
        static constexpr std::size_t MAX_VARS = 64;
        static constexpr std::size_t MAX_TYPE_ARGS = 64;
        /// Bit de `SType::klass` : classe declaree par le texte analyse.
        static constexpr std::uint16_t LOCAL_CLASS = 0x8000;

        Sema(Interpreter& vm, SemaMode mode);
        Sema(const Sema&) = delete;
        Sema& operator=(const Sema&) = delete;

        /**
         * @brief Analyse un programme dont les noeuds occupent [first, end).
         * @returns `false` si un diagnostic bloquant a ete emis.
         */
        bool Analyze(NodeId program, NodeId first, NodeId end);

        [[nodiscard]] std::size_t DiagnosticCount() const { return m_diagnostic_count; }
        [[nodiscard]] const Diagnostic& DiagnosticAt(std::size_t index) const { return m_diagnostics[index]; }
        [[nodiscard]] bool HasErrors() const { return m_errors != 0; }
        /// Toutes les variables ont un type connu (exige pour compiler).
        [[nodiscard]] bool Typable() const { return m_typable; }

        [[nodiscard]] std::size_t InstanceCount() const { return m_instance_count; }
        [[nodiscard]] const SemaInstance& InstanceAt(std::size_t index) const { return *m_instances[index]; }
        /// Instance de `function` pour ces types (INVALID si inconnue).
        [[nodiscard]] std::size_t FindInstance(NodeId function, const SType* arguments, std::size_t count) const;
        /// Instance appelee par le noeud Call/NewClass `call` dans l'instance
        /// `caller` (resolution faite pendant l'analyse).
        [[nodiscard]] std::size_t CallTarget(std::size_t caller, NodeId call) const;
        [[nodiscard]] SType TypeOf(std::size_t instance, NodeId node) const;
        [[nodiscard]] NodeId ProgramNode() const { return m_program; }

        ~Sema();

    private:
        enum class Init : std::uint8_t { Assigned, Maybe, Unassigned };
        enum class Life : std::uint8_t { Live, Moved, MaybeMoved, Dropped, MaybeDropped };
        enum class Storage : std::uint8_t { Local, Param, Global };

        struct Var {
            NameId name = INVALID_NAME;
            SType type{};
            Storage storage = Storage::Local;
            bool annotated = false;
            bool is_var = false;
            bool is_const = false;
            std::uint16_t line = 0;
            std::uint16_t reads = 0;
            std::uint16_t writes = 0;
            Init init = Init::Assigned;
            Life life = Life::Live;
            std::uint16_t life_line = 0;
            std::uint8_t borrow_of = 0xFF;  ///< emprunt d'une locale possedante
        };

        struct State {
            Init init[MAX_VARS]{};
            Life life[MAX_VARS]{};
            std::uint16_t life_line[MAX_VARS]{};
            std::uint8_t count = 0;
            bool reachable = true;
        };

        struct Scope {
            Var vars[MAX_VARS]{};
            std::uint8_t count = 0;
            std::size_t instance = 0;
            NodeId function = INVALID_NODE;   ///< INVALID : programme
            NodeId type_params = INVALID_NODE;
            NodeId class_type_params = INVALID_NODE;
            SType type_bindings[8]{};         ///< valeurs des parametres de template
            NodeId self_class = INVALID_NODE; ///< ClassDecl de la methode, ou INVALID
            std::uint16_t self_runtime = 0xFFFF;
            SType declared_return{};
            bool has_declared_return = false;
            SType inferred_return{};
            bool returned = false;
            bool return_conflict = false;
            std::uint8_t loop_depth = 0;
            bool namespace_body = false;
        };

        struct LoopInfo {
            LoopInfo* parent = nullptr;
            bool exits = false;      ///< break ou return dans le corps
            bool calls = false;      ///< appel (une fonction peut ecrire une locale)
            NameId assigned[16]{};
            std::uint8_t assigned_count = 0;
            bool assigns_overflow = false;
            bool has_break = false;
            State breaks{};          ///< etats fusionnes aux break
        };

        // --- Parcours ---
        void Statements(NodeId first);
        void Statement(NodeId node);
        SType Expression(NodeId node);
        SType ExpressionInner(NodeId node);
        SType Call(NodeId node);
        SType Member(NodeId node, bool for_call);
        SType Binary(NodeId node);
        SType Assignment(NodeId node);
        void Let(NodeId node);
        void Loop(NodeId node);
        void Drop(NodeId node);
        SType Move(NodeId node);
        void Return(NodeId node);
        void ClassDeclaration(NodeId node);
        SType NewObject(NodeId node);
        SType StaticMember(SType klass, NameId name, bool& found);
        /// Locale possedante empruntee par l'expression (`ref p`, copie de p).
        std::uint8_t BorrowSource(NodeId value);
        Scope* FunctionScope();
        SType Adopt(NodeId value, SType type) const;
        void Switch(NodeId node);
        void ForIn(NodeId node);
        /// Resultat d'une operation arithmetique (regles de number.hpp).
        SType Arithmetic(NodeId node, TokenType op, SType left, SType right);
        /// Valeur rangee dans une liste ou une table : jamais un proprietaire.
        void CheckContained(NodeId node, SType type);
        /// `Couleur.Rouge == "Rouge"` exige `@text`.
        void CheckEnumText(NodeId node, SType left, SType right);
        void WeakAccess(NodeId node, SType object);
        void AnalyzeRemaining();

        // --- Fonctions et instances ---
        std::size_t Instantiate(NodeId function, const SType* arguments, std::size_t count, NodeId call,
                                SType self_type, NodeId self_class);
        void AnalyzeInstance(std::size_t index, SType self_type, NodeId self_class);
        SType CallFunctionNode(NodeId function, NodeId call, const SType* arguments, std::size_t count,
                               SType self_type, NodeId self_class);
        SType CallRuntimeFunction(std::uint16_t function, NodeId call, const SType* arguments,
                                  std::size_t count);
        bool DeduceTypeParam(Scope& scope, NodeId type_node, SType actual, NodeId call);
        [[nodiscard]] bool SatisfiesConcept(NameId constraint, SType type, Scope& scope);

        // --- Types ---
        SType TypeFromAnnotation(NodeId type, bool report);
        [[nodiscard]] bool Assignable(SType target, SType value) const;
        void DescribeType(SType type, aura::kernel::lib::BasicText<64>& text) const;
        SType Merge(SType left, SType right, bool& conflict) const;
        SType FieldType(SType object, NameId field, bool& found);
        NodeId FindMethodNode(SType object, NameId method, NodeId& owner_class);
        NodeId LocalClass(std::uint16_t klass) const;
        bool FindLocalClass(NameId name, std::uint16_t& klass) const;
        SType BuiltinResult(std::uint8_t builtin, const SType* arguments, std::size_t count);
        SType MethodResult(SType object, NameId method, const SType* arguments, std::size_t count);

        // --- Variables ---
        Var* FindVar(NameId name);
        Var* Declare(NameId name, SType type, NodeId node, Storage storage);
        SType ReadName(NameId name, NodeId node);
        void WriteName(NameId name, SType type, NodeId node, bool is_let);
        [[nodiscard]] std::uint8_t VarIndex(const Var* var) const;
        void SaveState(State& state) const;
        void RestoreState(const State& state);
        void MergeState(State& into, const State& other) const;
        void CheckUnused(Scope& scope);
        SType LookupGlobal(NameId name, bool& found);

        // --- Diagnostics ---
        void Report(NodeId node, bool error, const char* message);
        /// Erreur en mode strict, avertissement en interactif.
        void Strict(NodeId node, const char* message);
        void ReportName(NodeId node, bool error, const char* before, NameId name, const char* after);
        void NotTypable(NodeId node, NameId name, const char* reason);
        /// Defaut de style (inutilise, inaccessible...) : seulement pour le
        /// code du texte analyse, pas pour les templates d'un autre texte.
        void Lint(NodeId node, const char* message);
        bool MarkLinted(NodeId function);
        void NoteAssigned(NameId name);
        void NoteCall();
        [[nodiscard]] std::uint16_t LineOf(NodeId node) const;

        // --- Constantes ---
        bool FoldInt(NodeId node, std::int64_t& value);

        void SetType(NodeId node, SType type);

        Interpreter& m_vm;
        SemaMode m_mode;
        NodeId m_program = INVALID_NODE;
        NodeId m_first = 0;
        NodeId m_end = 0;

        Diagnostic m_diagnostics[MAX_DIAGNOSTICS]{};
        std::size_t m_diagnostic_count = 0;
        std::size_t m_errors = 0;
        bool m_typable = true;

        SemaInstance* m_instances[MAX_INSTANCES]{};
        std::size_t m_instance_count = 0;
        /// Cible des appels : (instance appelante, noeud) -> instance appelee.
        struct CallLink {
            std::uint16_t caller;
            NodeId call;
            std::uint16_t callee;
        };
        aura::kernel::lib::Vector<CallLink> m_links{};

        /// Classes declarees par le texte (ClassDecl), dans l'ordre.
        NodeId m_classes[16]{};
        std::uint8_t m_class_count = 0;
        /// Arguments de template des types objets (`Box<int>`).
        struct TypeArgs {
            SType types[4]{};
            std::uint8_t count = 0;
        };
        TypeArgs m_type_args[MAX_TYPE_ARGS]{};
        std::uint16_t m_type_arg_count = 0;

        Scope* m_scopes[8]{};
        std::uint8_t m_depth = 0;
        Scope* m_scope = nullptr;
        LoopInfo* m_loop = nullptr;
        std::uint16_t m_nesting = 0;
        bool m_scope_reachable = true;
        /// Corps de namespace : ses liaisons sont exportees, jamais inutilisees.
        bool m_namespace_body = false;
        /// Operande d'un `== nil` : lecture sans exigence d'initialisation.
        bool m_nil_test = false;
        bool m_lint = true;
        Scope m_pending_bindings{};
        NodeId m_linted[32]{};
        std::uint8_t m_linted_count = 0;
        /// Contexte de tube (`a | f()`) : type du flux et appel qui le recoit.
        SType m_pipe_type{};
        NodeId m_pipe_target = INVALID_NODE;
    };

} /* namespace aura::shell::lang */
