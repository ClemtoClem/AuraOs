#pragma once

/**
 * @file types.hpp
 * @brief Vocabulaire de l'ordonnancement : états, priorités, quanta.
 *
 * Ces types ne dépendent de rien — ni du matériel, ni du reste du noyau. Ils
 * sont regroupés ici pour que la politique d'ordonnancement, l'ordonnanceur et
 * les fils puissent les partager sans s'inclure mutuellement.
 */

#include <cstdint>

namespace aura::kernel::sched {

    /**
     * @brief État d'un fil d'exécution.
     *
     * Les six états du §3.4.12 sont retenus, et non les quatre du découpage
     * initial. `Created` et `Sleeping` ne sont pas des raffinements :
     *
     * - `Created` distingue un fil construit d'un fil prêt à s'exécuter. Sans
     *   lui, un fil dont la pile n'est pas encore prête serait indiscernable
     *   d'un fil qui attend son tour, et l'ordonnanceur pourrait l'élire.
     * - `Sleeping` distingue une attente à échéance d'une attente sur événement.
     *   Ce n'est pas ce qui bloque le fil qui diffère, mais **ce qui le
     *   réveille** — une minuterie plutôt qu'un autre fil.
     */
    enum class ThreadState : std::uint8_t {
        // Construit, pile prête, jamais encore mis en file.
        Created,

        // Exécutable, en attente d'un cœur.
        Ready,

        // En cours d'exécution sur un cœur.
        Running,

        // Arrêté jusqu'à ce qu'un événement le réveille.
        Blocked,

        // Arrêté jusqu'à une échéance.
        Sleeping,

        // Terminé ; ses ressources attendent d'être rendues.
        Terminated,
    };

    // Nom lisible d'un état, pour les diagnostics et le shell.
    const char* Describe(ThreadState state);

    /**
     * @brief Priorité d'un fil.
     *
     * Type fort, et non un entier nu : une priorité passée là où un identifiant
     * est attendu ne doit pas compiler. Les valeurs basses sont les plus
     * urgentes, comme dans la plupart des ordonnanceurs — un fil « de priorité 0 »
     * passe devant.
     */
    class Priority {
    public:
        using ValueType = std::uint8_t;

        // Nombre de niveaux distincts. Quatre suffisent tant qu'il n'y a ni
        // temps réel ni classes d'ordonnancement.
        static constexpr ValueType LEVELS = 4;

        constexpr Priority() = default;
        constexpr explicit Priority(ValueType value)
            : m_value(value < LEVELS ? value : static_cast<ValueType>(LEVELS - 1)) {}

        [[nodiscard]] constexpr ValueType   Value() const { return m_value; }
        [[nodiscard]] constexpr std::size_t Index() const {
            return static_cast<std::size_t>(m_value);
        }

        friend constexpr bool operator==(Priority left, Priority right) {
            return left.m_value == right.m_value;
        }
        friend constexpr bool operator<(Priority left, Priority right) {
            return left.m_value < right.m_value;
        }

    private:
        ValueType m_value = 2;
    };

    // La plus urgente : réservée aux fils du noyau qui ne doivent pas attendre.
    inline constexpr Priority PRIORITY_HIGHEST{0};

    // Priorité de service, celle d'un fil ordinaire.
    inline constexpr Priority PRIORITY_NORMAL{2};

    // La moins urgente : celle du fil de repos, qui ne s'exécute que faute de mieux.
    inline constexpr Priority PRIORITY_IDLE{Priority::LEVELS - 1};

    /**
     * @brief Durée d'exécution accordée à un fil avant réexamen, en ticks.
     *
     * Comptée en ticks et non en millisecondes : c'est la minuterie qui décrémente,
     * et une conversion à chaque tick serait payée sur le chemin le plus chaud du
     * système.
     */
    class TimeSlice {
    public:
        constexpr TimeSlice() = default;
        constexpr explicit TimeSlice(std::uint32_t ticks) : m_ticks(ticks) {}

        [[nodiscard]] constexpr std::uint32_t Ticks() const { return m_ticks; }
        [[nodiscard]] constexpr bool
          IsExhausted() const { return m_ticks == 0; }

        // Décrémente d'un tick. @returns `true` si le quantum vient de s'épuiser.
        constexpr bool Consume() {
            if (m_ticks == 0) {
                return false;
            }
            --m_ticks;
            return m_ticks == 0;
        }

    private:
        std::uint32_t m_ticks = 0;
    };

    // Quantum accordé par défaut : dix millisecondes à mille ticks par seconde.
    inline constexpr std::uint32_t DEFAULT_QUANTUM_TICKS = 10;

    /**
     * @brief Ce que la politique conseille à l'ordonnanceur après un tick.
     *
     * Un conseil, et non un ordre : la commutation n'a lieu qu'en un point sûr,
     * jamais au milieu du gestionnaire d'interruption.
     */
    enum class RescheduleHint : std::uint8_t {
        // Rien à faire : le fil courant garde la main.
        Keep,

        // Son quantum est épuisé, ou un fil plus urgent attend.
        Yield,
    };

}
 // namespace aura::kernel::sched