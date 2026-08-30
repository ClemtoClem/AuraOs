#pragma once

/**
 * @brief Allocateur slab : objets de taille fixe, decoupes dans des pages.
 *
 * ## Le principe
 *
 * Une page est decoupee en objets d'une seule taille, dont les libres sont
 * chaines entre eux *dans les objets eux-memes* — un bloc libre n'a pas de
 * contenu a preserver, autant y ranger le chainage. Allouer revient a depiler,
 * liberer a empiler : les deux en temps constant, sans recherche ni fusion.
 *
 * ## Trouver le slab depuis l'objet
 *
 * A la liberation, l'appelant ne fournit qu'un pointeur. Comme un slab occupe
 * exactement une page alignee, masquer les douze bits de poids faible du
 * pointeur donne l'en-tete. C'est toute la raison pour laquelle un slab ne fait
 * qu'une page : un slab multi-pages exigerait une table de correspondance.
 *
 * Le drapeau PageFlag::Slab, pose dans les metadonnees de la trame, permet de
 * distinguer une page de slab d'une grande allocation sans lire son contenu.
 *
 * ## Trois listes
 *
 * Les slabs vides, partiellement remplis et pleins sont chaines separement.
 * L'allocation sert d'abord depuis un partiel — c'est ce qui concentre les
 * objets vivants sur peu de pages et permet d'en rendre d'autres. Un slab
 * devenu vide est rendu a la source, sauf le dernier : le garder evite de
 * relacher puis reprendre une page a chaque oscillation autour d'un seuil.
 */

#include <cstddef>
#include <cstdint>

#include "kernel/memory.hpp"
#include "lib/contract.hpp"
#include "memory/core/memory_error.hpp"
#include "memory/core/page.hpp"
#include "memory/heap/page_source.hpp"
#include "memory/heap/size_classes.hpp"
#include "memory/pma/page_metadata.hpp"
#include "memory/sync/lock_guard.hpp"
#include "memory/sync/spinlock.hpp"

namespace kernel::memory {

    /// Marque un objet libre en fin de chaine.
    inline constexpr std::uint16_t SLAB_NO_OBJECT = 0xFFFF;

    /**
     * @brief En-tete place au debut de chaque page de slab.
     *
     * Sa taille est retranchee de l'espace utile : la garder compacte augmente
     * directement le nombre d'objets par page.
     */
    struct SlabHeader {
        /// Reconnaissance : une page de slab valide porte cette valeur.
        static constexpr std::uint32_t MAGIC = 0x5AB5'1AB0;

        std::uint32_t magic;
        std::uint16_t object_size;
        std::uint16_t total;
        std::uint16_t free_count;
        std::uint16_t free_head;

        SlabHeader* next;
        SlabHeader* previous;

        /// Cache d'origine, verifie a la liberation.
        void* owner;
    };

    // L'en-tete est retranche de l'espace utile de chaque page : quarante octets
    // coutent cinq objets de huit sur une page de quatre kilooctets. La borne
    // n'a rien d'arbitraire — elle empeche qu'un champ ajoute a la legere ne se
    // paie sur toutes les pages du tas.
    static_assert(sizeof(SlabHeader) <= 48, "L'en-tete se paie sur l'espace utile");

    /**
     * @brief Cache d'objets d'une taille donnee.
     *
     * Invariants : tout objet rendu par Allocate appartient a un slab de ce
     * cache ; la somme des objets libres des trois listes est exacte.
     *
     * Propriete : le cache possede ses pages et les rend a la source quand un
     * slab se vide. Les objets, eux, appartiennent a l'appelant entre Allocate
     * et Free.
     *
     * Garanties SMP : le verrou est un parametre de type. IrqSpinlock par
     * defaut, l'allocation pouvant survenir depuis un gestionnaire
     * d'interruption ; NullLock pour un cache confine a un seul coeur.
     */
    template <PageSource Source, typename LockPolicy = IrqSpinlock>
    class SlabCache {
    public:
        constexpr SlabCache() = default;

        SlabCache(const SlabCache&)            = delete;
        SlabCache& operator=(const SlabCache&) = delete;

