#pragma once

/**
 * @brief Identite logique d'un processeur.
 *
 * ## Pourquoi ne pas employer directement l'identifiant materiel
 *
 * Chaque architecture nomme ses coeurs a sa facon, et aucune ne garantit une
 * numerotation continue :
 *
 * ```text
 * x86_64  : APIC ID    0, 2, 4, 8      (un par thread materiel, avec des trous)
 * AArch64 : MPIDR      affinite hierarchique, 0x0, 0x1, 0x100, 0x101
 * RISC-V  : hart ID    0, 1, 4, 7      (le hart 0 peut etre un coeur de service)
 * ```
 *
 * Employer ces valeurs comme indices de tableau reviendrait a ecrire hors bornes
 * a la premiere machine dont les identifiants ne commencent pas a zero. Le noyau
 * les traduit donc une fois pour toutes, a l'amorcage, en identifiants logiques
 * denses `0..Count()-1` : c'est CpuId, et c'est le seul identifiant que les
 * couches generiques manipulent.
 *
 * Le sens de traduction inverse — du CpuId vers l'identifiant materiel, dont les
 * backends ont besoin pour s'adresser a un coeur — passe par CpuTopology.
 */

#include <cstddef>
#include <cstdint>

namespace kernel {

    /**
     * @brief Identifiant logique dense d'un processeur.
     *
     * Invariants : une valeur valide est strictement inferieure au nombre de
     * processeurs declares. Le coeur d'amorcage porte toujours CpuId(0), quel
     * que soit son identifiant materiel — le noyau demarre donc sur le coeur
     * zero par construction, et non par chance.
     */
    class CpuId {
    public:
        using ValueType = std::uint32_t;

        /// Valeur reservee signalant « aucun processeur ».
        static constexpr ValueType INVALID = 0xFFFF'FFFFu;

        /// Construit un identifiant invalide : il faut une valeur explicite.
        constexpr CpuId() = default;
        constexpr explicit CpuId(ValueType value) : m_value(value) {}

        [[nodiscard]] constexpr ValueType Value() const { return m_value; }
        [[nodiscard]] constexpr bool      IsValid() const { return m_value != INVALID; }

        /// Conversion vers un indice de tableau. Precondition : IsValid().
        [[nodiscard]] constexpr std::size_t Index() const {
            return static_cast<std::size_t>(m_value);
        }

        friend constexpr bool operator==(CpuId left, CpuId right) {
            return left.m_value == right.m_value;
        }
        friend constexpr bool operator!=(CpuId left, CpuId right) {
            return left.m_value != right.m_value;
        }
        friend constexpr bool operator<(CpuId left, CpuId right) {
            return left.m_value < right.m_value;
        }

    private:
        ValueType m_value = INVALID;
    };

    /// Le coeur d'amorcage, par construction de la table de topologie.
    inline constexpr CpuId BOOT_CPU{0};

    /**
     * @brief Identifiant que le materiel donne au coeur.
     *
     * Type distinct de CpuId precisement pour que le compilateur refuse de
     * confondre les deux : passer un hart ID la ou un CpuId est attendu est
     * l'erreur que toute cette section vise a rendre impossible.
     */
    class HardwareCpuId {
    public:
        using ValueType = std::uint64_t;

        constexpr HardwareCpuId() = default;
        constexpr explicit HardwareCpuId(ValueType value) : m_value(value) {}

        [[nodiscard]] constexpr ValueType Value() const { return m_value; }

        friend constexpr bool operator==(HardwareCpuId left, HardwareCpuId right) {
            return left.m_value == right.m_value;
        }
        friend constexpr bool operator!=(HardwareCpuId left, HardwareCpuId right) {
            return left.m_value != right.m_value;
        }

    private:
        ValueType m_value = 0;
    };

} /* namespace kernel */
