#pragma once

/**
 * @brief Zones de mémoire virtuelle.
 *
 * ## Ce qu'une VMA décrit
 * Une plage virtuelle *logique* : ses bornes, ses droits, et surtout d'où vient
 * son contenu. Les tables de traduction, elles, ne décrivent que ce qui est
 * mappé à l'instant présent. La différence porte tout le reste du sous-système :
 * c'est parce qu'une VMA existe sans que les pages soient mappées qu'on peut
 * réserver une plage sans consommer de mémoire, et c'est parce qu'elle sait d'où
 * vient son contenu qu'une faute de page peut le fabriquer.
 *
 * ## Structure de recherche
 * Le gestionnaire de fautes interroge la table à chaque faute : la recherche
 * doit rester rapide. Le conteneur est donc un paramètre de l'espace
 * d'adressage, ce qui permettra de passer d'un tableau trié à un arbre
 * d'intervalles sans toucher à AddressSpace.
 *
 * Le tableau trié fourni ici cherche en O(log n) et insère en O(n). Tant qu'un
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
#include "memory/vmm/page_provider.hpp"

namespace aura::kernel::memory {

    class SharedMemory;

    /**
     * @brief Origine du contenu d'une zone.
     *
     * L'abstraction existe dès maintenant, même si deux formes seulement sont
     * honorées : c'est elle qui permettra d'ajouter les fichiers projetés et
     * l'éviction sans toucher au gestionnaire de fautes.
     */
    enum class BackingKind : std::uint8_t {
        // Pages remises à zéro, fabriquées à la demande.
        Anonymous,
        // Plage physique imposée : MMIO, framebuffer, tampon DMA.
        Physical,
        // Trames partagées avec une autre zone, en lecture et en écriture.
        // Une écriture est vue par tous les partageants : c'est l'objet même.
        Shared,
        // Trames partagées en lecture seule, dupliquées à la première écriture.
        CopyOnWrite,
        // Contenu d'un fichier. L'abstraction existe, le système de fichiers
        // n'existe pas : toute tentative rapporte NotSupported.
        File,
    };

    struct MemoryBacking {
        BackingKind kind = BackingKind::Anonymous;

        // Adresse physique de départ, pour BackingKind::Physical.
        PhysicalAddress physical{};
        // Support des trames, pour BackingKind::File. Le sous-système mémoire
        // ne sait pas ce qu'il y a derrière — un fichier aujourd'hui, un
        // périphérique demain : il ne connaît que le contrat.
        PageProvider* provider = nullptr;
        // Décalage, dans le support, du premier octet de la zone.
        std::uint64_t offset = 0;

        // Objet propriétaire des trames, pour BackingKind::Shared.
        SharedMemory* shared = nullptr;

        [[nodiscard]] static MemoryBacking Anonymous() {
            return MemoryBacking{BackingKind::Anonymous, PhysicalAddress{}, nullptr, 0, nullptr};
        }

        [[nodiscard]] static MemoryBacking Fixed(PhysicalAddress address) {
            return MemoryBacking{BackingKind::Physical, address, nullptr, 0, nullptr};
        }

        /**
         * @brief Trames partagées, prêtées par un objet stable.
         *
         * @param memory Objet qui possède les trames. Il doit survivre à la zone.
         * @param offset Décalage du premier octet de la zone, aligné sur une page.
         */
        [[nodiscard]] static MemoryBacking Shared(SharedMemory& memory,
                                                  std::uint64_t offset = 0) {
            return MemoryBacking{BackingKind::Shared, PhysicalAddress{}, nullptr,
                                 offset, &memory};
        }

        [[nodiscard]] static MemoryBacking CopyOnWrite() {
            return MemoryBacking{BackingKind::CopyOnWrite, PhysicalAddress{}, nullptr, 0, nullptr};
        }

        /**
         * @brief Zone projetée sur un support extérieur.
         * 
         * @param provider Source des trames. Doit survivre à la zone.
         * @param offset   Décalage du premier octet de la zone dans le support.
         */
        [[nodiscard]] static MemoryBacking File(PageProvider& provider,
                                                std::uint64_t offset = 0) {
            return MemoryBacking{BackingKind::File, PhysicalAddress{}, &provider, offset, nullptr};
        }

        /**
         * @brief `true` si les trames de la zone lui appartiennent en propre.
         * 
         * C'est la question qui décide du sort des trames au démappage, et la
         * plus facile à se tromper. Une zone anonyme possède les siennes. Une
         * zone partagée ou en Copy-on-Write ne les possède *qu'en partie* : le
         * compteur de références tranche, trame par trame. Une zone à support
         * physique n'en possède aucune.
         */
        [[nodiscard]] constexpr bool OwnsFrames() const {
            // Une zone projetée ne possède pas ses trames : elles appartiennent
            // au fichier, qui survit au démappage. Les rendre à l'allocateur
            // effacerait le fichier sous les autres lecteurs.
            return kind == BackingKind::Anonymous || kind == BackingKind::Shared ||
                   kind == BackingKind::CopyOnWrite;
        }
    };

    // Propriétés d'une zone, au-delà de ses droits d'accès.
    enum class VmaFlag : std::uint16_t {
        None = 0,
        // La zone ne doit jamais être déplacée ni redimensionnée.
        Fixed = 1u << 0,
        // Aucune page ne doit y être mappée : toute référence doit fauter.
        // Sert à intercaler des pages de garde autour des piles.
        Guard = 1u << 1,
        // Les pages sont mappées dès la création, et non à la première faute.
        //
        // Son absence signifie donc *allocation paresseuse* : la zone est
        // déclarée, aucune trame n'est prise, et chaque page n'existe qu'à
        // partir du moment où quelqu'un la touche. C'est ce qui permet de
        // réserver une plage de plusieurs gigaoctets sans consommer un octet.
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
     * Invariants : la plage est non vide et alignée sur une page ; deux zones
     * d'un même espace ne se recouvrent jamais.
     */
    struct VirtualMemoryArea {
        VirtualRange
     range{};
        MemoryAttributes attributes{};
        MemoryBacking
    backing{};
        VmaFlag
          flags = VmaFlag::None;

        // Nom court, pour les diagnostics. Ne possède pas la chaîne.
        const char* label = "";

        [[nodiscard]] bool Contains(VirtualAddress address) const {
            return range.Contains(address);
        }

        [[nodiscard]] bool IsGuard() const { return Has(flags, VmaFlag::Guard); }

        // `true` si la zone doit être entièrement mappée dès sa création.
        [[nodiscard]] bool IsEager() const {
            // Un support physique n'a rien à fabriquer : ses trames existent
            // déjà, et rien ne serait gagné à différer leur mappage.
            return Has(flags, VmaFlag::Populated) ||
                   backing.kind == BackingKind::Physical;
        }

        /**
         * @brief Droits réellement posés dans les tables, qui ne sont pas
         *        toujours ceux que la zone annonce.
         * 
         * Une zone en Copy-on-Write est mappée **en lecture seule**, quels que
         * soient ses droits logiques : c'est le refus d'écriture qui déclenche
         * la duplication. Retirer ce droit des tables sans le retirer de la zone
         * est précisément ce qui distingue les deux notions.
         */
        [[nodiscard]] MemoryAttributes MappingAttributes() const {
            MemoryAttributes mapped = attributes;
            if (backing.kind == BackingKind::CopyOnWrite) {
                mapped.permissions = WithoutWrite(mapped.permissions);
            }
            return mapped;
        }
    };

    /**
     * @brief Table de zones à capacité fixe, triée par adresse de début.
     *
     * Propriété : la table possède ses entrées ; elles vivent aussi longtemps
     * qu'elle. Les pages qu'elles décrivent, en revanche, ne lui appartiennent
     * pas — c'est l'espace d'adressage qui les mappe et les libère.
     *
     * Garanties SMP : aucune. Le verrouillage appartient à l'espace
     * d'adressage, qui seul sait quelles opérations doivent être atomiques.
     *
     * @warning Insert et Remove **décalent les entrées** pour préserver l'ordre :
     *          toute référence ou pointeur obtenu de Find ou de At est invalide
     *          dès la modification suivante. Retenir la zone par valeur, ou la
     *          retrouver après coup.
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
         * @brief Insère une zone en préservant l'ordre.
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

            // Le recouvrement ne peut concerner que la zone qui précède et celle
            // qui suit : la table étant triée et sans chevauchement, toute autre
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

        // Retire la zone commençant exactement à cette adresse.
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

        // Zone contenant l'adresse, s'il y en a une.
        [[nodiscard]] lib::Option<lib::RefMut<VirtualMemoryArea>> Find(
            VirtualAddress address) {
            const std::size_t position = LowerBound(address);

            // LowerBound rend la première zone commençant *après* l'adresse :
            // celle qui pourrait la contenir est donc la précédente.
            if (position > 0 && m_areas[position - 1].Contains(address)) {
                return lib::Some{lib::RefMut<VirtualMemoryArea>{m_areas[position - 1]}};
            }
            if (position < m_count && m_areas[position].Contains(address)) {
                return lib::Some{lib::RefMut<VirtualMemoryArea>{m_areas[position]}};
            }
            return lib::NONE;
        }

        // `true` si la plage ne recouvre aucune zone existante.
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
         * @param window    Plage à l'intérieur de laquelle chercher.
         * @param alignment Alignement exigé du début.
         * 
         * La recherche part du bas et rend le premier trou convenable. Une
         * politique différente — le plus petit trou suffisant, pour limiter la
         * fragmentation — se substituerait ici sans rien changer d'autre.
         */
        [[nodiscard]] lib::Option<VirtualRange> FindFreeRange(
            VirtualRange window, std::uint64_t length, std::uint64_t alignment) const {
            if (length == 0 || window.IsEmpty()) {
                return lib::NONE;
            }

            VirtualAddress cursor = window.Start().AlignUp(alignment);

            for (std::size_t index = 0; index <= m_count; ++index) {
                // Au-delà de la dernière zone, le trou s'étend jusqu'au bout de
                // la fenêtre.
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
        // Index de la première zone dont le début est supérieur ou égal à
        // `address`. Recherche dichotomique : la table est triée.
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
        std::size_t
       m_count = 0;
    };

} /* namespace aura::kernel::memory */