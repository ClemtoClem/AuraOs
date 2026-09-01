#pragma once

/**
 * @brief Tas du noyau.
 *
 * ## Deux chemins
 *
 * Sous 2 Kio, la demande passe par le cache de slabs de sa classe de taille :
 * allocation et liberation en temps constant, sans recherche.
 *
 * Au-delà — ou si l'alignement demande dépassé celui d'un objet — elle
 * court-circuite le tas et va droit au gestionnaire de pages. Loger trois
 * kilooctets dans un slab d'une page n'aurait aucun intérêt, et le gestionnaire
 * binaire sait deja servir des blocs contigus alignes.
 *
 * ## Retrouver la taille à la liberation
 *
 * `operator delete(void*)` existe sans taille : le tas doit pouvoir libérer
 * sans qu'on la lui rappelle. Plutôt qu'un en-tête devant chaque bloc — seize
 * octets perdus par allocation, et une occasion de corruption de plus — le tas
 * consulte les métadonnées de la trame :
 *
 *   - drapeau Slab pose : la page est un slab, son en-tête donne le cache ;
 *   - sinon : grande allocation, et l'ordre du bloc est deja celui qu'a
 *     enregistre l'allocateur binaire.
 *
 * Les métadonnées existent de toute façon, et cette information y était deja.
 *
 * ## Composition
 *
 * La source de pages et la politique de verrouillage sont des paramètres de
 * type. Un cache par cœur (jalon 5) se substituera à la source globale sans
 * que ni les slabs ni le tas n'aient a changer.
 */

#include <cstddef>
#include <cstdint>

#include "memory/core/memory_error.hpp"
#include "memory/heap/page_source.hpp"
#include "memory/heap/size_classes.hpp"
#include "memory/heap/slab.hpp"
#include "memory/sync/spinlock.hpp"

namespace kernel::memory {

    template <PageSource Source, typename LockPolicy = IrqSpinlock>
    class KernelHeap {
    public:
        using Cache = SlabCache<Source, LockPolicy>;

        constexpr KernelHeap() = default;

        KernelHeap(const KernelHeap&)            = delete;
        KernelHeap& operator=(const KernelHeap&) = delete;

        MemoryStatus Initialise(Source& source) {
            if (m_source != nullptr) {
                return lib::Err(MemoryError::InvalidState);
            }

            for (std::size_t index = 0; index < SIZE_CLASS_COUNT; ++index) {
                const auto status =
                    m_caches[index].Initialise(source, SIZE_CLASSES[index], "kmalloc");
                if (status.IsError()) {
                    return status;
                }
            }

            m_source = &source;
            return {};
        }

        [[nodiscard]] bool IsReady() const { return m_source != nullptr; }

        /**
         * @brief Alloue `size` octets alignes sur au moins `alignment`.
         * @returns nullptr si la mémoire manque.
         */
        [[nodiscard]] void* Allocate(std::size_t size,
                                     std::size_t alignment = MINIMUM_ALIGNMENT) {
            if (m_source == nullptr) {
                return nullptr;
            }
            // Une demande nulle doit tout de meme rendre une adresse unique : la
            // norme interdit que deux allocations vivantes se confondent.
            if (size == 0) {
                size = 1;
            }
            if (alignment < MINIMUM_ALIGNMENT) {
                alignment = MINIMUM_ALIGNMENT;
            }

            if (IsLargeRequest(size, alignment)) {
                return AllocateLarge(size, alignment);
            }

            const std::size_t index = SizeClassOf(size);
            void* object = m_caches[index].Allocate();
            if (object != nullptr) {
                m_small_bytes += SIZE_CLASSES[index];
            }
            return object;
        }

        /**
         * @brief Rend un bloc, quelle que soit sa provenance.
         */
        void Deallocate(void* pointer) {
            if (pointer == nullptr || m_source == nullptr) {
                return;
            }

            const PhysicalPage page = Source::PointerToPage(pointer);
            auto& metadata = m_source->Frames().Metadata();

            KERNEL_REQUIRE(metadata.Covers(page),
                           "KernelHeap : liberation d'un pointeur hors du tas");

            if (metadata.HasFlag(page, PageFlag::Slab)) {
                SlabHeader* slab = Cache::HeaderOf(pointer);
                KERNEL_REQUIRE(slab->magic == SlabHeader::MAGIC,
                               "KernelHeap : page marquee slab sans en-tete valide");

                m_small_bytes -= slab->object_size;
                static_cast<Cache*>(slab->owner)->Free(pointer);
                return;
            }

            FreeLarge(pointer);
        }

        // --- État, pour le diagnostic et les tests ---

        [[nodiscard]] const Cache& CacheFor(std::size_t index) const {
            return m_caches[index];
        }

        [[nodiscard]] std::size_t SmallBytes() const { return m_small_bytes; }
        [[nodiscard]] std::size_t LargeBytes() const { return m_large_bytes; }
        [[nodiscard]] std::size_t LargeCount() const { return m_large_count; }

        /// Rend à la source les slabs entièrement vides de tous les caches.
        void Trim() {
            for (auto& cache : m_caches) {
                cache.Trim();
            }
        }

    private:
        [[nodiscard]] void* AllocateLarge(std::size_t size, std::size_t alignment) {
            const std::uint64_t pages = PagesFor(size);

            PhysicalAllocationConstraints constraints{};
            constraints.alignment = (alignment > Page::SIZE) ? alignment : Page::SIZE;

            const auto frame = m_source->Frames().AllocatePages(pages, constraints);
            if (frame.IsError()) {
                return nullptr;
            }

            // Aucun drapeau Slab n'est pose : c'est précisément ce qui permettra
            // a Deallocate de reconnaître une grande allocation.
            m_large_bytes += pages * Page::SIZE;
            ++m_large_count;

            return DirectPointer<void>(frame.Value().Address());
        }

        void FreeLarge(void* pointer) {
            auto& frames = m_source->Frames();
            const PhysicalPage page = Source::PointerToPage(pointer);

            // L'ordre reel a ete enregistre par l'allocateur binaire : le
            // redemander a l'appelant serait une occasion d'erreur de plus.
            const std::uint64_t pages =
                PagesInOrder(frames.Metadata().At(page).order);

            m_large_bytes -= pages * Page::SIZE;
            --m_large_count;

            frames.FreeOrder(page, 0);
        }

        Source*     m_source = nullptr;
        Cache       m_caches[SIZE_CLASS_COUNT];

        std::size_t m_small_bytes = 0;
        std::size_t m_large_bytes = 0;
        std::size_t m_large_count = 0;
    };

    /// Tas du noyau : source physique, verrou masquant les interruptions.
    using SystemHeap = KernelHeap<PhysicalPageSource>;

    /**
     * @brief Met le tas en service. A appeler une fois, apres le VMM.
     */
    MemoryStatus InitialiseHeap(PhysicalMemoryManager& frames);

    /// Instance unique du noyau. Valide apres InitialiseHeap.
    [[nodiscard]] SystemHeap& Heap();

    [[nodiscard]] bool IsHeapReady();

} /* namespace kernel::memory */