        MemoryStatus Initialise(Source& source, std::size_t object_size,
                                const char* name = "") {
            if (m_source != nullptr) {
                return lib::Err(MemoryError::InvalidState);
            }
            if (object_size < sizeof(std::uint16_t)) {
                // Un objet doit pouvoir contenir l'index du suivant.
                return lib::Err(MemoryError::InvalidRange);
            }

            const std::size_t stride = AlignUp(object_size, MINIMUM_ALIGNMENT);
            const std::size_t first  = AlignUp(sizeof(SlabHeader), MINIMUM_ALIGNMENT);

            if (first + stride > Page::SIZE) {
                // Un slab d'une page ne peut pas loger un tel objet : c'est au
                // tas de rediriger la demande vers le gestionnaire de pages.
                return lib::Err(MemoryError::UnsupportedPageSize);
            }

            m_source      = &source;
            m_object_size = stride;
            m_first       = first;
            m_capacity    = static_cast<std::uint16_t>((Page::SIZE - first) / stride);
            m_name        = name;
            return {};
        }

        [[nodiscard]] bool IsReady() const { return m_source != nullptr; }
        [[nodiscard]] std::size_t ObjectSize() const { return m_object_size; }
        [[nodiscard]] std::uint16_t Capacity() const { return m_capacity; }
        [[nodiscard]] const char* Name() const { return m_name; }

        [[nodiscard]] std::size_t SlabCount() const { return m_slabs; }
        [[nodiscard]] std::size_t LiveObjects() const { return m_live; }

        /**
         * @brief Rend un objet, ou nullptr si la source est epuisee.
         */
        [[nodiscard]] void* Allocate() {
            const LockGuard guard(m_lock);

            if (m_source == nullptr) {
                return nullptr;
            }

            // Servir d'abord depuis un slab partiel : cela concentre les objets
            // vivants sur peu de pages, ce qui permet d'en rendre d'autres.
            SlabHeader* slab = m_partial;
            if (slab == nullptr) {
                slab = m_empty;
                if (slab != nullptr) {
                    Detach(m_empty, slab);
                    Attach(m_partial, slab);
                }
            }

            if (slab == nullptr) {
                slab = GrowLocked();
                if (slab == nullptr) {
                    return nullptr;
                }
            }

            void* object = TakeFrom(slab);

            if (slab->free_count == 0) {
                Detach(m_partial, slab);
                Attach(m_full, slab);
            }

            ++m_live;
            return object;
        }

        /**
         * @brief Rend un objet au cache.
         *
         * Un pointeur qui n'appartient pas a ce cache interrompt le noyau : le
         * laisser passer chainerait de la memoire etrangere dans la liste libre,
         * et la corruption ne se manifesterait que bien plus tard.
         */
        void Free(void* object) {
            if (object == nullptr) {
                return;
            }

            const LockGuard guard(m_lock);

            SlabHeader* slab = HeaderOf(object);
            KERNEL_REQUIRE(slab->magic == SlabHeader::MAGIC,
                           "SlabCache : liberation d'un pointeur hors slab");
            KERNEL_REQUIRE(slab->owner == this,
                           "SlabCache : liberation d'un objet d'un autre cache");

            const auto offset = static_cast<std::size_t>(
                reinterpret_cast<std::uint8_t*>(object) -
                reinterpret_cast<std::uint8_t*>(slab));

            KERNEL_REQUIRE(offset >= m_first && (offset - m_first) % m_object_size == 0,
                           "SlabCache : pointeur ne designant pas un objet");

            const auto index = static_cast<std::uint16_t>((offset - m_first) / m_object_size);
            KERNEL_REQUIRE(index < slab->total, "SlabCache : objet hors du slab");

#if KERNEL_TESTS
            // Le parcours de la liste libre coute O(objets libres). Il n'est fait
            // que dans les images de test : une double liberation y devient une
            // erreur franche plutot qu'une corruption differee.
            for (std::uint16_t cursor = slab->free_head; cursor != SLAB_NO_OBJECT;
                 cursor = NextOf(slab, cursor)) {
                KERNEL_REQUIRE(cursor != index, "SlabCache : double liberation");
            }
#endif

            const bool was_full = slab->free_count == 0;

            SetNext(slab, index, slab->free_head);
            slab->free_head = index;
            ++slab->free_count;
            --m_live;

            if (was_full) {
                Detach(m_full, slab);
                Attach(m_partial, slab);
            }

            if (slab->free_count == slab->total) {
                Detach(m_partial, slab);

                // Garder un slab vide en reserve : sans cela, une charge qui
                // oscille autour d'un seuil relacherait et reprendrait une page
                // a chaque aller-retour.
                if (m_empty == nullptr) {
                    Attach(m_empty, slab);
                } else {
                    ReleaseLocked(slab);
                }
            }
        }

