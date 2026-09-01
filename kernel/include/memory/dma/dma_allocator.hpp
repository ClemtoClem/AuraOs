#pragma once

/**
 * @brief Tampons destines aux transferts par acces direct a la memoire.
 *
 * ## Ce qu'un tampon DMA a de particulier
 *
 * Trois exigences, qu'aucune allocation ordinaire ne satisfait :
 *
 *   - **contiguite physique**, si aucune IOMMU ne s'interpose ;
 *   - **portee**, car un controleur a un nombre limite de bits d'adresse ;
 *   - **coherence de cache**, car sur ARM le processeur et le peripherique ne
 *     voient pas la meme memoire tant qu'on ne l'a pas explicitement demande.
 *
 * ## Trois adresses pour un seul tampon
 *
 * Un DmaBuffer porte les trois, et refuse de les confondre :
 *
 *   - l'adresse **virtuelle**, par laquelle le noyau ecrit ;
 *   - l'adresse **physique**, celle du bus memoire ;
 *   - l'adresse **peripherique**, celle que le controleur doit recevoir.
 *
 * Sans IOMMU les deux dernieres coincident, mais les melanger rendrait chaque
 * pilote a reprendre le jour ou une IOMMU s'interpose.
 *
 * ## Discipline de coherence
 *
 * @code
 * buffer.PrepareForDevice();   // avant que le peripherique ne lise
 * // ... transfert ...
 * buffer.CompleteFromDevice(); // apres que le peripherique a ecrit
 * @endcode
 *
 * Sur x86 ces appels sont des barrieres ; sur ARM ils nettoient et invalident
 * réellement. Les omettre ne se verrait pas sur x86 et corromprait les
 * transferts sur ARM — raison pour laquelle ils ne sont pas optionnels.
 */

#include <cstdint>

#include "arch/current_cache.hpp"
#include "memory/core/memory_error.hpp"
#include "memory/core/page.hpp"
#include "memory/dma/contiguous_allocator.hpp"
#include "memory/dma/iommu.hpp"
#include "memory/pma/zone.hpp"
#include "memory/vmm/page_table.hpp"

namespace kernel::memory {

    /// Sens du transfert, qui determine l'entretien de cache necessaire.
    enum class DmaDirection : std::uint8_t {
        /// Le noyau ecrit, le peripherique lit.
        ToDevice,
        /// Le peripherique ecrit, le noyau lit.
        FromDevice,
        /// Les deux sens.
        Bidirectional,
    };

    /// Exigences d'un controleur.
    struct DmaConstraints {
        /// Alignement impose par le controleur, en octets.
        std::uint64_t alignment = Page::SIZE;

        /// Plus haute adresse que le controleur sait emettre.
        PhysicalAddress max_address{PhysicalAddress::MAXIMUM};

        /// Exige une plage physiquement contigue. Seule une IOMMU permet de s'en
        /// passer, en presentant au peripherique une plage contigue factice.
        bool contiguous = true;

        /// Sens du transfert.
        DmaDirection direction = DmaDirection::Bidirectional;

        /**
         * @brief Contraintes d'un controleur limite a 32 bits d'adresse.
         *
         * Le cas le plus frequent, et celui qu'on oublie le plus volontiers :
         * un tel controleur servi au-dessus de quatre gigaoctets ecrit ailleurs,
         * sans le moindre signal d'erreur.
         */
        [[nodiscard]] static DmaConstraints Bits32() {
            DmaConstraints constraints{};
            constraints.max_address = PhysicalAddress{0xFFFF'FFFF};
            return constraints;
        }
    };

    /**
     * @brief Tampon DMA et ses trois adresses.
     *
     * Propriete : le tampon possede ses trames. Sa destruction les rend, apres
     * avoir retire la traduction IOMMU s'il y en avait une.
     */
    class DmaBuffer {
    public:
        constexpr DmaBuffer() = default;

