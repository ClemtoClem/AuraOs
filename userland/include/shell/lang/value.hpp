#pragma once

/**
 * @file value.hpp
 * @brief Modele de valeurs du langage Aura Shell.
 *
 * ## Un langage de systeme, pas un langage de script generique
 * Les valeurs sont volontairement peu nombreuses : nil, booleen, entier signe
 * 64 bits, texte, liste, objet, fonction, classe et namespace natif. Pas de
 * flottants : le noyau ne sauvegarde pas l'etat SIMD lors d'une commutation, et
 * un shell de diagnostic n'a pas besoin de reels pour piloter des fichiers ou
 * des processus.
 *
 * ## Arena fixe
 * Un texte, une liste ou un objet vit dans un reservoir statique. L'echec est
 * rendu a l'appelant (`false`), jamais transforme en exception. Une commande
 * qui epuise l'arena le dit ; elle ne corrompt pas la session.
 *
 * ## Sous-typage volontairement absent
 * `Value` est une structure etiquetee, pas une hierarchie de classes. C'est le
 * choix d'un interpreteur embarque : pas de RTTI, pas d'allocation par valeur,
 * et un layout identique partout.
 */

#include <cstddef>
#include <cstdint>

#include "core/text.hpp"

namespace aura::shell::lang {

    enum class ValueKind : std::uint8_t {
        Nil,
        Bool,
        Int,
        Text,
        List,
        Table,
        Object,
        Function,
        Class,
        Namespace,
        NativeMethod,
        Builtin,
        Super,
    };

    /// Fonctions natives implementees par l'interpreteur lui-meme.
    enum class Builtin : std::uint8_t {
        Echo,
        Count,
        Length,
        Str,
        Int,
        Type,
        Range,
        Help,
        Assert,
        Keys,
        Values,
        Has,
        Join,
        Format,
    };

    /// Namespaces exposes au script.
    enum class NativeNamespace : std::uint8_t {
        None,
        System,
        Memory,
        File,
        Directory,
        Device,
        Driver,
        Disk,
        Task,
        User,
        Shell,
        Mouse,
        Date,
        Service,
        App,
        Display,
    };

    const char* NamespaceName(NativeNamespace value);
    [[nodiscard]] bool ParseNamespace(core::StringView name, NativeNamespace& value);
    const char* KindName(ValueKind kind);

    using NameId = std::uint16_t;
    using TextId = std::uint16_t;
    using ListId = std::uint16_t;
    using ObjectId = std::uint16_t;
    inline constexpr NameId INVALID_NAME = 0xFFFF;

    /// Reserve de noms (variables, champs, methodes).
    class NamePool {
    public:
        static constexpr std::size_t MAX_NAMES = 384;
        static constexpr std::size_t MAX_LENGTH = 32;

        NameId Intern(core::StringView name);
        [[nodiscard]] NameId Find(core::StringView name) const;
        [[nodiscard]] core::StringView At(NameId name) const;
        void Reset() { m_count = 0; }

    private:
        char m_names[MAX_NAMES][MAX_LENGTH + 1]{};
        NameId m_count = 0;
    };

    /// Texte interne a une valeur.
    struct TextNode {
        char data[192]{};
        std::uint16_t length = 0;
    };

    /// Valeur du langage. Taille fixe, copiable.
    struct Value {
        ValueKind kind = ValueKind::Nil;
        std::uint16_t index = 0;
        std::uint16_t aux = 0;
        std::int64_t number = 0;

        [[nodiscard]] static constexpr Value Nil() { return Value{}; }
        [[nodiscard]] static constexpr Value Bool(bool value) {
            return Value{ValueKind::Bool, 0, 0, value ? 1 : 0};
        }
        [[nodiscard]] static constexpr Value Int(std::int64_t value) {
            return Value{ValueKind::Int, 0, 0, value};
        }
        [[nodiscard]] static constexpr Value Text(std::uint16_t index) {
            return Value{ValueKind::Text, index, 0, 0};
        }
        [[nodiscard]] static constexpr Value List(std::uint16_t index) {
            return Value{ValueKind::List, index, 0, 0};
        }
        [[nodiscard]] static constexpr Value Table(std::uint16_t index) {
            return Value{ValueKind::Table, index, 0, 0};
        }
        [[nodiscard]] static constexpr Value Object(std::uint16_t index) {
            return Value{ValueKind::Object, index, 0, 0};
        }
        [[nodiscard]] static constexpr Value Function(std::uint16_t index) {
            return Value{ValueKind::Function, index, 0, 0};
        }
        [[nodiscard]] static constexpr Value Class(std::uint16_t index) {
            return Value{ValueKind::Class, index, 0, 0};
        }
        [[nodiscard]] static constexpr Value Namespace(NativeNamespace value) {
            return Value{ValueKind::Namespace, static_cast<std::uint16_t>(value), 0, 0};
        }
        [[nodiscard]] static constexpr Value NativeMethod(NativeNamespace value,
                                                           TextId name) {
            return Value{ValueKind::NativeMethod,
                         static_cast<std::uint16_t>(value), name, 0};
        }
        [[nodiscard]] static constexpr Value Builtin(Builtin value) {
            return Value{ValueKind::Builtin, static_cast<std::uint16_t>(value), 0, 0};
        }
        [[nodiscard]] static constexpr Value Super(std::uint16_t object,
                                                   std::uint16_t owner_class) {
            return Value{ValueKind::Super, object, owner_class, 0};
        }

