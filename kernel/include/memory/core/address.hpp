#pragma once

/**
 * @brief Types forts d'adresses.
 *
 * ## Pourquoi ne pas se contenter d'un uint64_t
 *
 * Un noyau manipule au moins quatre familles d'adresses — physique, virtuelle,
 * DMA, et virtuelle d'entree-sortie derriere une IOMMU — qui ont toutes la meme
 * representation binaire et aucune signification commune. Les confondre est la
 * source de bogues les plus couteuse d'un gestionnaire memoire, parce que
 * l'erreur ne se voit ni a la compilation ni au premier essai : elle se
 * manifeste bien plus tard, sous forme de corruption.
 *
 * PhysicalAddress et VirtualAddress sont donc des types distincts, sans aucune
 * conversion implicite entre eux ni vers l'entier sous-jacent. Passer de l'un a
 * l'autre exige la traduction explicite du VMM ou une conversion nommee.
 *
 * ## Validite
 *
 * Toute valeur sur 64 bits n'est pas une adresse valide. Les bornes viennent de
 * arch::Memory : 39 bits d'adresse virtuelle en Sv39, 48 sur x86_64 et AArch64,
 * et une exigence de forme canonique sur les trois. Les methodes IsValid() et
 * IsCanonical() permettent de le verifier avant de s'en servir.
 *
 * ## Cout
 *
 * Toutes les operations sont `constexpr` et se reduisent, apres compilation, a
 * l'arithmetique entiere qu'on aurait ecrite a la main.
 */

#include <cstddef>
#include <cstdint>

#include "arch/current.hpp"

namespace kernel::memory {

    // --- Alignement d'entiers ---
    //
    // Les types d'adresse offrent AlignUp et AlignDown en methodes ; ces deux
    // fonctions servent aux *longueurs*, qui ne sont pas des adresses.
    // `alignment` doit etre une puissance de deux.

    [[nodiscard]] constexpr std::uint64_t AlignDown(std::uint64_t value,
                                                    std::uint64_t alignment) {
        return value & ~(alignment - 1);
    }

    [[nodiscard]] constexpr std::uint64_t AlignUp(std::uint64_t value,
                                                  std::uint64_t alignment) {
        return AlignDown(value + alignment - 1, alignment);
    }

    /**
     * @brief Operations communes a toutes les familles d'adresses (CRTP).
     *
     * Le parametre `Derived` sert uniquement a ce que les operations renvoient
     * le type exact de l'appelant : additionner un offset a une adresse physique
     * rend une adresse physique, jamais une adresse virtuelle.
     */
    template <typename Derived>
    class AddressBase {
    public:
        using Raw = std::uint64_t;

        constexpr AddressBase() = default;
        constexpr explicit AddressBase(Raw value) : m_value(value) {}

        /// Valeur brute. Nommee explicitement : aucune conversion implicite.
        [[nodiscard]] constexpr Raw Value() const { return m_value; }

        [[nodiscard]] constexpr bool IsNull() const { return m_value == 0; }

        // --- Deplacement ---

        [[nodiscard]] constexpr Derived operator+(Raw offset) const {
            return Derived{m_value + offset};
        }

        [[nodiscard]] constexpr Derived operator-(Raw offset) const {
            return Derived{m_value - offset};
        }

        /// Distance entre deux adresses de la meme famille.
        [[nodiscard]] constexpr Raw operator-(Derived other) const {
            return m_value - other.Value();
        }

        constexpr Derived& operator+=(Raw offset) {
            m_value += offset;
            return Self();
        }

        constexpr Derived& operator-=(Raw offset) {
            m_value -= offset;
            return Self();
        }

        // --- Alignement ---
        //
        // `alignment` doit etre une puissance de deux. Les appelants du noyau
        // travaillent toujours avec des tailles de page ou des lignes de cache,
        // ce qui est le cas par construction.

        [[nodiscard]] constexpr bool IsAlignedTo(Raw alignment) const {
            return (m_value & (alignment - 1)) == 0;
        }

        [[nodiscard]] constexpr Derived AlignDown(Raw alignment) const {
            return Derived{m_value & ~(alignment - 1)};
        }

        [[nodiscard]] constexpr Derived AlignUp(Raw alignment) const {
            return Derived{(m_value + alignment - 1) & ~(alignment - 1)};
        }

        /// Distance entre l'adresse et le debut du bloc aligne qui la contient.
        [[nodiscard]] constexpr Raw OffsetIn(Raw alignment) const {
            return m_value & (alignment - 1);
        }

        // --- Comparaison ---
        //
        // Ecrites une a une plutot que deduites d'un `operator<=>` : celui-ci
        // exigerait <compare>, absent d'un environnement freestanding.

        [[nodiscard]] constexpr bool operator==(const AddressBase& other) const {
            return m_value == other.m_value;
        }

        [[nodiscard]] constexpr bool operator!=(const AddressBase& other) const {
            return m_value != other.m_value;
        }

        [[nodiscard]] constexpr bool operator<(const AddressBase& other) const {
            return m_value < other.m_value;
        }

        [[nodiscard]] constexpr bool operator<=(const AddressBase& other) const {
            return m_value <= other.m_value;
        }

        [[nodiscard]] constexpr bool operator>(const AddressBase& other) const {
            return m_value > other.m_value;
        }

