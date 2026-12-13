#pragma once

/**
 * @file types.hpp
 * @brief Noms des types et des concepts d'Aura Shell, partages par
 *        l'interpreteur (verification a l'execution) et l'analyse statique.
 */

#include <cstdint>

#include "lib/text.hpp"
#include "shell/lang/number.hpp"
#include "shell/lang/value.hpp"

namespace aura::shell::lang {

    /**
     * @brief Type predefini designe par `name` (bool, text, list, table, fn,
     *        nil, any, et les nombres : int8..int128, uint8..uint128,
     *        float8..float128, alias i8, u32, f64, int, uint, float).
     * @param tag_kind Recoit le ValueKind, ou TypeTag::ANY pour `any`.
     */
    [[nodiscard]] inline bool BuiltinTypeKind(aura::kernel::lib::StringView name, ValueKind& kind,
                                              std::uint8_t& tag_kind) {
        struct Entry {
            const char* name;
            ValueKind kind;
        };
        static constexpr Entry ENTRIES[] = {
            {"int", ValueKind::Int},     {"bool", ValueKind::Bool},   {"text", ValueKind::Text},
            {"list", ValueKind::List},   {"table", ValueKind::Table}, {"fn", ValueKind::Function},
            {"nil", ValueKind::Nil},
        };
        if (name == aura::kernel::lib::StringView{"any"}) {
            kind = ValueKind::Nil;
            tag_kind = TypeTag::ANY;
            return true;
        }
        for (const Entry& entry : ENTRIES) {
            if (name == aura::kernel::lib::StringView{entry.name}) {
                kind = entry.kind;
                tag_kind = static_cast<std::uint8_t>(entry.kind);
                return true;
            }
        }
        if (NumberKindFromName(name, kind)) {
            tag_kind = static_cast<std::uint8_t>(kind);
            return true;
        }
        return false;
    }

    [[nodiscard]] inline Concept ConceptFromName(aura::kernel::lib::StringView name) {
        if (name == aura::kernel::lib::StringView{"comparable"}) return Concept::Comparable;
        if (name == aura::kernel::lib::StringView{"numeric"}) return Concept::Numeric;
        if (name == aura::kernel::lib::StringView{"equatable"}) return Concept::Equatable;
        if (name == aura::kernel::lib::StringView{"container"}) return Concept::Container;
        if (name == aura::kernel::lib::StringView{"printable"}) return Concept::Printable;
        return Concept::None;
    }

    [[nodiscard]] inline const char* ConceptName(Concept concept_value) {
        switch (concept_value) {
        case Concept::Comparable: return "comparable";
        case Concept::Numeric: return "numeric";
        case Concept::Equatable: return "equatable";
        case Concept::Container: return "container";
        case Concept::Printable: return "printable";
        case Concept::Derived: return "classe";
        default: return "any";
        }
    }

    /// Nom d'un type de valeur tel qu'on l'ecrit dans une annotation.
    [[nodiscard]] inline const char* TypeKindName(ValueKind kind) {
        switch (kind) {
        case ValueKind::Nil: return "nil";
        case ValueKind::Bool: return "bool";
        case ValueKind::Int: return "int";
        case ValueKind::Text: return "text";
        case ValueKind::List: return "list";
        case ValueKind::Table: return "table";
        case ValueKind::Object: return "objet";
        case ValueKind::Function: return "fn";
        case ValueKind::Class: return "classe";
        case ValueKind::Pointer: return "pointeur";
        default: return IsNumberKind(kind) ? NumberKindName(kind) : "valeur native";
        }
    }

    [[nodiscard]] inline const char* PointerKindName(PointerKind kind) {
        switch (kind) {
        case PointerKind::Own: return "own";
        case PointerKind::Share: return "share";
        case PointerKind::Weak: return "weak";
        default: return "ref";
        }
    }

} /* namespace aura::shell::lang */
