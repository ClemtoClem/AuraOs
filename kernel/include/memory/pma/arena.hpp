#pragma once

/**
 * @brief Façade polymorphe sur une source de trames physiques.
 *
 * ## Pourquoi une classe abstraite ici, et pas sur le chemin chaud
 * `PhysicalAllocator` est un Concept : le gestionnaire physique, le tas et le
 * DMA l'emploient sans payer d'indirection. Mais certaines décisions ne sont
 * connues qu'à l'exécution — un pilote qui découvre une SRAM embarquée, une
 * NVDIMM, ou un pool réservé à un accès direct. Ces couches-là ont besoin d'un
 * contrat commun sans imposer une table virtuelle à chaque `AllocatePage`.
 *
 * `MemoryArena` est donc la façade **froide** : elle sert aux objets qui
 * possèdent des trames de longue durée (mémoire partagée, pools de pilote),
 * jamais au chemin d'allocation d'une page anonyme.
 *
 * ## Ce qu'elle ne cache pas
 * Une arène ne remplace pas le gestionnaire physique. Elle en délègue
 * l'allocation et la libération, et expose le même compteur de références :
 * c'est ce qui permet à une trame partagée de survivre au dernier espace qui la
 * projette.
 */

#include <cstdint>

#include "lib/string.hpp"
#include "memory/core/memory_error.hpp"
#include "memory/core/memory_medium.hpp"
#include "memory/core/page.hpp"
#include "memory/pma/zone.hpp"

namespace aura::kernel::memory {

    class MemoryArena {
    public:
        MemoryArena()                                = default;
        MemoryArena(const MemoryArena&)              = delete;
        MemoryArena& operator=(const MemoryArena&)   = delete;

        virtual ~MemoryArena() = default;

        [[nodiscard]] virtual lib::StringView Name() const = 0;
        [[nodiscard]] virtual MemoryMediumTraits Traits() const = 0;

        /**
         * @brief Réserve `count` trames.
         *
         * La contiguïté et la zone sont celles des contraintes. Une arène qui
         * ne sait pas servir une demande rend `NotSupported` ou `OutOfMemory`,
         * jamais des trames qui ne respectent pas la contrainte.
         */
        [[nodiscard]] virtual MemoryResult<PhysicalPage> AcquirePages(
            std::uint64_t count,
            const PhysicalAllocationConstraints& constraints) = 0;

        /// Rend un bloc précédemment acquis, avec le nombre exact de trames.
        virtual void ReleasePages(PhysicalPage page, std::uint64_t count) = 0;

        /// Prend une référence supplémentaire sur une trame déjà allouée.
        virtual void Acquire(PhysicalPage page) = 0;

        /// Rend une référence ; libère la trame quand la dernière disparaît.
        virtual void ReleaseReference(PhysicalPage page) = 0;

        [[nodiscard]] virtual std::uint32_t References(PhysicalPage page) const = 0;

        [[nodiscard]] virtual std::uint64_t FreePageCount() const = 0;
        [[nodiscard]] virtual std::uint64_t TotalPageCount() const = 0;

        /// Raccourcis pour le cas d'une trame unique.
        [[nodiscard]] MemoryResult<PhysicalPage> AcquirePage() {
            return AcquirePages(1, PhysicalAllocationConstraints{});
        }

        void ReleasePage(PhysicalPage page) { ReleasePages(page, 1); }
    };

    /**
     * @brief Arène adossée au gestionnaire physique du noyau.
     *
     * C'est l'adaptateur qui rend le gestionnaire concret utilisable par les
     * couches qui ne veulent connaître que `MemoryArena`. Le nom et les
     * propriétés sont ceux d'un support de type DRAM ; une arène dédiée à une
     * zone DMA peut les préciser.
     */
    class PhysicalMemoryArena final : public MemoryArena {
    public:
        explicit PhysicalMemoryArena(PhysicalMemoryManager& frames,
                                     const char* name = "dram",
                                     PhysicalZone zone = PhysicalZone::Normal);

        [[nodiscard]] lib::StringView Name() const override {
            return lib::StringView{m_name};
        }
        [[nodiscard]] MemoryMediumTraits Traits() const override { return m_traits; }

        [[nodiscard]] MemoryResult<PhysicalPage> AcquirePages(
            std::uint64_t count,
            const PhysicalAllocationConstraints& constraints) override;

        void ReleasePages(PhysicalPage page, std::uint64_t count) override;
        void Acquire(PhysicalPage page) override;
        void ReleaseReference(PhysicalPage page) override;
        [[nodiscard]] std::uint32_t References(PhysicalPage page) const override;

        [[nodiscard]] std::uint64_t FreePageCount() const override;
        [[nodiscard]] std::uint64_t TotalPageCount() const override;

        [[nodiscard]] PhysicalMemoryManager& Frames() const { return *m_frames; }
        [[nodiscard]] PhysicalZone Zone() const { return m_zone; }

    private:
        PhysicalMemoryManager* m_frames = nullptr;
        const char*            m_name   = "dram";
        PhysicalZone           m_zone   = PhysicalZone::Normal;
        MemoryMediumTraits     m_traits{};
    };

} // namespace aura::kernel::memory
