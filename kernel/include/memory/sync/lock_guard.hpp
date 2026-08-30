#pragma once

/**
 * @brief Prise de verrou a duree de vie liee a la portee.
 *
 * Un `Unlock()` oublie sur un chemin d'erreur fige le coeur, et c'est le genre
 * d'oubli qui ne se voit qu'en production. Le garde s'en charge : le verrou est
 * rendu a la sortie de la portee, quel qu'en soit le chemin.
 */

#include <type_traits>
#include <utility>

namespace kernel::memory {

    /**
     * @brief Tient un verrou pour la duree d'une portee.
     *
     * Fonctionne avec tout type offrant Lock() et Unlock() : Spinlock,
     * IrqSpinlock, NullLock. C'est du polymorphisme statique — aucun appel
     * indirect, et le garde disparait entierement a l'optimisation.
     */
    template <typename Lockable>
    class LockGuard {
    public:
        explicit LockGuard(Lockable& lockable) : m_lockable(lockable) {
            m_lockable.Lock();
        }

        ~LockGuard() { m_lockable.Unlock(); }

        // Ni copie ni deplacement : deux gardes pour une seule prise
        // relacheraient le verrou deux fois.
        LockGuard(const LockGuard&)            = delete;
        LockGuard& operator=(const LockGuard&) = delete;
        LockGuard(LockGuard&&)                 = delete;
        LockGuard& operator=(LockGuard&&)      = delete;

    private:
        Lockable& m_lockable;
    };

    /// Deduction : LockGuard garde(verrou);
    template <typename Lockable>
    LockGuard(Lockable&) -> LockGuard<Lockable>;

    /**
     * @brief Garde n'ayant pris le verrou que si celui-ci etait libre.
     *
     * Utile la ou l'echec doit se traduire par un autre chemin plutot que par
     * une attente : un allocateur qui bascule sur sa reserve globale quand son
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

        /// `true` si le verrou a effectivement ete pris.
        [[nodiscard]] bool Owns() const { return m_owned; }
        explicit operator bool() const { return m_owned; }

    private:
        Lockable& m_lockable;
        bool      m_owned;
    };

    template <typename Lockable>
    TryLockGuard(Lockable&) -> TryLockGuard<Lockable>;

} /* namespace kernel::memory */
