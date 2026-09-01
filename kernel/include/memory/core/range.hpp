#pragma once

/**
 * @brief Plage d'adresses semi-ouverte [start, end).
 *
 * La convention semi-ouverte est celle de toutes les couches du sous-système :
 * elle rend la longueur egale a `end - start`, permet de representer une plage
 * vide sans cas particulier, et evite le classique debordement d'une unite quand
 * une plage touche le sommet de l'espace d'adressage.
 *
 * Le type est parametre par la famille d'adresses : une PhysicalRange et une
 * VirtualRange ne peuvent pas etre confondues, pas plus que les adresses qui les
 * composent.
 */

#include <cstdint>

#include "memory/core/address.hpp"
#include "memory/core/page.hpp"

namespace kernel::memory {

    template <typename Address>
    class Range {
    public:
        using AddressType = Address;
        using Raw = std::uint64_t;

        constexpr Range() = default;

        /// Construit a partir du debut et de la longueur.
        [[nodiscard]] static constexpr Range FromLength(Address start, Raw length) {
            return Range{start, start + length};
        }

        /// Construit a partir des deux bornes. `end` est exclue.
        [[nodiscard]] static constexpr Range FromBounds(Address start, Address end) {
            return Range{start, end};
        }

        [[nodiscard]] constexpr Address Start() const { return m_start; }
        [[nodiscard]] constexpr Address End() const { return m_end; }

        [[nodiscard]] constexpr Raw Length() const {
            return m_end.Value() - m_start.Value();
        }

        [[nodiscard]] constexpr bool IsEmpty() const {
            return m_end.Value() <= m_start.Value();
        }

        /// Adresse du dernier octet. N'a de sens que sur une plage non vide.
        [[nodiscard]] constexpr Address Last() const { return m_end - 1; }

        // --- Appartenance ---

        [[nodiscard]] constexpr bool Contains(Address address) const {
            return address >= m_start && address < m_end;
        }

        [[nodiscard]] constexpr bool Contains(const Range& other) const {
            return !other.IsEmpty() && other.m_start >= m_start && other.m_end <= m_end;
        }

        /**
         * @brief Deux plages se recouvrent-elles ?
         *
         * Une plage vide ne recouvre rien : sans ce cas particulier, la
         * comparaison de bornes conclurait a tort a un recouvrement des qu'une
         * plage vide se trouve a l'interieur d'une autre.
         */
        [[nodiscard]] constexpr bool Overlaps(const Range& other) const {
            if (IsEmpty() || other.IsEmpty()) {
                return false;
            }
            return m_start < other.m_end && other.m_start < m_end;
        }

        /// Partie commune aux deux plages, vide s'il n'y en a pas.
        [[nodiscard]] constexpr Range Intersection(const Range& other) const {
            const Address start = (m_start > other.m_start) ? m_start : other.m_start;
            const Address end   = (m_end   < other.m_end)   ? m_end   : other.m_end;
            return (start < end) ? Range{start, end} : Range{start, start};
        }

        // --- Alignement ---

        /**
         * @brief Plage alignee *vers l'exterieur* : elle contient l'originale.
         *
         * C'est ce qu'il faut pour reserver de la memoire — une region partielle
         * doit condamner les pages entieres qu'elle occupe.
         */
        [[nodiscard]] constexpr Range AlignedOutward(Raw alignment) const {
            return Range{m_start.AlignDown(alignment), m_end.AlignUp(alignment)};
        }

        /**
         * @brief Plage alignee *vers l'interieur* : elle est contenue dans l'originale.
         *
         * C'est ce qu'il faut pour distribuer de la memoire — on ne cede que les
         * pages entierement comprises dans la region utilisable.
         */
        [[nodiscard]] constexpr Range AlignedInward(Raw alignment) const {
            const Address start = m_start.AlignUp(alignment);
            const Address end   = m_end.AlignDown(alignment);
            return (start < end) ? Range{start, end} : Range{start, start};
        }

        [[nodiscard]] constexpr bool IsAlignedTo(Raw alignment) const {
            return m_start.IsAlignedTo(alignment) && m_end.IsAlignedTo(alignment);
        }

        /// Nombre de pages de base entierement couvertes par la plage.
        [[nodiscard]] constexpr Raw PageCount() const {
            return IsEmpty() ? 0 : (Length() >> Page::SHIFT);
        }

        [[nodiscard]] constexpr bool operator==(const Range& other) const {
            return m_start == other.m_start && m_end == other.m_end;
        }

    private:
        constexpr Range(Address start, Address end) : m_start(start), m_end(end) {}

        Address m_start{};
        Address m_end{};
    };

    using PhysicalRange = Range<PhysicalAddress>;
    using VirtualRange  = Range<VirtualAddress>;

} /* namespace kernel::memory */
