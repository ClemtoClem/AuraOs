#pragma once

/**
 * @brief Prise de verrou à durée de vie liée à la portée.
 *
 * Un `Unlock()` oublié sur un chemin d'erreur fige le cœur, et c'est le genre
 * d'oubli qui ne se voit qu'en production. Le garde s'en charge : le verrou est
 * rendu à la sortie de la portée, quel qu'en soit le chemin.
 */

#include <type_traits>
#include <utility>

namespace aura::kernel::memory {

    /**
     * @brief Tient un verrou pour la durée d'une portée.
     *
     * Fonctionne avec tout type offrant Lock() et Unlock() : Spinlock,
     * IrqSpinlock, NullLock. C'est du polymorphisme statique — aucun appel
     * indirect, et le garde disparaît entièrement à l'optimisation.
     */
    template <typename Lockable>
    class LockGuard {
    public:
        explicit LockGuard(Lockable& lockable) : m_lockable(lockable) {
            m_lockable.Lock();
        }

        ~LockGuard() { m_lockable.Unlock(); }

        // Ni copie ni déplacement : deux gardes pour une seule prise
        // relâcheraient le verrou deux fois.
        LockGuard(const LockGuard&)            = delete;
        LockGuard& operator=(const LockGuard&) = delete;
        LockGuard(LockGuard&&)                 = delete;
        LockGuard& operator=(LockGuard&&)      = delete;

    private:
        Lockable& m_lockable;
    };

    // Déduction : LockGuard garde(verrou);
    template <typename Lockable>
    LockGuard(Lockable&) -> LockGuard<Lockable>;

    /**
     * @brief Garde n'ayant pris le verrou que si celui-ci était libre.
     *
     * Utile là où l'échec doit se traduire par un autre chemin plutôt que par
     * une attente : un allocateur qui bascule sur sa réserve globale quand son
     * cache local est en cours de remplissage, par exemple.
     */
    template <typename Lockable>
    class TryLockGuard {
    public:
        explicit TryLockGuard(Lockable& lockable)
            : m_lockable(lockable), m_owned(lockable.TryLock()) {}

        ~TryLockGuard() {
            if (m_owned) {
                m_lockable.Unlock();
            }
        }

        TryLockGuard(const TryLockGuard&)            = delete;
        TryLockGuard& operator=(const TryLockGuard&) = delete;

        // `true` si le verrou a effectivement été pris.
        [[nodiscard]] bool Owns() const { return m_owned; }
        explicit operator bool() const { return m_owned; }

    private:
        Lockable& m_lockable;
        bool
      m_owned;
    };

    template <typename Lockable>
    TryLockGuard(Lockable&) -> TryLockGuard<Lockable>;

} /* namespace aura::kernel::memory */