        DmaBuffer(const DmaBuffer&)            = delete;
        DmaBuffer& operator=(const DmaBuffer&) = delete;

        DmaBuffer(DmaBuffer&& other) noexcept { Adopt(other); }

        DmaBuffer& operator=(DmaBuffer&& other) noexcept {
            if (this != &other) {
                Release();
                Adopt(other);
            }
            return *this;
        }

        ~DmaBuffer() { Release(); }

        [[nodiscard]] bool IsValid() const { return m_region.IsValid(); }
        [[nodiscard]] std::uint64_t Bytes() const { return m_size; }

        /// Adresse par laquelle le noyau ecrit dans le tampon.
        [[nodiscard]] void* Data() const {
            return DirectPointer<void>(m_region.physical);
        }

        /// Adresse sur le bus memoire.
        [[nodiscard]] PhysicalAddress Physical() const { return m_region.physical; }

        /// Adresse a transmettre au controleur. Distincte de la precedente des
        /// qu'une IOMMU s'interpose.
        [[nodiscard]] DeviceAddress Device() const { return m_device; }

        /**
         * @brief A appeler avant que le peripherique ne lise le tampon.
         *
         * Ecrit vers la memoire ce que le processeur n'a encore que dans son
         * cache. Sans cet appel, le peripherique lirait de la memoire perimee
         * sur toute plateforme non coherente.
         */
        void PrepareForDevice() const {
            if (m_direction == DmaDirection::FromDevice) {
                return;  // Le peripherique ecrit : rien a lui rendre visible.
            }
            arch::Cache::CleanRange(VirtualAddress{DirectMap(m_region.physical)},
                                    m_size);
        }

        /**
         * @brief A appeler apres que le peripherique a ecrit dans le tampon.
         *
         * Abandonne les lignes de cache correspondantes, forcant le processeur a
         * relire ce que le peripherique a réellement ecrit.
         */
        void CompleteFromDevice() const {
            if (m_direction == DmaDirection::ToDevice) {
                return;  // Le peripherique n'a rien ecrit.
            }
            arch::Cache::InvalidateRange(VirtualAddress{DirectMap(m_region.physical)},
                                         m_size);
        }

        friend class DmaAllocator;

    private:
        void Adopt(DmaBuffer& other) {
            m_allocator = other.m_allocator;
            m_region    = other.m_region;
            m_device    = other.m_device;
            m_size      = other.m_size;
            m_direction = other.m_direction;

            other.m_region = ContiguousRegion{};
            other.m_size   = 0;
        }

        void Release();

        ContiguousAllocator* m_allocator = nullptr;
        ContiguousRegion     m_region{};
        DeviceAddress        m_device{};
        std::uint64_t        m_size = 0;
        DmaDirection         m_direction = DmaDirection::Bidirectional;
    };

    class DmaAllocator {
    public:
        constexpr DmaAllocator() = default;

        void Bind(PhysicalMemoryManager& frames) { m_contiguous.Bind(frames); }
        [[nodiscard]] bool IsReady() const { return m_contiguous.IsReady(); }

        /**
         * @brief Alloue un tampon satisfaisant les contraintes du controleur.
         *
         * @returns Le tampon, ou l'erreur qui l'a empeche. Un controleur limite
         *          en adresse sur une machine dont toute la memoire est haute
         *          echouera par OutOfMemory — ce qui est exact, et bien
         *          preferable a un tampon inutilisable.
         */
        [[nodiscard]] MemoryResult<DmaBuffer> Allocate(
            std::uint64_t bytes, const DmaConstraints& constraints = {});

        [[nodiscard]] ContiguousAllocator& Contiguous() { return m_contiguous; }

    private:
        ContiguousAllocator m_contiguous;
    };

    /// Instance unique du noyau. Valide apres InitialiseDma.
    [[nodiscard]] DmaAllocator& Dma();

    MemoryStatus InitialiseDma(PhysicalMemoryManager& frames);

} /* namespace kernel::memory */
