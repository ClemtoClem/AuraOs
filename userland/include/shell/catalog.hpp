#pragma once

/**
 * @file catalog.hpp
 * @brief Catalogue des commandes d'Aura Shell : noms, signatures, descriptions.
 *
 * Une seule table decrit tout ce que l'on peut taper : methodes des
 * namespaces natifs (`file.read`), fonctions integrees (`echo`), mots-cles du
 * langage (`for`) et methodes des valeurs (`texte.upper`). Elle sert a trois
 * consommateurs qui doivent rester d'accord :
 *
 * - l'aide (`help()`, navigateur interactif du terminal, texte hors terminal),
 *   y compris les guides du langage (`help("templates")`) ;
 * - la completion automatique du terminal ;
 * - la coloration syntaxique (un nom de namespace, une fonction integree).
 *
 * La table est constante et ne depend d'aucun etat : elle se lit depuis
 * n'importe quel processus du userland sans verrou.
 */

#include <cstddef>
#include <cstdint>

#include "lib/text.hpp"

namespace aura::shell {

    enum class CommandKind : std::uint8_t {
        Native,       ///< methode d'un namespace systeme : `file.read`
        Builtin,      ///< fonction integree : `echo`, `run`
        Keyword,      ///< construction du langage : `for`, `class`
        TextMethod,   ///< methode d'un texte : `"abc".upper()`
        ListMethod,   ///< methode d'une liste : `l.push(x)`
        TableMethod,  ///< methode d'une table : `t.keys()`
        Type,         ///< type ou concept d'annotation : `text`, `comparable`
        Guide,        ///< page de guide du langage : `types`, `templates`
    };

    /**
     * @brief Description d'une commande.
     *
     * `parameters` liste les parametres separes par `|`, chacun sous la forme
     * `nom: description` ; un `?` apres le nom le rend facultatif, `...` le
     * rend variadique. Exemple : `"chemin: fichier a lire|debut?: decalage"`.
     */
    struct CommandInfo {
        const char* name;         ///< nom complet : `file.read`, `echo`, `texte.upper`
        const char* signature;    ///< forme d'appel affichee
        const char* summary;      ///< une ligne
        const char* details;      ///< paragraphe, peut etre vide
        const char* parameters;   ///< voir ci-dessus, peut etre vide
        const char* example;      ///< ligne a taper, peut etre vide
        CommandKind kind;
        bool requires_auth;       ///< mot de passe demande (sudo)

        /// Partie apres le dernier point : `read` pour `file.read`.
        [[nodiscard]] aura::kernel::lib::StringView Member() const;
        /// Partie avant le point (`file`), vide pour une fonction ou un mot-cle.
        [[nodiscard]] aura::kernel::lib::StringView Group() const;
        [[nodiscard]] bool IsCallable() const { return kind != CommandKind::Keyword; }
        [[nodiscard]] bool HasParameters() const { return parameters != nullptr && parameters[0] != '\0'; }
    };

    /// Un parametre decode depuis `CommandInfo::parameters`.
    struct CommandParameter {
        aura::kernel::lib::StringView name;
        aura::kernel::lib::StringView description;
        bool optional = false;
    };

    [[nodiscard]] std::size_t CommandCount();
    [[nodiscard]] const CommandInfo& CommandAt(std::size_t index);
    /// Recherche exacte par nom complet ; `nullptr` si absent.
    [[nodiscard]] const CommandInfo* FindCommand(aura::kernel::lib::StringView name);

    /**
     * @brief Parametre suivant de `info`.
     * @param cursor Position de lecture, a initialiser a 0.
     * @returns `false` quand il n'y en a plus.
     */
    [[nodiscard]] bool NextParameter(const CommandInfo& info, std::size_t& cursor,
                                     CommandParameter& parameter);

    /// Nom d'un groupe pour l'affichage : `file` -> « Fichiers ».
    [[nodiscard]] aura::kernel::lib::StringView GroupTitle(const CommandInfo& info);

    /// Mot-cle du langage (`let`, `for`...), y compris les constantes.
    [[nodiscard]] bool IsKeyword(aura::kernel::lib::StringView word);
    /// Litteral du langage : `true`, `false`, `nil`.
    [[nodiscard]] bool IsLiteralKeyword(aura::kernel::lib::StringView word);
    /// Fonction integree (`echo`, `len`, `run`...).
    [[nodiscard]] bool IsBuiltinName(aura::kernel::lib::StringView word);
    /// Namespace natif (`file`, `system`, `history`...).
    [[nodiscard]] bool IsNamespaceName(aura::kernel::lib::StringView word);
    /// Type d'annotation predefini (`int8`, `text`, `any`, alias `u32`...).
    [[nodiscard]] bool IsTypeName(aura::kernel::lib::StringView word);
    /// Concept de template (`comparable`, `numeric`...).
    [[nodiscard]] bool IsConceptName(aura::kernel::lib::StringView word);
    /// Attribut de declaration sans `@` (`text`).
    [[nodiscard]] bool IsAttributeName(aura::kernel::lib::StringView word);

    /// Types puis concepts, dans l'ordre d'affichage (completion).
    [[nodiscard]] std::size_t TypeNameCount();
    [[nodiscard]] aura::kernel::lib::StringView TypeNameAt(std::size_t index);
    /// Attributs connus, sans `@`.
    [[nodiscard]] std::size_t AttributeCount();
    [[nodiscard]] aura::kernel::lib::StringView AttributeAt(std::size_t index);

    /**
     * @brief Recherche insensible a la casse : le nom d'abord, puis le resume.
     * @returns 0 si `query` est absent, 3 pour un nom qui commence par la
     *          requete, 2 pour un nom qui la contient, 1 pour le resume.
     */
    [[nodiscard]] int MatchCommand(const CommandInfo& info, aura::kernel::lib::StringView query);

    /**
     * @brief Sujet d'aide pour `help(mot)` ecrit sans guillemets.
     *
     * Vrai pour un mot-cle (`own`, `for`), un attribut (`@text`), un type,
     * un concept ou un guide : le shell les passe a `help` comme du texte au
     * lieu de les evaluer.
     */
    [[nodiscard]] bool IsHelpTopic(aura::kernel::lib::StringView word);

    /// Texte d'aide d'une commande (hors terminal, ou `help("file.read")`).
    void DescribeCommand(const CommandInfo& info, aura::kernel::lib::Text& output);
    /// Liste compacte de toutes les commandes, pour `help()` hors terminal.
    void DescribeCatalog(aura::kernel::lib::StringView query, aura::kernel::lib::Text& output);

} /* namespace aura::shell */
