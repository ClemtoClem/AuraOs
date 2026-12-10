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

#include "core/text.hpp"
#include "shell/lang/ast.hpp"
#include "shell/lang/lexer.hpp"
#include "shell/lang/value.hpp"

namespace aura::shell::lang {

    class ShellHost {
    public:
        virtual ~ShellHost() = default;

        /**
         * @brief Appelle une methode d'un namespace.
         * @returns `false` si la methode n'existe pas ; l'interpreteur ajoute
         *          alors un diagnostic.
         */
        virtual bool Call(NativeNamespace ns, core::StringView method,
                          const Value* arguments, std::size_t count,
                          ValueArena& arena, Value& result,
                          core::Text& error) = 0;
    };

    class Interpreter {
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

        Interpreter();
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
        [[nodiscard]] bool Execute(core::StringView source, core::Text& output,
                                   core::Text& error);

        /// Efface variables, fonctions, classes et valeurs allouees.
        void Reset();

        [[nodiscard]] ValueArena& Arena() { return m_values; }
        [[nodiscard]] const ValueArena& Arena() const { return m_values; }
        [[nodiscard]] NamePool& Names() { return m_names; }
        [[nodiscard]] NodeArena& Nodes() { return m_nodes; }
        [[nodiscard]] Value LastResult() const { return m_last_result; }
        [[nodiscard]] std::uint32_t StepsUsed() const { return m_steps; }

    private:
        struct FunctionDefinition {
            NameId name = INVALID_NAME;
            NodeId parameters = INVALID_NODE;
            NodeId body = INVALID_NODE;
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
            bool abstract = false;
            bool used = false;
        };

        struct Binding {
            NameId name = INVALID_NAME;
            Value value{};
            bool constant = false;
        };

        struct Frame {
            Binding bindings[MAX_BINDINGS]{};
            std::uint8_t count = 0;
        };

        enum class Flow : std::uint8_t { Normal, Return, Break, Continue };

        // --- Instructions ---
        bool ExecuteList(NodeId first, Flow& flow);
        bool ExecuteNode(NodeId node, Flow& flow);
        bool ExecuteBlock(NodeId first, Flow& flow);

        // --- Expressions ---
        bool Evaluate(NodeId node, Value& value);
        bool EvaluateCall(NodeId node, Value& value);
        bool EvaluateMember(NodeId node, Value& value);
        bool EvaluateBinary(NodeId node, Value& value);
        bool EvaluateUnary(NodeId node, Value& value);
        bool EvaluateAssignment(NodeId node, Value& value);
        bool EvaluateArguments(NodeId first, Value* arguments, std::size_t capacity,
                               std::size_t& count);
        bool EvaluateList(NodeId node, Value& value);
        bool EvaluateTable(NodeId node, Value& value);

        // --- Appels ---
        bool CallValue(Value callee, const Value* arguments, std::size_t count,
                       Value& result);
        bool CallFunction(std::uint16_t function, const Value* arguments,
                          std::size_t count, Value& result);
        bool CallClass(std::uint16_t class_index, const Value* arguments,
                       std::size_t count, Value& result);
        bool CallBuiltin(Builtin builtin, const Value* arguments, std::size_t count,
                         Value& result);
        bool CallNative(NativeNamespace ns, core::StringView method,
                        const Value* arguments, std::size_t count, Value& result);
        bool CallValueMethod(Value object, core::StringView method,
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
        bool CallSuperMethod(Value super, core::StringView method,
                             const Value* arguments, std::size_t count,
                             Value& result);
        [[nodiscard]] bool DerivesFrom(std::uint16_t class_index,
                                       std::uint16_t target) const;
        bool HasField(Value object, NameId name, std::size_t& index) const;

        // --- Definitions ---
        bool DefineFunction(NodeId node, std::uint16_t& index);
        bool DefineClass(NodeId node);

        // --- Environnement ---
        void PushFrame();
        void PopFrame();
        bool Bind(NameId name, Value value, bool constant = false);
        bool Assign(NameId name, Value value);
        [[nodiscard]] bool IsConstant(NameId name) const;
        bool Lookup(NameId name, Value& value) const;

        // --- Aides ---
        [[nodiscard]] bool Step();
        bool Fail(NodeId node, const char* message);
        bool Fail(const char* message);
        [[nodiscard]] bool ToText(Value value, Value& text);
        [[nodiscard]] bool MakeText(core::StringView text, Value& value);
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

        core::Text* m_output = nullptr;
        core::Text* m_error = nullptr;
        Value m_last_result{};
        std::uint32_t m_steps = 0;

        Value m_pipeline{};
        bool m_has_pipeline = false;
        NodeId m_pipeline_target = INVALID_NODE;
        NameId m_pipeline_name = INVALID_NAME;
        Value m_return_value{};

        bool m_failed = false;
        std::uint16_t m_failure_line = 0;
    };

} /* namespace aura::shell::lang */