        [[nodiscard]] constexpr bool operator>=(const AddressBase& other) const {
            return m_value >= other.m_value;
        }

    protected:
        constexpr Derived& Self() { return static_cast<Derived&>(*this); }

        Raw m_value = 0;
    };

    /**
     * @brief Adresse dans l'espace physique, telle que la voit le bus memoire.
     *
     * Invariant : une adresse physique valide tient dans
     * arch::Memory::PHYSICAL_ADDRESS_BITS bits. Les bits au-dela sont reserves
     * et leur presence indique une erreur de calcul, pas une adresse haute.
     */
    class PhysicalAddress : public AddressBase<PhysicalAddress> {
    public:
        using AddressBase::AddressBase;

        /// Nombre de bits significatifs sur cette architecture.
        static constexpr unsigned BITS = arch::Memory::PHYSICAL_ADDRESS_BITS;

        /// Plus grande adresse physique representable.
        static constexpr Raw MAXIMUM =
            (BITS >= 64) ? ~Raw{0} : ((Raw{1} << BITS) - 1);

        [[nodiscard]] constexpr bool IsValid() const { return m_value <= MAXIMUM; }
    };

    /**
     * @brief Adresse dans l'espace virtuel, telle que la voit le coeur apres la MMU.
     *
     * Invariant : une adresse virtuelle valide est *canonique*, c'est-a-dire que
     * ses bits de poids fort recopient le bit VIRTUAL_ADDRESS_BITS - 1. C'est ce
     * qui separe la moitie basse (espace utilisateur) de la moitie haute (espace
     * noyau), et ce qui rend inutilisable tout le milieu de l'espace 64 bits.
     */
    class VirtualAddress : public AddressBase<VirtualAddress> {
    public:
        using AddressBase::AddressBase;

        static constexpr unsigned BITS = arch::Memory::VIRTUAL_ADDRESS_BITS;

        /// Plus grande adresse de la moitie basse (espace utilisateur).
        static constexpr Raw LOW_MAXIMUM = (Raw{1} << (BITS - 1)) - 1;

        /// Plus petite adresse de la moitie haute (espace noyau).
        static constexpr Raw HIGH_MINIMUM = ~LOW_MAXIMUM;

        /**
         * @brief Verifie l'extension de signe exigee par le materiel.
         *
         * Sur les trois architectures ciblees, une adresse non canonique ne
         * produit pas une faute de page ordinaire mais une exception distincte
         * (#GP sur x86_64) : mieux vaut la detecter avant de la transmettre.
         */
        [[nodiscard]] constexpr bool IsCanonical() const {
            if constexpr (!arch::Memory::CANONICAL_ADDRESSING || BITS >= 64) {
                return true;
            } else {
                return m_value <= LOW_MAXIMUM || m_value >= HIGH_MINIMUM;
            }
        }

        [[nodiscard]] constexpr bool IsValid() const { return IsCanonical(); }

        /// `true` si l'adresse appartient a la moitie haute, reservee au noyau.
        [[nodiscard]] constexpr bool IsKernelSpace() const {
            return m_value >= HIGH_MINIMUM;
        }

        [[nodiscard]] constexpr bool IsUserSpace() const {
            return m_value <= LOW_MAXIMUM;
        }

        /**
         * @brief Rend l'adresse canonique en propageant son bit de poids fort.
         *
         * Utile pour construire une adresse noyau a partir d'un decalage calcule,
         * sans avoir a ecrire le masque a la main.
         */
        [[nodiscard]] constexpr VirtualAddress Canonicalise() const {
            if constexpr (!arch::Memory::CANONICAL_ADDRESSING || BITS >= 64) {
                return VirtualAddress{m_value};
            } else {
                // Un decalage arithmetique a gauche puis a droite recopie le bit
                // de signe sur toute la partie haute.
                const auto shift = 64 - BITS;
                const auto signed_value =
                    static_cast<std::int64_t>(m_value << shift) >> shift;
                return VirtualAddress{static_cast<Raw>(signed_value)};
            }
        }
    };

    /**
     * @brief Adresse telle qu'un peripherique la voit sur le bus.
     *
     * Sans IOMMU, elle coincide avec l'adresse physique — mais les deux ne sont
     * pas le meme concept, et les confondre est precisement ce qui rend
     * douloureuse l'arrivee d'une IOMMU. Avec elle, le peripherique voit un
     * espace d'adressage qui lui est propre : la memoire qu'il croit contigue
     * peut etre dispersee, et l'adresse qu'il emet n'a plus aucun rapport avec
     * celle du bus memoire.
     *
     * Certains bus imposent en outre un decalage fixe entre les deux, meme sans
     * IOMMU. Un type distinct rend ces cas representables plutot que subis.
     */
    class DeviceAddress : public AddressBase<DeviceAddress> {
    public:
        using AddressBase::AddressBase;
    };

    /// Litteraux de confort, reserves aux constantes ecrites a la main.
    constexpr PhysicalAddress operator""_phys(unsigned long long value) {
        return PhysicalAddress{static_cast<std::uint64_t>(value)};
    }

    constexpr VirtualAddress operator""_virt(unsigned long long value) {
        return VirtualAddress{static_cast<std::uint64_t>(value)};
    }

} /* namespace kernel::memory */
