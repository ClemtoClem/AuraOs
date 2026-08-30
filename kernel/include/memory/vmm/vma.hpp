#pragma once

/**
 * @brief Zones de memoire virtuelle.
 *
 * ## Ce qu'une VMA decrit
 *
 * Une plage virtuelle *logique* : ses bornes, ses droits, et surtout d'ou vient
 * son contenu. Les tables de traduction, elles, ne decrivent que ce qui est
 * mappe a l'instant present. La difference porte tout le reste du sous-systeme :
 * c'est parce qu'une VMA existe sans que les pages soient mappees qu'on peut
 * reserver une plage sans consommer de memoire, et c'est parce qu'elle sait d'ou
 * vient son contenu qu'une faute de page peut le fabriquer.
 *
 * ## Structure de recherche
 *
 * Le gestionnaire de fautes interroge la table a chaque faute : la recherche
 * doit rester rapide. Le conteneur est donc un parametre de l'espace
 * d'adressage, ce qui permettra de passer d'un tableau trie a un arbre
 * d'intervalles sans toucher a AddressSpace.
 *
 * Le tableau trie fourni ici cherche en O(log n) et insere en O(n). Tant qu'un
 * espace compte quelques dizaines de zones, c'est le plus rapide des deux — et
 * surtout, il n'alloue rien, ce qui est indispensable avant l'existence du tas.
 */

#include <cstddef>
#include <cstdint>

#include "lib/option.hpp"
#include "lib/ref.hpp"
#include "memory/core/memory_attributes.hpp"
#include "memory/core/memory_error.hpp"
#include "memory/core/page.hpp"
#include "memory/core/range.hpp"

namespace kernel::memory {

    /**
     * @brief Origine du contenu d'une zone.
     *
     * L'abstraction existe des maintenant, meme si deux formes seulement sont
     * honorees : c'est elle qui permettra d'ajouter les fichiers projetes et
     * l'eviction sans toucher au gestionnaire de fautes.
     */
    enum class BackingKind : std::uint8_t {
        /// Pages remises a zero, fabriquees a la demande.
        Anonymous,
        /// Plage physique imposee : MMIO, framebuffer, tampon DMA.
        Physical,
        /// Partagee entre plusieurs espaces d'adressage.
        Shared,
        /// Partagee en lecture, dupliquee a la premiere ecriture (jalon 6).
        CopyOnWrite,
        /// Contenu d'un fichier (jalon 6).
        File,
    };

    struct MemoryBacking {
        BackingKind kind = BackingKind::Anonymous;

        /// Adresse physique de depart, pour BackingKind::Physical.
        PhysicalAddress physical{};

        [[nodiscard]] static MemoryBacking Anonymous() {
            return MemoryBacking{BackingKind::Anonymous, PhysicalAddress{}};
        }

        [[nodiscard]] static MemoryBacking Fixed(PhysicalAddress address) {
            return MemoryBacking{BackingKind::Physical, address};
        }
    };

    /// Proprietes d'une zone, au-dela de ses droits d'acces.
    enum class VmaFlag : std::uint16_t {
        None = 0,
        /// La zone ne doit jamais etre deplacee ni redimensionnee.
        Fixed = 1u << 0,
        /// Aucune page ne doit y etre mappee : toute reference doit fauter.
        /// Sert a intercaler des pages de garde autour des piles.
        Guard = 1u << 1,
        /// Les pages sont mappees des la creation, et non a la premiere faute.
        Populated = 1u << 2,
    };

    [[nodiscard]] constexpr VmaFlag operator|(VmaFlag left, VmaFlag right) {
        return static_cast<VmaFlag>(static_cast<std::uint16_t>(left) |
                                    static_cast<std::uint16_t>(right));
    }

    [[nodiscard]] constexpr bool Has(VmaFlag set, VmaFlag flag) {
        return (static_cast<std::uint16_t>(set) & static_cast<std::uint16_t>(flag)) != 0;
    }

    /**
     * @brief Une plage virtuelle et tout ce qu'on en sait.
     *
     * Invariants : la plage est non vide et alignee sur une page ; deux zones
     * d'un meme espace ne se recouvrent jamais.
     */
    struct VirtualMemoryArea {
        VirtualRange     range{};
        MemoryAttributes attributes{};
        MemoryBacking    backing{};
        VmaFlag          flags = VmaFlag::None;

        /// Nom court, pour les diagnostics. Ne possede pas la chaine.
        const char* label = "";

        [[nodiscard]] bool Contains(VirtualAddress address) const {
            return range.Contains(address);
        }

        [[nodiscard]] bool IsGuard() const { return Has(flags, VmaFlag::Guard); }
    };

    /**
     * @brief Table de zones a capacite fixe, triee par adresse de debut.
     *
     * Propriete : la table possede ses entrees ; elles vivent aussi longtemps
     * qu'elle. Les pages qu'elles decrivent, en revanche, ne lui appartiennent
     * pas — c'est l'espace d'adressage qui les mappe et les libere.
     *
     * Garanties SMP : aucune. Le verrouillage appartient a l'espace
     * d'adressage, qui seul sait quelles operations doivent etre atomiques.
     */
    template <std::size_t Capacity>
    class StaticVmaTable {
    public:
        static constexpr std::size_t CAPACITY = Capacity;

