#pragma once

/**
 * @file ast.hpp
 * @brief Arbre syntaxique compact, alloue en arène.
 *
 * ## Pourquoi des index et non des pointeurs
 * Un noeud ne contient que des entiers : il est trivialement copiable,
 * serialisable plus tard, et l'arbre survit a la commande qui l'a cree. C'est
 * indispensable pour les classes : une classe declaree au demarrage garde son
 * corps en memoire alors que la ligne de saisie a ete reutilisee.
 *
 * ## Liens
 * Les listes (instructions, arguments, parametres, membres de classe) sont
 * chainees par le champ `next`. Un noeud n'appartient qu'a une seule liste ;
 * les corps de fonction ont donc leurs propres noeuds Instructions.
 */

#include <cstdint>

#include "shell/lang/value.hpp"

namespace aura::shell::lang {

    using NodeId = std::uint16_t;
    inline constexpr NodeId INVALID_NODE = 0xFFFF;

    enum class NodeKind : std::uint8_t {
        Invalid,
        NilLiteral,
        Answer,
        BoolLiteral,
        IntLiteral,
        TextLiteral,
        Variable,
        ListLiteral,
        TableLiteral,
        TableItem,
        Member,
        Index,
        Call,
        Unary,
        Binary,
        Assign,
        Let,
        Expression,
        Block,
        If,
        While,
        ForIn,
        DoWhile,
        Break,
        Continue,
        Switch,
        Case,
        Return,
        NamespaceDecl,
        EnumDecl,
        EnumItem,
        FunctionDecl,
        ClassDecl,
        Lambda,
        NewClass,
        Parameter,
        Argument,
        ListItem,
        // --- Pointeurs RAII ---
        PointerNew,   // own / share expr : a = valeur, c = PointerKind
        PointerWeak,  // weak p : a = pointeur
        PointerRef,   // ref p : a = pointeur
        Move,         // move cible : a = Variable ou Member
        Deref,        // *p : a = pointeur
        Drop,         // drop cible (instruction) : a = Variable ou Member
        // --- Types (typage graduel, docs/COMPILER.md) ---
        TypeRef,      // name = nom du type, a = 1er argument (TypeRef, chaine next),
                      // c = 0 ou PointerKind + 1 (own/share/weak/ref T)
        TypeParam,    // name = parametre de template, d = contrainte (NameId) ou INVALID_NAME
        FloatLiteral, // number = motif float64 ; a, b = noeuds IntLiteral portant les
                      // 64 bits bas et hauts du motif float128 (arrondi exact)
    };

    /*
     * Champs portant un type (INVALID_NODE : non annote) :
     * - Let / Parameter : b = TypeRef. Let : d = 1 pour `var`.
     * - FunctionDecl / Lambda : c = TypeRef du retour ; FunctionDecl : d = 1er TypeParam.
     * - ClassDecl : c = 1er TypeParam.
     * - NewClass : c = 1er TypeRef des arguments de template.
     * - IntLiteral au-dela d'int64 : count = 1, a = noeud IntLiteral des 64 bits hauts.
     */

    /**
     * Attributs de declaration (`@nom` ou `@nom(arguments)` devant la
     * declaration), ranges en masque dans `number` du noeud declare.
     * EnumDecl : ENUM_TEXT (`@text`) associe chaque valeur a son nom.
     */
    inline constexpr std::int64_t ENUM_TEXT = 1;

    /// NilLiteral.number : valeur implicite d'un `let x` sans initialiseur.
    inline constexpr std::int64_t UNINITIALIZED = 1;

    struct Node {
        NodeKind kind = NodeKind::Invalid;
        std::uint16_t line = 0;
        std::uint16_t a = INVALID_NODE;
        std::uint16_t b = INVALID_NODE;
        std::uint16_t c = INVALID_NODE;
        std::uint16_t d = INVALID_NODE;
        std::uint16_t name = INVALID_NAME;
        std::uint16_t text = 0;
        std::uint16_t count = 0;
        std::uint16_t next = INVALID_NODE;
        std::int64_t number = 0;
    };

    class NodeArena {
    public:
        static constexpr std::size_t CAPACITY = 4096;

        NodeId Allocate(NodeKind kind, std::uint16_t line);
        [[nodiscard]] Node& At(NodeId id);
        [[nodiscard]] const Node& At(NodeId id) const;
        [[nodiscard]] bool Valid(NodeId id) const { return id < m_count; }
        [[nodiscard]] std::size_t Count() const { return m_count; }
        [[nodiscard]] bool Full() const { return m_count >= CAPACITY; }
        void Reset() { m_count = 0; }
        /// Rend les noeuds alloues au-dela de `count`.
        void Rewind(std::size_t count) {
            if (count < m_count) m_count = static_cast<std::uint16_t>(count);
        }

    private:
        Node m_nodes[CAPACITY]{};
        std::uint16_t m_count = 0;
    };

} /* namespace aura::shell::lang */
