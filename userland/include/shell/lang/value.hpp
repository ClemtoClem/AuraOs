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

#include "lib/text.hpp"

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
        Pointer,
        // Nombres types (ajoutes en fin : les valeurs sont stockees dans
        // les fichiers .auc). `Int` reste l'entier par defaut, int64.
        Int8,
        Int16,
        Int32,
        Int128,
        Uint8,
        Uint16,
        Uint32,
        Uint64,
        Uint128,
        Float8,
        Float16,
        Float32,
        Float64,
        Float128,
    };

    /// Entier type (int8..int128, uint8..uint128 ; `Int` = int64).
    [[nodiscard]] constexpr bool IsIntegerKind(ValueKind kind) {
        return kind == ValueKind::Int || (kind >= ValueKind::Int8 && kind <= ValueKind::Uint128);
    }
    [[nodiscard]] constexpr bool IsFloatKind(ValueKind kind) {
        return kind >= ValueKind::Float8 && kind <= ValueKind::Float128;
    }
    [[nodiscard]] constexpr bool IsNumberKind(ValueKind kind) { return IsIntegerKind(kind) || IsFloatKind(kind); }
    [[nodiscard]] constexpr bool IsUnsignedKind(ValueKind kind) {
        return kind >= ValueKind::Uint8 && kind <= ValueKind::Uint128;
    }
    /// Largeur en bits d'un nombre (8 a 128).
    [[nodiscard]] constexpr std::uint32_t NumberBits(ValueKind kind) {
        switch (kind) {
        case ValueKind::Int8:
        case ValueKind::Uint8:
        case ValueKind::Float8: return 8;
        case ValueKind::Int16:
        case ValueKind::Uint16:
        case ValueKind::Float16: return 16;
        case ValueKind::Int32:
        case ValueKind::Uint32:
        case ValueKind::Float32: return 32;
        case ValueKind::Int128:
        case ValueKind::Uint128:
        case ValueKind::Float128: return 128;
        default: return 64;
        }
    }

    /**
     * @brief Nature d'un pointeur RAII.
     *
     * | Nature  | Possede | Effet a la destruction du proprietaire          |
     * | ------- | ------- | ----------------------------------------------- |
     * | `own`   | oui     | l'objet est detruit (destructeur `drop`)        |
     * | `share` | en part | le compte baisse ; detruit au dernier           |
     * | `weak`  | non     | expire : `lock` rend nil, l'acces echoue        |
     * | `ref`   | non     | emprunt : l'acces apres destruction echoue      |
     */
    enum class PointerKind : std::uint8_t { Own = 0, Share = 1, Weak = 2, Ref = 3 };

    /// Marques laissees dans une variable videe par `move` ou `drop` : la lire
    /// est une erreur, et le diagnostic dit pourquoi.
    inline constexpr std::uint16_t MARK_MOVED = 1;
    inline constexpr std::uint16_t MARK_DROPPED = 2;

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
        Run,
        Alive,
        Lock,
        Refs,
        Compile,
        Disasm,
        Engine,
        // Conversions explicites et verifiees vers un type numerique :
        // int8(x) ... float128(x). `int(x)` / `int64(x)` restent `Int`.
        CastInt8,
        CastInt16,
        CastInt32,
        CastInt128,
        CastUint8,
        CastUint16,
        CastUint32,
        CastUint64,
        CastUint128,
        CastFloat8,
        CastFloat16,
        CastFloat32,
        CastFloat64,
        CastFloat128,
    };

    /// Type cible d'une conversion `Cast*` (ou `Int`).
    [[nodiscard]] constexpr bool CastTarget(Builtin builtin, ValueKind& kind) {
        if (builtin == Builtin::Int) {
            kind = ValueKind::Int;
            return true;
        }
        if (builtin < Builtin::CastInt8 || builtin > Builtin::CastFloat128) return false;
        kind = static_cast<ValueKind>(static_cast<std::uint8_t>(ValueKind::Int8) +
                                      (static_cast<std::uint8_t>(builtin) - static_cast<std::uint8_t>(Builtin::CastInt8)));
        return true;
    }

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
        History,
    };

    const char* NamespaceName(NativeNamespace value);
    [[nodiscard]] bool ParseNamespace(aura::kernel::lib::StringView name, NativeNamespace& value);
    const char* KindName(ValueKind kind);

    using NameId = std::uint16_t;
    using TextId = std::uint16_t;
    using ListId = std::uint16_t;
    using ObjectId = std::uint16_t;
    inline constexpr NameId INVALID_NAME = 0xFFFF;

    /// Reserve de noms (variables, champs, methodes).
    class NamePool {
    public:
        static constexpr std::size_t MAX_NAMES = 1024;
        static constexpr std::size_t MAX_LENGTH = 32;

        NameId Intern(aura::kernel::lib::StringView name);
        [[nodiscard]] NameId Find(aura::kernel::lib::StringView name) const;
        [[nodiscard]] aura::kernel::lib::StringView At(NameId name) const;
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
        /// Charge utile : entier (64 bits de poids faible), motif d'un
        /// flottant ; `high` porte les 64 bits de poids fort des types 128 bits.
        std::int64_t number = 0;
        std::int64_t high = 0;

        [[nodiscard]] static constexpr Value Make(ValueKind kind, std::uint16_t index, std::uint16_t aux,
                                                  std::int64_t number) {
            Value value;
            value.kind = kind;
            value.index = index;
            value.aux = aux;
            value.number = number;
            return value;
        }

        [[nodiscard]] static constexpr Value Nil() { return Value{}; }
        [[nodiscard]] static constexpr Value Bool(bool value) {
            return Make(ValueKind::Bool, 0, 0, value ? 1 : 0);
        }
        [[nodiscard]] static constexpr Value Int(std::int64_t value) {
            return Make(ValueKind::Int, 0, 0, value);
        }
        [[nodiscard]] static constexpr Value Text(std::uint16_t index) {
            return Make(ValueKind::Text, index, 0, 0);
        }
        [[nodiscard]] static constexpr Value List(std::uint16_t index) {
            return Make(ValueKind::List, index, 0, 0);
        }
        [[nodiscard]] static constexpr Value Table(std::uint16_t index) {
            return Make(ValueKind::Table, index, 0, 0);
        }
        /**
         * `aux` d'une table issue d'un `@text enum` : la valeur (`ENUM_TEXT_ITEM`)
         * s'affiche par son nom et s'egale au texte de ce nom ; l'enum lui-meme
         * (`ENUM_TEXT_TYPE`) offre `from(nom)`.
         */
        static constexpr std::uint16_t ENUM_TEXT_ITEM = 1;
        static constexpr std::uint16_t ENUM_TEXT_TYPE = 2;
        [[nodiscard]] static constexpr Value Object(std::uint16_t index) {
            return Make(ValueKind::Object, index, 0, 0);
        }
        [[nodiscard]] static constexpr Value Function(std::uint16_t index) {
            return Make(ValueKind::Function, index, 0, 0);
        }
        [[nodiscard]] static constexpr Value Class(std::uint16_t index) {
            return Make(ValueKind::Class, index, 0, 0);
        }
        [[nodiscard]] static constexpr Value Namespace(NativeNamespace value) {
            return Make(ValueKind::Namespace, static_cast<std::uint16_t>(value), 0, 0);
        }
        [[nodiscard]] static constexpr Value NativeMethod(NativeNamespace value,
                                                           TextId name) {
            return Make(ValueKind::NativeMethod,
                         static_cast<std::uint16_t>(value), name, 0);
        }
        [[nodiscard]] static constexpr Value Builtin(Builtin value) {
            return Make(ValueKind::Builtin, static_cast<std::uint16_t>(value), 0, 0);
        }
        [[nodiscard]] static constexpr Value Super(std::uint16_t object,
                                                   std::uint16_t owner_class) {
            return Make(ValueKind::Super, object, owner_class, 0);
        }
        /**
         * Pointeur : `index` designe la cellule, `aux` sa generation (une
         * cellule liberee change de generation, ce qui rend pendants tous les
         * pointeurs qui la designaient), `number` la nature et le bit
         * `POINTER_TRANSFER` : la valeur porte une propriete en transit
         * (resultat de `own`, `share`, `move`, `lock`) que le prochain
         * emplacement qui la recoit adopte.
         */
        static constexpr std::int64_t POINTER_TRANSFER = 4;
        [[nodiscard]] static constexpr Value Pointer(std::uint16_t cell, std::uint16_t generation,
                                                     PointerKind kind, bool transfer) {
            return Make(ValueKind::Pointer, cell, generation,
                         static_cast<std::int64_t>(kind) | (transfer ? POINTER_TRANSFER : 0));
        }
        [[nodiscard]] static constexpr Value Mark(std::uint16_t mark, std::uint16_t line) {
            return Make(ValueKind::Nil, 0, mark, line);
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
        [[nodiscard]] constexpr bool IsPointer() const { return kind == ValueKind::Pointer; }
        [[nodiscard]] constexpr PointerKind Pointee() const {
            return static_cast<PointerKind>(number & 3);
        }
        [[nodiscard]] constexpr bool InTransfer() const {
            return kind == ValueKind::Pointer && (number & POINTER_TRANSFER) != 0;
        }
        /// Pointeur qui possede (own, share) : il ne peut pas etre range dans
        /// une liste ou une table, qui ne savent pas detruire ce qu'elles tiennent.
        [[nodiscard]] constexpr bool IsOwning() const {
            return kind == ValueKind::Pointer &&
                   (Pointee() == PointerKind::Own || Pointee() == PointerKind::Share);
        }
        /// Variable videe par `move` ou `drop`.
        [[nodiscard]] constexpr bool IsMark() const { return kind == ValueKind::Nil && aux != 0; }
    };
    static_assert(sizeof(Value) == 24, "Value : 24 octets, le code natif en depend");

    /// Contrainte d'un parametre de template (`T: comparable`).
    enum class Concept : std::uint8_t { None, Comparable, Numeric, Equatable, Container, Printable, Derived };

    /**
     * @brief Type declare d'un emplacement (variable, parametre, champ).
     *
     * Verifie a chaque affectation, quel que soit le code qui ecrit : le
     * typage graduel reste sain quand du code non type ecrit dans une
     * variable typee. `kind == ANY` : non type (ou parametre de template).
     */
    struct TypeTag {
        static constexpr std::uint8_t ANY = 0xFF;
        static constexpr std::uint16_t NO_CLASS = 0xFFFF;
        std::uint16_t klass = NO_CLASS;  ///< classe de l'objet, ou de la cible d'un pointeur
        std::uint8_t kind = ANY;         ///< ValueKind attendu
        std::uint8_t pointer = 0;        ///< 0, sinon PointerKind + 1
        std::uint8_t target = ANY;       ///< ValueKind de la cible d'un pointeur
        Concept constraint = Concept::None;
        [[nodiscard]] constexpr bool IsAny() const { return kind == ANY && constraint == Concept::None; }
    };
    static_assert(sizeof(TypeTag) == 6, "TypeTag : 6 octets (Binding de 32 octets)");

    struct Field {
        NameId name = INVALID_NAME;
        Value value{};
        TypeTag type{};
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
        /// Detruit (destructeur execute) : tout acces ulterieur est une erreur
        /// d'utilisation apres liberation, meme par un alias.
        bool destroyed = false;
    };

    /**
     * @brief Cellule d'un pointeur RAII.
     *
     * La cellule ne bouge jamais (pas de tassement) : un pointeur la designe
     * par son index et sa generation. Liberer une cellule incremente la
     * generation, si bien qu'un `ref` ou un `weak` survivant est reconnu comme
     * pendant au lieu de lire ce qui occupe la place ensuite.
     */
    struct PointerCell {
        Value target{};
        std::uint16_t generation = 1;
        /// Proprietaires : 1 pour `own`, le compte de `share`. Une valeur en
        /// transit compte deja pour un.
        std::uint16_t strong = 0;
        bool alive = false;
        bool shared = false;
        /// Destruction en cours (destructeur en execution) : evite qu'un
        /// destructeur qui relache son propre pointeur ne la relance.
        bool dying = false;
        bool reached = false;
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

        [[nodiscard]] bool MakeText(aura::kernel::lib::StringView text, Value& value);
        [[nodiscard]] bool MakeList(const Value* items, std::size_t count, Value& value);
        [[nodiscard]] bool MakeTable(const TableEntry* entries, std::size_t count,
                                     Value& value);
        [[nodiscard]] bool MakeObject(std::uint8_t class_index, Value& value);

        // --- Pointeurs RAII ---
        static constexpr std::size_t MAX_CELLS = 64;
        /// Nouvelle cellule (proprietaire en transit) : `own` ou `share`.
        [[nodiscard]] bool MakePointer(Value target, PointerKind kind, Value& pointer);
        /// Cellule vivante designee par `pointer`, ou nullptr (pendant, expire).
        [[nodiscard]] PointerCell* LiveCell(Value pointer);
        [[nodiscard]] const PointerCell* LiveCell(Value pointer) const;
        [[nodiscard]] PointerCell& CellAt(std::size_t index) { return m_cells[index]; }
        [[nodiscard]] const PointerCell& CellAt(std::size_t index) const { return m_cells[index]; }
        /// Libere la cellule : nouvelle generation, cible oubliee.
        void FreeCell(std::size_t index);
        [[nodiscard]] std::size_t LiveCellCount() const;

        [[nodiscard]] aura::kernel::lib::StringView Text(Value value) const;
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

        // --- Recuperation entre deux commandes ---
        //
        // L'arena est une allocation lineaire : sans recuperation, une session
        // interactive l'epuiserait apres quelques dizaines de commandes. Entre
        // deux commandes, l'interpreteur marque les racines (variables
        // globales, champs statiques, chaines litterales des fonctions
        // conservees), `Compact` propage le marquage dans les listes, tables
        // et objets atteints, tasse les survivants vers le bas et reecrit leurs
        // references internes. `Relocate` traduit ensuite chaque racine.

        void MarkBegin();
        void Mark(Value value);
        void MarkText(TextId text);
        /// Propage le marquage dans les conteneurs et les cellules atteints.
        void Propagate();
        /// Objet atteint par le dernier marquage.
        [[nodiscard]] bool ObjectMarked(std::size_t index) const {
            return index < m_object_count && m_object_live[index];
        }
        void Compact();
        [[nodiscard]] Value Relocate(Value value) const;
        [[nodiscard]] TextId RelocateText(TextId text) const;
        /// Visite chaque valeur rangee dans un conteneur vivant (modifiable).
        void ForEachStoredValue(void (*visit)(void* context, Value& value), void* context);

        [[nodiscard]] std::size_t TextCount() const { return m_text_count; }
        [[nodiscard]] std::size_t ListCount() const { return m_list_count; }
        [[nodiscard]] std::size_t TableCountTotal() const { return m_table_count; }
        [[nodiscard]] std::size_t ObjectCount() const { return m_object_count; }

    private:
        bool m_text_live[MAX_TEXT]{};
        bool m_list_live[MAX_LIST]{};
        bool m_table_live[MAX_TABLE]{};
        bool m_object_live[MAX_OBJECT]{};
        std::uint16_t m_text_map[MAX_TEXT]{};
        std::uint16_t m_list_map[MAX_LIST]{};
        std::uint16_t m_table_map[MAX_TABLE]{};
        std::uint16_t m_object_map[MAX_OBJECT]{};
        std::uint16_t m_mapped_texts = 0;
        std::uint16_t m_mapped_lists = 0;
        std::uint16_t m_mapped_tables = 0;
        std::uint16_t m_mapped_objects = 0;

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

        PointerCell m_cells[MAX_CELLS]{};

        void CompactMarked();
    };

    /// Convertit une valeur en texte lisible.
    [[nodiscard]] bool Describe(const ValueArena& arena, const NamePool& names,
                                Value value, aura::kernel::lib::BasicText<256>& output);

    /// Egalite structurelle sur les scalaires et les textes.
    [[nodiscard]] bool ValuesEqual(const ValueArena& arena, Value left, Value right);
    /// Nom d'une valeur de `@text enum` (`false` pour toute autre valeur).
    [[nodiscard]] bool EnumItemName(const ValueArena& arena, Value value, aura::kernel::lib::StringView& name);

    /// Verite logique : nil, faux, zero, texte vide et liste vide sont faux.
    [[nodiscard]] bool Truthy(const ValueArena& arena, Value value);

} /* namespace aura::shell::lang */