        [[nodiscard]] constexpr bool IsNil() const { return kind == ValueKind::Nil; }
        [[nodiscard]] constexpr bool IsInt() const { return kind == ValueKind::Int; }
        [[nodiscard]] constexpr bool IsText() const { return kind == ValueKind::Text; }
        [[nodiscard]] constexpr bool IsList() const { return kind == ValueKind::List; }
        [[nodiscard]] constexpr bool IsTable() const { return kind == ValueKind::Table; }
        [[nodiscard]] constexpr bool IsObject() const {
            return kind == ValueKind::Object;
        }
        [[nodiscard]] constexpr bool IsSuper() const {
            return kind == ValueKind::Super;
        }
        [[nodiscard]] constexpr bool IsCallable() const {
            return kind == ValueKind::Function || kind == ValueKind::Class ||
                   kind == ValueKind::NativeMethod || kind == ValueKind::Builtin;
        }
        [[nodiscard]] constexpr NativeNamespace Native() const {
            return static_cast<NativeNamespace>(index);
        }
    };

    struct Field {
        NameId name = INVALID_NAME;
        Value value{};
    };

    /**
     * @brief Object instancie d'une classe utilisateur.
     *
     * Les champs sont stockes par nom, en tableau fixe. Une classe a au plus
     * douze champs, ce qui couvre tres largement les structures de pilotage
     * d'un shell systeme.
     */
    struct ObjectNode {
        static constexpr std::size_t MAX_FIELDS = 12;
        std::uint8_t class_index = 0;
        Field fields[MAX_FIELDS]{};
        std::uint8_t field_count = 0;
    };

    /// Entree d'une table associative.
    struct TableEntry {
        NameId key = INVALID_NAME;
        Value value{};
    };

    /**
     * @brief Table associative a cle textuelle.
     *
     * Les cles sont internees dans le NamePool, ce qui rend la recherche
     * lineaire mais sans allocation et sans comparaison de chaine repetee.
     */
    struct TableNode {
        static constexpr std::size_t MAX_ENTRIES = 16;
        TableEntry entries[MAX_ENTRIES]{};
        std::uint8_t count = 0;
    };

    /**
     * @brief Reservoir de textes, listes et objets.
     *
     * `MakeText` et `MakeList` rendent `false` quand le reservoir est plein.
     * Aucun pointeur n'est expose hors de l'arena : les valeurs ne contiennent
     * qu'un index, donc une copie de `Value` reste valide.
     */
    class ValueArena {
    public:
        static constexpr std::size_t MAX_TEXT = 768;
        static constexpr std::size_t MAX_LIST = 64;
        static constexpr std::size_t MAX_TABLE = 48;
        static constexpr std::size_t MAX_OBJECT = 48;
        static constexpr std::size_t LIST_CAPACITY = 24;
        static constexpr std::size_t TEXT_CAPACITY = 192;

        ValueArena();

        [[nodiscard]] bool MakeText(core::StringView text, Value& value);
        [[nodiscard]] bool MakeList(const Value* items, std::size_t count, Value& value);
        [[nodiscard]] bool MakeTable(const TableEntry* entries, std::size_t count,
                                     Value& value);
        [[nodiscard]] bool MakeObject(std::uint8_t class_index, Value& value);

        [[nodiscard]] core::StringView Text(Value value) const;
        [[nodiscard]] ObjectNode& MutableObject(Value value);
        [[nodiscard]] const ObjectNode& Object(Value value) const;
        [[nodiscard]] const TableNode& Table(Value value) const;

        [[nodiscard]] bool Push(Value list, Value item);
        [[nodiscard]] bool Set(Value list, std::size_t index, Value item);
        [[nodiscard]] Value At(Value list, std::size_t index) const;
        [[nodiscard]] std::size_t Count(Value list) const;

        [[nodiscard]] bool TableGet(Value table, NameId key, Value& value) const;
        [[nodiscard]] bool TableSet(Value table, NameId key, Value value);
        [[nodiscard]] std::size_t TableCount(Value table) const;
        [[nodiscard]] TableEntry TableAt(Value table, std::size_t index) const;

        void Reset();

    private:
        TextNode m_texts[MAX_TEXT]{};
        std::uint16_t m_text_count = 0;

        struct ListStorage {
            Value items[LIST_CAPACITY]{};
            std::uint8_t count = 0;
            bool used = false;
        };
        ListStorage m_lists[MAX_LIST]{};
        std::uint16_t m_list_count = 0;

        TableNode m_tables[MAX_TABLE]{};
        std::uint16_t m_table_count = 0;

        ObjectNode m_objects[MAX_OBJECT]{};
        std::uint16_t m_object_count = 0;
    };

    /// Convertit une valeur en texte lisible.
    [[nodiscard]] bool Describe(const ValueArena& arena, const NamePool& names,
                                Value value, core::BasicText<256>& output);

    /// Egalite structurelle sur les scalaires et les textes.
    [[nodiscard]] bool ValuesEqual(const ValueArena& arena, Value left, Value right);

    /// Verite logique : nil, faux, zero, texte vide et liste vide sont faux.
    [[nodiscard]] bool Truthy(const ValueArena& arena, Value value);

} /* namespace aura::shell::lang */
