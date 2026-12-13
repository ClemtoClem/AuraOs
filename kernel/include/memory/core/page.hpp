#pragma once

/**
 * @brief Tailles de page et numéros de trame.
 *
 * Aucune couche du sous-système ne suppose que PAGE_SIZE vaut 4096 : les
 * architectures ARM acceptent des granules de 16 et 64 Kio, et les trois cibles
 * offrent en plus des blocs de 2 Mio et 1 Gio. Une taille de page est donc
 * toujours transportée explicitement.
 */

#include <cstddef>
#include <cstdint>

#include "arch/current.hpp"
#include "memory/core/address.hpp"

namespace aura::kernel::memory {

    /**
     * @brief Taille d'une page, exprimée par son logarithme en base deux.
     *
     * Coder le log2 plutôt que la taille évite toute valeur invalide : une
     * taille de page est nécessairement une puissance de deux, et les calculs
     * d'index de table de pages travaillent de toute façon sur des décalages.
     */
    enum class PageSize : std::uint8_t {
        Size4KiB   = 12,
        Size16KiB  = 14,
        Size64KiB  = 16,
        Size2MiB   = 21,
        Size16MiB  = 24,
        Size32MiB  = 25,
        Size512MiB = 29,
        Size1GiB   = 30,
        Size512GiB = 39,
    };

    [[nodiscard]] constexpr unsigned Shift(PageSize size) {
        return static_cast<unsigned>(size);
    }

    [[nodiscard]] constexpr std::uint64_t Bytes(PageSize size) {
        return std::uint64_t{1} << Shift(size);
    }

    [[nodiscard]] constexpr std::uint64_t Mask(PageSize size) {
        return Bytes(size) - 1;
    }

    /**
     * @brief Les trois tailles que l'architecture courante sait mapper.
     *
     * `Small` est le granule de base : c'est l'unité dans laquelle comptent le
     * gestionnaire physique et les numéros de trame. `Large` et `Huge`
     * correspondent aux blocs mappables en une seule entrée de table, un niveau
     * et deux niveaux plus haut respectivement.
     */
    namespace Page {
        inline constexpr PageSize Small =
            static_cast<PageSize>(arch::Memory::SMALL_PAGE_SHIFT);
        inline constexpr PageSize Large =
            static_cast<PageSize>(arch::Memory::LARGE_PAGE_SHIFT);
        inline constexpr PageSize Huge =
            static_cast<PageSize>(arch::Memory::HUGE_PAGE_SHIFT);

        // Taille du granule de base, en octets.
        inline constexpr std::uint64_t SIZE  = Bytes(Small);
        inline constexpr unsigned
      SHIFT = Shift(Small);
    }
 // namespace Page

    // `true` si l'architecture courante sait mapper une page de cette taille.
    [[nodiscard]] constexpr bool IsSupported(PageSize size) {
        return size == Page::Small || size == Page::Large || size == Page::Huge;
    }

    /**
     * @brief Numéro de trame physique, exprimé dans le granule de base.
     *
     * Le gestionnaire de mémoire physique raisonne en trames et non en adresses :
     * un compteur de 32 bits suffit alors à décrire 16 Tio, et l'alignement est
     * garanti par construction plutôt que vérifié à chaque appel.
     */
    class PhysicalPage {
    public:
        constexpr PhysicalPage() = default;
        constexpr explicit PhysicalPage(std::uint64_t frame) : m_frame(frame) {}

        [[nodiscard]] constexpr std::uint64_t Index() const { return m_frame; }

        [[nodiscard]] constexpr PhysicalAddress Address() const {
            return PhysicalAddress{m_frame << Page::SHIFT};
        }

        // Tronque l'adresse au début de la trame qui la contient.
        [[nodiscard]] static constexpr PhysicalPage Containing(PhysicalAddress address) {
            return PhysicalPage{address.Value() >> Page::SHIFT};
        }

        [[nodiscard]] constexpr PhysicalPage operator+(std::uint64_t count) const {
            return PhysicalPage{m_frame + count};
        }

        [[nodiscard]] constexpr PhysicalPage operator-(std::uint64_t count) const {
            return PhysicalPage{m_frame - count};
        }

        [[nodiscard]] constexpr std::uint64_t operator-(PhysicalPage other) const {
            return m_frame - other.m_frame;
        }

        [[nodiscard]] constexpr bool operator==(const PhysicalPage&) const = default;

        [[nodiscard]] constexpr bool operator<(const PhysicalPage& other) const {
            return m_frame < other.m_frame;
        }

        [[nodiscard]] constexpr bool operator<=(const PhysicalPage& other) const {
            return m_frame <= other.m_frame;
        }

        [[nodiscard]] constexpr bool operator>(const PhysicalPage& other) const {
            return m_frame > other.m_frame;
        }

        [[nodiscard]] constexpr bool operator>=(const PhysicalPage& other) const {
            return m_frame >= other.m_frame;
        }

    private:
        std::uint64_t m_frame = 0;
    };

    /**
     * @brief Numéro de page virtuelle, exprimé dans le granule de base.
     *
     * Distinct de PhysicalPage pour la même raison que VirtualAddress l'est de
     * PhysicalAddress : les deux se ressemblent, ne se valent jamais.
     */
    class VirtualPage {
    public:
        constexpr VirtualPage() = default;
        constexpr explicit VirtualPage(std::uint64_t page) : m_page(page) {}

        [[nodiscard]] constexpr std::uint64_t Index() const { return m_page; }

        [[nodiscard]] constexpr VirtualAddress Address() const {
            return VirtualAddress{m_page << Page::SHIFT}.Canonicalise();
        }

        [[nodiscard]] static constexpr VirtualPage Containing(VirtualAddress address) {
            return VirtualPage{address.Value() >> Page::SHIFT};
        }

        [[nodiscard]] constexpr VirtualPage operator+(std::uint64_t count) const {
            return VirtualPage{m_page + count};
        }

        [[nodiscard]] constexpr VirtualPage operator-(std::uint64_t count) const {
            return VirtualPage{m_page - count};
        }

        [[nodiscard]] constexpr std::uint64_t operator-(VirtualPage other) const {
            return m_page - other.m_page;
        }

        [[nodiscard]] constexpr bool operator==(const VirtualPage&) const = default;

        [[nodiscard]] constexpr bool operator<(const VirtualPage& other) const {
            return m_page < other.m_page;
        }

    private:
        std::uint64_t m_page = 0;
    };

    // Nombre de trames de base nécessaires pour couvrir `bytes` octets.
    [[nodiscard]] constexpr std::uint64_t PagesFor(std::uint64_t bytes) {
        return (bytes + Page::SIZE - 1) >> Page::SHIFT;
    }

    // Nombre de trames de base contenues dans une page de la taille indiquée.
    [[nodiscard]] constexpr std::uint64_t PagesIn(PageSize size) {
        return std::uint64_t{1} << (Shift(size) - Page::SHIFT);
    }

}
 // namespace aura::kernel::memory