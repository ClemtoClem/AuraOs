#pragma once

/**
 * @file shell_state.hpp
 * @brief Etat du shell partage entre le service de shell et les terminaux.
 *
 * ## Historique des commandes
 * Une seule liste, comme le presse-papiers : le terminal y ajoute chaque
 * commande validee et la relit pour les fleches Haut/Bas ; les commandes
 * `history.*` du service de shell la consultent, la filtrent, l'exportent ou
 * la vident. Les deux cotes voient donc toujours la meme chose, sans
 * protocole de synchronisation. Un verrou tournant protege les acces : le
 * service de shell et le terminal sont deux processus qui peuvent s'executer
 * sur deux coeurs.
 *
 * ## Noms de la session
 * Apres chaque commande, le service de shell publie les variables, fonctions
 * et classes definies. Le terminal s'en sert pour la completion, comme
 * l'interpreteur interactif de Python complete les noms globaux.
 *
 * Aucun destructeur ni initialisation dynamique : l'objet partage est
 * `constinit` (le noyau n'execute pas `.init_array`). Le stockage de
 * l'historique est alloue au premier ajout.
 */

#include <cstddef>
#include <cstdint>

#include "lib/string.hpp"
#include "lib/text.hpp"
#include "memory/sync/spinlock.hpp"

namespace aura::runtime {

    class CommandHistory {
    public:
        static constexpr std::size_t CAPACITY = 500;
        /// Une commande plus longue est gardee tronquee.
        static constexpr std::size_t MAX_ENTRY = 4096;

        constexpr CommandHistory() = default;

        static CommandHistory& Shared();

        /// Ajoute une commande. Vide, ou identique a la precedente : ignoree.
        void Add(aura::kernel::lib::StringView line);
        [[nodiscard]] std::size_t Count() const;
        /// Copie l'entree `index` (0 = la plus ancienne).
        [[nodiscard]] bool At(std::size_t index, aura::kernel::lib::String& line) const;
        [[nodiscard]] bool Remove(std::size_t index);
        void Clear();
        /// Change a chaque modification : le terminal remet alors son
        /// curseur d'historique a la fin.
        [[nodiscard]] std::uint32_t Generation() const;

    private:
        [[nodiscard]] bool EnsureStorage();
        [[nodiscard]] aura::kernel::lib::String& Slot(std::size_t index) const;

        mutable aura::kernel::memory::Spinlock m_lock{};
        aura::kernel::lib::String* m_entries = nullptr;
        std::size_t m_head = 0;
        std::size_t m_count = 0;
        std::uint32_t m_generation = 0;
    };

    enum class SymbolKind : std::uint8_t { Variable, Function, Class };

    class ShellSymbols {
    public:
        static constexpr std::size_t CAPACITY = 256;
        static constexpr std::size_t NAME_LENGTH = 32;

        constexpr ShellSymbols() = default;

        static ShellSymbols& Shared();

        /// Remplace la liste publiee (appele par le service de shell).
        void Begin();
        void Add(aura::kernel::lib::StringView name, SymbolKind kind);
        void Commit();

        /**
         * @brief Parcourt les noms publies.
         * @param visit Appelee pour chaque nom, sous le verrou : elle doit
         *              copier ce qu'elle garde et ne rien bloquer.
         */
        void ForEach(void (*visit)(void* context, aura::kernel::lib::StringView name, SymbolKind kind),
                     void* context) const;
        [[nodiscard]] std::size_t Count() const;

        /// Repertoire courant de la session (completion des chemins relatifs).
        void SetWorkingDirectory(aura::kernel::lib::StringView path);
        void WorkingDirectory(aura::kernel::lib::BasicText<256>& path) const;

    private:
        struct Entry {
            char name[NAME_LENGTH + 1]{};
            SymbolKind kind = SymbolKind::Variable;
        };

        mutable aura::kernel::memory::Spinlock m_lock{};
        Entry m_published[CAPACITY]{};
        std::size_t m_published_count = 0;
        Entry m_pending[CAPACITY]{};
        std::size_t m_pending_count = 0;
        char m_cwd[256]{'/'};
    };

} /* namespace aura::runtime */
