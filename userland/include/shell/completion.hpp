#pragma once

/**
 * @file completion.hpp
 * @brief Completion automatique d'une saisie Aura Shell (touche Tab).
 *
 * Le contexte decide des candidats :
 *
 * | Avant le curseur        | Candidats                                         |
 * | ----------------------- | ------------------------------------------------- |
 * | `fi`                    | mots-cles, fonctions integrees, namespaces, noms  |
 * |                         | definis dans la session                           |
 * | `file.re`               | methodes du namespace `file`                      |
 * | `"abc".up`, `liste.pu`  | methodes des textes, listes et tables             |
 * | `run("/etc/au`          | entrees du repertoire `/etc` commencant par `au`  |
 *
 * Le module ne lit ni le systeme de fichiers ni la session lui-meme : les
 * sources sont des fonctions fournies par l'appelant, ce qui le rend testable
 * sans service de shell.
 */

#include <cstddef>
#include <cstdint>

#include "lib/string.hpp"
#include "lib/text.hpp"
#include "lib/vector.hpp"

namespace aura::shell {

    struct CompletionCandidate {
        aura::kernel::lib::String replacement;  ///< texte insere : `read(`, `/etc/`
        aura::kernel::lib::String label;        ///< texte affiche dans la liste : `read`
    };

    struct Completion {
        std::size_t start = 0;  ///< debut du mot remplace (octets)
        std::size_t end = 0;    ///< fin du mot remplace (le curseur)
        aura::kernel::lib::Vector<CompletionCandidate> candidates{};
        /// Plus long prefixe commun des remplacements.
        aura::kernel::lib::String common{};
        /// Aucun mot sous le curseur : Tab indente au lieu de completer.
        bool indent = false;
    };

    /// Sources externes de la completion.
    struct CompletionSources {
        /**
         * Noms de la session : appelle `add(add_context, nom, genre)` pour
         * chacun. Genre : 0 variable, 1 fonction, 2 classe.
         */
        void (*symbols)(void* context,
                        void (*add)(void* add_context, aura::kernel::lib::StringView name, int kind),
                        void* add_context) = nullptr;
        /**
         * Entree `index` du repertoire absolu `directory`.
         * @returns `false` apres la derniere entree.
         */
        bool (*list_directory)(void* context, aura::kernel::lib::StringView directory, std::size_t index,
                               aura::kernel::lib::String& name, bool& is_directory) = nullptr;
        /// Repertoire courant (chemins relatifs), `/` si vide.
        aura::kernel::lib::StringView working_directory{};
        void* context = nullptr;
    };

    /// Plafond de candidats retenus (la liste affichee reste lisible).
    inline constexpr std::size_t MAX_COMPLETIONS = 200;

    void Complete(aura::kernel::lib::StringView input, std::size_t cursor, const CompletionSources& sources,
                  Completion& result);

} /* namespace aura::shell */
