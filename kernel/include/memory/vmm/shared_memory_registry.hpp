#pragma once

/**
 * @brief Table de noms des objets de mémoire partagée.
 *
 * `SharedMemory` possède les trames, mais un espace d'adressage ou un service
 * doit pouvoir retrouver l'objet par un nom stable — le `shm_open` d'un
 * système POSIX. Ce registre fournit cette table, sans allocation et sans
 * propriété : il ne détruit jamais l'objet qu'il désigne.
 *
 * ## Propriété
 * L'objet doit survivre à son inscription et à toutes ses projections. Le
 * retrait du registre ne le détruit pas ; c'est au créateur de rendre son
 * `Box` quand plus personne ne l'utilise.
 *
 * ## Pourquoi une capacité fixe
 * Un noyau déterministe préfère refuser franchement une inscription au-delà de
 * sa table que faire croître une allocation au rythme des services. La valeur
 * couvre largement les surfaces, tampons audio et files d'un système personnel.
 */

#include <cstddef>

#include "lib/option.hpp"
#include "lib/string.hpp"
#include "memory/core/memory_error.hpp"
#include "memory/sync/spinlock.hpp"

namespace aura::kernel::memory {

    class SharedMemory;

    class SharedMemoryRegistry {
    public:
        static constexpr std::size_t CAPACITY = 32;
        static constexpr std::size_t NAME_CAPACITY = 31;

        constexpr SharedMemoryRegistry() = default;

        SharedMemoryRegistry(const SharedMemoryRegistry&)            = delete;
        SharedMemoryRegistry& operator=(const SharedMemoryRegistry&) = delete;

        /**
         * @brief Inscrit un objet sous un nom.
         *
         * @returns `InvalidArgument` si le nom est vide ou trop long,
         *          `AlreadyMapped` si le nom est déjà pris, `NoSpace` si la
         *          table est pleine.
         */
        [[nodiscard]] MemoryStatus Register(lib::StringView name,
                                            SharedMemory& memory);

        [[nodiscard]] lib::Option<SharedMemory*> Find(lib::StringView name);
        [[nodiscard]] lib::Option<const SharedMemory*> Find(lib::StringView name) const;

        /// Retire un nom. Ne détruit jamais l'objet.
        bool Remove(lib::StringView name);

        [[nodiscard]] std::size_t Count() const;

        /// Nom de l'entrée `index`, dans l'ordre d'inscription.
        [[nodiscard]] lib::Option<lib::StringView> NameAt(std::size_t index) const;

    private:
        struct Entry {
            char          name[NAME_CAPACITY + 1]{};
            SharedMemory* memory = nullptr;
        };

        [[nodiscard]] SharedMemory* FindLocked(lib::StringView name) const;

        Entry       m_entries[CAPACITY]{};
        std::size_t m_count = 0;
        mutable IrqSpinlock m_lock;
    };

    /// Registre du noyau. Utilisable avant le tas.
    [[nodiscard]] SharedMemoryRegistry& SharedMemoryNames();

} // namespace aura::kernel::memory
