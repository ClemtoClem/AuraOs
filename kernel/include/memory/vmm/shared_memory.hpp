#pragma once

/**
 * @brief Mémoire partagée par plusieurs espaces d'adressage.
 *
 * ## Ce que l'objet possède
 * Un tableau de trames physiques, et une référence sur chacune. Les trames
 * peuvent être projetées dans autant d'espaces que voulu : chaque projection
 * prend une référence supplémentaire, et le contenu reste le même tant qu'un
 * détenteur vit.
 *
 * ## Pourquoi un objet, et pas seulement `BackingKind::Shared`
 * Le VMM savait déjà décrire une zone partagée, mais personne ne possédait les
 * trames : une zone `Shared` se comportait comme une zone anonyme. Cet objet
 * fournit le propriétaire stable qui manquait — celui qui décide quand les
 * trames peuvent retourner au gestionnaire physique.
 *
 * ## Cycle de vie
 * @code
 * auto memoire = SharedMemory::Create(frames, 4);
 * espace.MapSharedAt(*memoire.Value(), plage, Attributes::KernelData);
 * // ... les espaces vivent, écrivent et lisent ...
 * espace.Destroy();          // rend une référence par page
 * memoire.Reset();           // rend la dernière référence, libère les trames
 * @endcode
 *
 * @warning L'objet doit survivre à toutes les projections. Le détruire avant
 *          de démonter une zone laisserait des traductions vers des trames
 *          recyclées — c'est la règle de propriété, pas un détail.
 */

#include <cstdint>

#include "lib/box.hpp"
#include "lib/option.hpp"
#include "memory/core/memory_error.hpp"
#include "memory/core/page.hpp"

namespace aura::kernel::memory {

    class MemoryArena;

    class SharedMemory {
    public:
        /**
         * @brief Alloue `pages` trames et en prend une référence sur chacune.
         *
         * @param arena Source des trames. Elle doit survivre à l'objet.
         *
         * @returns `OutOfMemory` si le tas ou l'arène est épuisée. En cas
         *          d'échec à mi-parcours, les trames déjà prises sont rendues
         *          par le destructeur.
         */
        [[nodiscard]] static MemoryResult<lib::Box<SharedMemory>> Create(
            MemoryArena& arena, std::uint64_t pages);

        /**
         * @brief Construit un objet sur un tableau de trames déjà alloué.
         *
         * Public pour `Box::TryMake` ; passer par `Create`.
         * @param capacity Nombre d'entrées du tableau `pages`.
         */
        SharedMemory(MemoryArena& arena, PhysicalPage* pages,
                     std::uint64_t capacity);

        ~SharedMemory();

        SharedMemory(const SharedMemory&)            = delete;
        SharedMemory& operator=(const SharedMemory&) = delete;

        [[nodiscard]] bool          IsValid() const { return m_pages != nullptr; }
        [[nodiscard]] std::uint64_t PageCount() const { return m_count; }
        [[nodiscard]] std::uint64_t Bytes() const { return m_count * Page::SIZE; }

        /// Trame de la page `index`. Exige `index < PageCount()`.
        [[nodiscard]] PhysicalPage FrameAt(std::uint64_t index) const;

        /**
         * @brief Trame contenant l'octet `offset`.
         * @returns `NONE` au-delà de la fin.
         */
        [[nodiscard]] lib::Option<PhysicalPage> PageAt(std::uint64_t offset) const;

        [[nodiscard]] MemoryArena& Arena() const { return *m_arena; }

    private:
        MemoryArena*  m_arena = nullptr;
        PhysicalPage* m_pages = nullptr;
        std::uint64_t m_count = 0;
        std::uint64_t m_capacity = 0;
    };

} // namespace aura::kernel::memory
