#pragma once

/**
 * @file queue.hpp
 * @brief File d'evenements entre les interruptions et le userland.
 *
 * ## Producteur unique, consommateur unique
 * Les gestionnaires d'interruption sont les seuls producteurs ; le service
 * d'entree du userland est le seul consommateur. Un verrou par interruption
 * ferme la fenetre ou le lecteur serait preempte au milieu de l'avancee de
 * l'indice de lecture.
 *
 * ## Capacite finie, perte comptee
 * Un evenement ne doit jamais allouer : il arrive dans un gestionnaire
 * d'interruption. Si la file est pleine, l'evenement le plus recent est perdu
 * et le compteur `Dropped()` le dit. Ignorer silencieusement la perte ferait
 * croire a un clavier qui repond, et rendre un echec n'aurait aucun sens dans
 * un gestionnaire d'interruption.
 */

#include <cstddef>
#include <cstdint>

#include "input/event.hpp"
#include "memory/sync/spinlock.hpp"

namespace kernel::input {

    inline constexpr std::size_t EVENT_CAPACITY = 64;

    class EventQueue {
    public:
        constexpr EventQueue() = default;

        EventQueue(const EventQueue&)            = delete;
        EventQueue& operator=(const EventQueue&) = delete;

        /// Depuis un gestionnaire d'interruption.
        bool Push(const Event& event);

        /// Depuis le userland. `false` si la file est vide.
        [[nodiscard]] bool Pop(Event& event);

        [[nodiscard]] std::size_t Count() const;
        [[nodiscard]] std::uint64_t Dropped() const;

    private:
        mutable memory::IrqSpinlock m_lock;
        Event m_events[EVENT_CAPACITY]{};
        std::size_t m_head = 0;
        std::size_t m_tail = 0;
        std::size_t m_count = 0;
        std::uint64_t m_dropped = 0;
    };

    /// File globale, celle que les pilotes d'entree alimentent.
    [[nodiscard]] EventQueue& Events();

} /* namespace kernel::input */