        constexpr StaticVmaTable() = default;

        [[nodiscard]] std::size_t Count() const { return m_count; }
        [[nodiscard]] bool IsFull() const { return m_count >= Capacity; }

        [[nodiscard]] const VirtualMemoryArea& At(std::size_t index) const {
            return m_areas[index];
        }

        [[nodiscard]] VirtualMemoryArea& At(std::size_t index) { return m_areas[index]; }

        /**
         * @brief Insere une zone en preservant l'ordre.
         *
         * @returns AlreadyMapped si elle recouvre une zone existante, NoSpace si
         *          la table est pleine.
         */
        MemoryStatus Insert(const VirtualMemoryArea& area) {
            if (area.range.IsEmpty()) {
                return lib::Err(MemoryError::InvalidRange);
            }
            if (m_count >= Capacity) {
                return lib::Err(MemoryError::NoSpace);
            }

            const std::size_t position = LowerBound(area.range.Start());

            // Le recouvrement ne peut concerner que la zone qui precede et celle
            // qui suit : la table etant triee et sans chevauchement, toute autre
            // est trop loin.
            if (position > 0 && m_areas[position - 1].range.Overlaps(area.range)) {
                return lib::Err(MemoryError::AlreadyMapped);
            }
            if (position < m_count && m_areas[position].range.Overlaps(area.range)) {
                return lib::Err(MemoryError::AlreadyMapped);
            }

            for (std::size_t index = m_count; index > position; --index) {
                m_areas[index] = m_areas[index - 1];
            }
            m_areas[position] = area;
            ++m_count;
            return {};
        }

        /// Retire la zone commencant exactement a cette adresse.
        MemoryStatus Remove(VirtualAddress start) {
            const std::size_t position = LowerBound(start);
            if (position >= m_count || m_areas[position].range.Start() != start) {
                return lib::Err(MemoryError::NotMapped);
            }

            for (std::size_t index = position; index + 1 < m_count; ++index) {
                m_areas[index] = m_areas[index + 1];
            }
            --m_count;
            return {};
        }

        /// Zone contenant l'adresse, s'il y en a une.
        [[nodiscard]] lib::Option<lib::RefMut<VirtualMemoryArea>> Find(
            VirtualAddress address) {
            const std::size_t position = LowerBound(address);

            // LowerBound rend la premiere zone commencant *apres* l'adresse :
            // celle qui pourrait la contenir est donc la precedente.
            if (position > 0 && m_areas[position - 1].Contains(address)) {
                return lib::Some{lib::RefMut<VirtualMemoryArea>{m_areas[position - 1]}};
            }
            if (position < m_count && m_areas[position].Contains(address)) {
                return lib::Some{lib::RefMut<VirtualMemoryArea>{m_areas[position]}};
            }
            return lib::NONE;
        }

        /// `true` si la plage ne recouvre aucune zone existante.
        [[nodiscard]] bool IsFree(VirtualRange range) const {
            for (std::size_t index = 0; index < m_count; ++index) {
                if (m_areas[index].range.Overlaps(range)) {
                    return false;
                }
            }
            return true;
        }

        /**
         * @brief Cherche un trou libre d'au moins `length` octets.
         *
         * @param window    Plage a l'interieur de laquelle chercher.
         * @param alignment Alignement exige du debut.
         *
         * La recherche part du bas et rend le premier trou convenable. Une
         * politique differente — le plus petit trou suffisant, pour limiter la
         * fragmentation — se substituerait ici sans rien changer d'autre.
         */
        [[nodiscard]] lib::Option<VirtualRange> FindFreeRange(
            VirtualRange window, std::uint64_t length, std::uint64_t alignment) const {
            if (length == 0 || window.IsEmpty()) {
                return lib::NONE;
            }

            VirtualAddress cursor = window.Start().AlignUp(alignment);

            for (std::size_t index = 0; index <= m_count; ++index) {
                // Au-dela de la derniere zone, le trou s'etend jusqu'au bout de
                // la fenetre.
                const VirtualAddress limit =
                    (index < m_count) ? m_areas[index].range.Start() : window.End();

                if (limit > cursor && (limit - cursor) >= length) {
                    return lib::Some{VirtualRange::FromLength(cursor, length)};
                }

                if (index < m_count) {
                    const VirtualAddress next = m_areas[index].range.End();
                    if (next > cursor) {
                        cursor = next.AlignUp(alignment);
                    }
                    if (cursor >= window.End()) {
                        break;
                    }
                }
            }

            return lib::NONE;
        }

        void Clear() { m_count = 0; }

    private:
        /// Index de la premiere zone dont le debut est superieur ou egal a
        /// `address`. Recherche dichotomique : la table est triee.
        [[nodiscard]] std::size_t LowerBound(VirtualAddress address) const {
            std::size_t low  = 0;
            std::size_t high = m_count;

            while (low < high) {
                const std::size_t middle = low + (high - low) / 2;
                if (m_areas[middle].range.Start() < address) {
                    low = middle + 1;
                } else {
                    high = middle;
                }
            }
            return low;
        }

        VirtualMemoryArea m_areas[Capacity]{};
        std::size_t       m_count = 0;
    };

} /* namespace kernel::memory */
