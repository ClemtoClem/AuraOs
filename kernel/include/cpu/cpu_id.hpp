#pragma once

/**
 * @file cpu_id.hpp
 * @brief Identité logique d'un processeur.
 *
 * ## Pourquoi ne pas employer directement l'identifiant matériel
 *
 * Chaque architecture nomme ses cœurs à sa façon, et aucune ne garantit une
 * numérotation continue :
 *
 * ```text
 * x86_64  : APIC ID    0, 2, 4, 8      (un par thread matériel, avec des trous)
 * AArch64 : MPIDR      affinité hiérarchique, 0x0, 0x1, 0x100, 0x101
 * RISC-V  : hart ID    0, 1, 4, 7      (le hart 0 peut être un cœur de service)
 * ```
 *
 * Employer ces valeurs comme indices de tableau reviendrait à écrire hors bornes
 * à la première machine dont les identifiants ne commencent pas à zéro[cite: 56]. Le noyau
 * les traduit donc une fois pour toutes, à l'amorçage, en identifiants logiques
 * denses `0..Count()-1` : c'est CpuId, et c'est le seul identifiant que les
 * couches génériques manipulent[cite: 56].
 *
 * Le sens de traduction inverse — du CpuId vers l'identifiant matériel, dont les
 * backends ont besoin pour s'adresser à un cœur — passe par CpuTopology[cite: 56].
 */

#include <cstddef>
#include <cstdint>

namespace kernel {

    /**
     * @brief Identifiant logique dense d'un processeur.
     *
     * Invariants : une valeur valide est strictement inférieure au nombre de
     * processeurs déclarés[cite: 56]. Le cœur d'amorçage porte toujours CpuId(0), quel
     * que soit son identifiant matériel — le noyau démarre donc sur le cœur
     * zéro par construction, et non par chance[cite: 56].
     */
    class CpuId {
    public:
        using ValueType = std::uint32_t;

        /// Valeur réservée signalant « aucun processeur ».
        static constexpr ValueType INVALID = 0xFFFF'FFFFu;

        /// Construit un identifiant invalide : il faut une valeur explicite[cite: 56].
        constexpr CpuId() = default;
        constexpr explicit CpuId(ValueType value) : m_value(value) {}

        [[nodiscard]] constexpr ValueType Value() const { return m_value; }
        [[nodiscard]] constexpr bool      IsValid() const { return m_value != INVALID; }

        /// Conversion vers un indice de tableau. Précondition : IsValid().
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

    /// Le cœur d'amorçage, par construction de la table de topologie[cite: 56].
    inline constexpr CpuId BOOT_CPU{0};

    /**
     * @brief Identifiant que le matériel donne au cœur.
     *
     * Type distinct de CpuId précisément pour que le compilateur refuse de
     * confondre les deux : passer un hart ID là où un CpuId est attendu est
     * l'erreur que toute cette section vise à rendre impossible[cite: 56].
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