        /// Rend a la source tous les slabs vides.
        void Trim() {
            const LockGuard guard(m_lock);
            while (m_empty != nullptr) {
                SlabHeader* slab = m_empty;
                Detach(m_empty, slab);
                ReleaseLocked(slab);
            }
        }

        /// En-tete du slab contenant cet objet.
        [[nodiscard]] static SlabHeader* HeaderOf(void* object) {
            const auto address = reinterpret_cast<std::uintptr_t>(object);
            return reinterpret_cast<SlabHeader*>(address & ~(Page::SIZE - 1));
        }

    private:
        /// Index du prochain objet libre, range dans l'objet lui-meme.
        [[nodiscard]] std::uint16_t NextOf(SlabHeader* slab, std::uint16_t index) const {
            const auto address = reinterpret_cast<std::uint8_t*>(slab) + m_first +
                                 index * m_object_size;
            std::uint16_t next = 0;
            memcpy(&next, address, sizeof(next));
            return next;
        }

        void SetNext(SlabHeader* slab, std::uint16_t index, std::uint16_t next) {
            auto* address = reinterpret_cast<std::uint8_t*>(slab) + m_first +
                            index * m_object_size;
            memcpy(address, &next, sizeof(next));
        }

        void* TakeFrom(SlabHeader* slab) {
            const std::uint16_t index = slab->free_head;
            slab->free_head = NextOf(slab, index);
            --slab->free_count;

            return reinterpret_cast<std::uint8_t*>(slab) + m_first + index * m_object_size;
        }

        /// Obtient une page neuve et la decoupe.
        SlabHeader* GrowLocked() {
            const auto page = m_source->AllocatePages(1);
            if (page.IsNone()) {
                return nullptr;
            }

            auto* slab = static_cast<SlabHeader*>(page.Unwrap());

            slab->magic       = SlabHeader::MAGIC;
            slab->object_size = static_cast<std::uint16_t>(m_object_size);
            slab->total       = m_capacity;
            slab->free_count  = m_capacity;
            slab->free_head   = 0;
            slab->next        = nullptr;
            slab->previous    = nullptr;
            slab->owner       = this;

            // Chainer tous les objets d'emblee : le cout est paye une fois par
            // page, et l'allocation devient un simple depilage.
            for (std::uint16_t index = 0; index + 1 < m_capacity; ++index) {
                SetNext(slab, index, static_cast<std::uint16_t>(index + 1));
            }
            SetNext(slab, static_cast<std::uint16_t>(m_capacity - 1), SLAB_NO_OBJECT);

            // Le drapeau permet au tas de reconnaitre une page de slab sans
            // avoir a lire son contenu — donc sans risque si le pointeur est
            // errone.
            MarkPage(slab, true);

            Attach(m_partial, slab);
            ++m_slabs;
            return slab;
        }

        void ReleaseLocked(SlabHeader* slab) {
            MarkPage(slab, false);
            slab->magic = 0;
            m_source->FreePages(slab, 1);
            --m_slabs;
        }

        void MarkPage(SlabHeader* slab, bool used_by_slab) {
            auto& metadata = m_source->Frames().Metadata();
            const PhysicalPage page = Source::PointerToPage(slab);
            if (!metadata.Covers(page)) {
                return;
            }
            if (used_by_slab) {
                metadata.SetFlag(page, PageFlag::Slab);
            } else {
                metadata.ClearFlag(page, PageFlag::Slab);
            }
        }

        static void Attach(SlabHeader*& list, SlabHeader* slab) {
            slab->previous = nullptr;
            slab->next     = list;
            if (list != nullptr) {
                list->previous = slab;
            }
            list = slab;
        }

        static void Detach(SlabHeader*& list, SlabHeader* slab) {
            if (slab->previous != nullptr) {
                slab->previous->next = slab->next;
            } else {
                list = slab->next;
            }
            if (slab->next != nullptr) {
                slab->next->previous = slab->previous;
            }
            slab->next     = nullptr;
            slab->previous = nullptr;
        }

        Source*     m_source = nullptr;
        std::size_t m_object_size = 0;
        std::size_t m_first       = 0;
        std::uint16_t m_capacity  = 0;
        const char* m_name        = "";

        SlabHeader* m_empty   = nullptr;
        SlabHeader* m_partial = nullptr;
        SlabHeader* m_full    = nullptr;

        std::size_t m_slabs = 0;
        std::size_t m_live  = 0;

        mutable LockPolicy m_lock;
    };

} /* namespace kernel::memory */
