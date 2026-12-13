#pragma once

/**
 * @brief Tampons destinés aux transferts par accès direct à la mémoire.
 *
 * ## Ce qu'un tampon DMA a de particulier
 * Trois exigences, qu'aucune allocation ordinaire ne satisfait :
 *   - **contiguïté physique**, si aucune IOMMU ne s'interpose ;
 *   - **portée**, car un contrôleur a un nombre limité de bits d'adresse ;
 *   - **cohérence de cache**, car sur ARM le processeur et le périphérique ne
 *     voient pas la même mémoire tant qu'on ne l'a pas explicitement demandé.
 *
 * ## Trois adresses pour un seul tampon
 * Un DmaBuffer porte les trois, et refuse de les confondre :
 *   - l'adresse **virtuelle**, par laquelle le noyau écrit ;
 *   - l'adresse **physique**, celle du bus mémoire ;
 *   - l'adresse **périphérique**, celle que le contrôleur doit recevoir.
 *
 * Sans IOMMU les deux dernières coïncident, mais les mélanger forcerait chaque
 * pilote à être repris le jour où une IOMMU s'interpose.
 *
 * ## Discipline de cohérence
 * @code
 * buffer.PrepareForDevice();   // avant que le périphérique ne lise
 * // ... transfert ...
 * buffer.CompleteFromDevice(); // après que le périphérique a écrit
 * @endcode
 *
 * Sur x86 ces appels sont des barrières ; sur ARM ils nettoient et invalident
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

namespace aura::kernel::memory {

    // `DmaDirection` vit désormais dans `iommu_types.hpp` : le sens du transfert
    // ne détermine pas seulement l'entretien de cache, il détermine aussi les
    // droits minimaux à accorder au périphérique. Les deux usages ont besoin du
    // même type, et l'IOMMU ne peut pas dépendre de l'allocateur.

    // Exigences d'un contrôleur.
    struct DmaConstraints {
        // Alignement imposé par le contrôleur, en octets.
        std::uint64_t alignment = Page::SIZE;
        // Plus haute adresse que le contrôleur sait émettre.
        PhysicalAddress max_address{PhysicalAddress::MAXIMUM};
        // Exige une plage physiquement contiguë. Seule une IOMMU permet de s'en
        // passer, en présentant au périphérique une plage contiguë factice.
        bool contiguous = true;
        // Sens du transfert.
        DmaDirection direction = DmaDirection::Bidirectional;

        /**
         * @brief Contraintes d'un contrôleur limité à 32 bits d'adresse.
         * 
         * Le cas le plus fréquent, et celui qu'on oublie le plus volontiers :
         * un tel contrôleur servi au-dessus de quatre gigaoctets écrit ailleurs,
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
     * Propriété : le tampon possède ses trames. Sa destruction les rend, après
     * avoir retiré la traduction IOMMU s'il y en avait une.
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

        // Adresse par laquelle le noyau écrit dans le tampon.
        [[nodiscard]] void* Data() const {
            return DirectPointer<void>(m_region.physical);
        }

        // Adresse sur le bus mémoire.
        [[nodiscard]] PhysicalAddress Physical() const { return m_region.physical; }

        // Adresse à transmettre au contrôleur. Distincte de la précédente dès
        // qu'une IOMMU s'interpose.
        [[nodiscard]] DeviceAddress Device() const { return m_device; }

        /**
         * @brief À appeler avant que le périphérique ne lise le tampon.
         * 
         * Écrit vers la mémoire ce que le processeur n'a encore que dans son
         * cache. Sans cet appel, le périphérique lirait de la mémoire périmée
         * sur toute plateforme non cohérente.
         */
        void PrepareForDevice() const {
            if (m_direction == DmaDirection::FromDevice) {
                return;
  // Le périphérique écrit : rien à lui rendre visible.
            }
            arch::Cache::CleanRange(VirtualAddress{DirectMap(m_region.physical)}, m_size);
        }

        /**
         * @brief À appeler après que le périphérique a écrit dans le tampon.
         * 
         * Abandonne les lignes de cache correspondantes, forçant le processeur à
         * relire ce que le périphérique a réellement écrit.
         */
        void CompleteFromDevice() const {
            if (m_direction == DmaDirection::ToDevice) {
                return;
  // Le périphérique n'a rien écrit.
            }
            arch::Cache::InvalidateRange(VirtualAddress{DirectMap(m_region.physical)}, m_size);
        }

        friend class DmaAllocator;

    private:
        void Adopt(DmaBuffer& other) {
            m_allocator = other.m_allocator;
            m_domain    = other.m_domain;
            m_region    = other.m_region;
            m_device    = other.m_device;
            m_size      = other.m_size;
            m_direction = other.m_direction;

            other.m_region = ContiguousRegion{};
            other.m_domain = nullptr;
            other.m_size   = 0;
        }

        void Release();

        ContiguousAllocator* m_allocator = nullptr;

        // Domaine où la traduction a été posée, `nullptr` en l'absence
        // d'IOMMU. Le retenir évite d'avoir à le retrouver à la libération,
        // où une erreur ferait démapper dans le mauvais espace.
        IommuDomain*
        m_domain = nullptr;
        ContiguousRegion
    m_region{};
        DeviceAddress
       m_device{};
        std::uint64_t
       m_size = 0;
        DmaDirection
        m_direction = DmaDirection::Bidirectional;
    };

    class DmaAllocator {
    public:
        constexpr DmaAllocator() = default;

        void Bind(PhysicalMemoryManager& frames) { m_contiguous.Bind(frames); }
        [[nodiscard]] bool IsReady() const { return m_contiguous.IsReady(); }

        /**
         * @brief Alloue un tampon satisfaisant les contraintes du contrôleur.
         * 
         * @returns Le tampon, ou l'erreur qui l'a empêché. Un contrôleur limité
         *          en adresse sur une machine dont toute la mémoire est haute
         *          échouera par OutOfMemory — ce qui est exact, et bien
         *          préférable à un tampon inutilisable.
         */
        [[nodiscard]] MemoryResult<DmaBuffer> Allocate(
            std::uint64_t bytes, const DmaConstraints& constraints = {});

        /**
         * @brief Alloue un tampon destiné à un périphérique précis.
         * 
         * Avec IOMMU, la différence est essentielle : le tampon est traduit
         * dans le domaine **de ce périphérique**, et lui seul peut l'atteindre.
         * La variante sans périphérique ci-dessus le place dans le domaine du
         * noyau, où aucun périphérique n'est rattaché tant qu'un pilote ne l'a
         * pas demandé.
         */
        [[nodiscard]] MemoryResult<DmaBuffer> AllocateFor(
            IommuDomain& domain, std::uint64_t bytes,
            const DmaConstraints& constraints = {});

        [[nodiscard]] ContiguousAllocator& Contiguous() { return m_contiguous; }

        /**
         * @brief Domaine où atterrissent les tampons qu'aucun pilote n'a
         *        réclamés.
         * 
         * Distinct du domaine de repli de l'IOMMU, qui doit rester **vide** :
         * celui-ci porte des traductions, et un périphérique qui y serait
         * rattaché les verrait. Le domaine de repli, lui, est la fermeture par
         * défaut et n'a de valeur que s'il ne contient rien.
         * 
         * `nullptr` en l'absence d'IOMMU : il n'y a alors rien à traduire.
         */
        [[nodiscard]] IommuDomain* KernelDomain() const { return m_domain; }

        // Réservée à InitialiseDma : rattache le domaine du noyau.
        void AdoptDomain(IommuDomain& domain) { m_domain = &domain; }

    private:
        ContiguousAllocator m_contiguous;
        IommuDomain*
        m_domain = nullptr;
    };

    // Instance unique du noyau. Valide après InitialiseDma.
    [[nodiscard]] DmaAllocator& Dma();
    MemoryStatus InitialiseDma(PhysicalMemoryManager& frames);

}
 // namespace aura::kernel::memory