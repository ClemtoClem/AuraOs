#pragma once

/**
 * @brief Verrou par attente active.
 *
 * ## Pourquoi une attente active
 *
 * Un noyau ne peut pas toujours endormir le coeur qui attend : le sous-systeme
 * memoire est lui-meme sous l'ordonnanceur, et un verrou pris dans un
 * gestionnaire d'interruption ne peut ceder la main a personne. Le seul recours
 * est de boucler — mais en boucler *poliment*.
 *
 * ## Test-and-test-and-set
 *
 * L'attente ne repete pas l'echange atomique : elle se contente de lire. Un
 * echange en boucle prendrait la ligne de cache en propriete exclusive a chaque
 * tour, forcant tous les autres coeurs a se la rearracher — le verrou
 * s'effondre alors des trois ou quatre concurrents. La lecture, elle, laisse la
 * ligne partagee.
 *
 * L'instruction de pause vient de HAL::CPU::Relax : `pause` sur x86_64, `yield`
 * sur AArch64, le hint Zihintpause sur RISC-V. Elle evite au coeur de brasser
 * du vide et, sur les processeurs a hyperthreading, rend le pipeline au jumeau.
 */

#include <cstdint>

#include "hal/cpu.hpp"
#include "lib/contract.hpp"
#include "memory/sync/atomic.hpp"

namespace kernel::memory {

    /**
     * @brief Verrou non reentrant, sans protection contre les interruptions.
     *
     * Invariants : un coeur qui detient le verrou ne doit pas tenter de le
     * reprendre — il s'auto-bloquerait. Un verrou pris dans un contexte
     * susceptible d'etre interrompu par un gestionnaire qui le prend aussi doit
     * etre un IrqSpinlock et non celui-ci ; c'est le classique interblocage a un
     * seul coeur.
     *
     * Garanties SMP : sur, sans allocation, sans dependance a l'ordonnanceur.
     */
    class Spinlock {
    public:
        constexpr Spinlock() = default;

        Spinlock(const Spinlock&)            = delete;
        Spinlock& operator=(const Spinlock&) = delete;

        void Lock() {
            for (;;) {
                // Une seule tentative d'echange, puis lecture seule tant que le
                // verrou parait pris : voir la note sur test-and-test-and-set.
                if (m_held.Exchange(1, MemoryOrder::Acquire) == 0) {
                    return;
                }
                while (m_held.Load(MemoryOrder::Relaxed) != 0) {
                    HAL::CPU::Relax();
                }
            }
        }

        /// Tente la prise sans attendre.
        [[nodiscard]] bool TryLock() {
            // La lecture prealable evite une ecriture — donc une invalidation de
            // ligne de cache — quand le verrou est visiblement deja pris.
            if (m_held.Load(MemoryOrder::Relaxed) != 0) {
                return false;
            }
            return m_held.Exchange(1, MemoryOrder::Acquire) == 0;
        }

        void Unlock() {
            KERNEL_REQUIRE(m_held.Load(MemoryOrder::Relaxed) != 0,
                           "Spinlock::Unlock sur un verrou non tenu");
            // Release : tout ce qui a ete ecrit sous le verrou devient visible
            // avant que le verrou ne paraisse libre.
            m_held.Store(0, MemoryOrder::Release);
        }

        /// Etat instantane, sans valeur pour decider quoi que ce soit : le verrou
        /// peut changer d'etat entre la lecture et l'usage. Reserve au diagnostic.
        [[nodiscard]] bool IsHeld() const {
            return m_held.Load(MemoryOrder::Relaxed) != 0;
        }

    private:
        Atomic<std::uint32_t> m_held{0};
    };

    /**
     * @brief Verrou pris avec les interruptions masquees.
     *
     * ## Le probleme qu'il resout
     *
     * Un coeur prend un verrou ordinaire ; une interruption survient sur ce meme
     * coeur ; son gestionnaire veut le meme verrou. Il boucle indefiniment, en
     * attendant un verrou que seul le code interrompu pourrait rendre. Le coeur
     * est mort, et aucun autre processeur n'est en cause : l'interblocage tient
     * a un seul coeur.
     *
     * Tout verrou susceptible d'etre pris depuis un gestionnaire d'interruption
     * doit donc masquer les interruptions pendant qu'il est tenu.
     *
     * ## Restauration exacte
     *
     * L'etat precedent est *sauvegarde*, non suppose : demasquer inconditionnellement
     * au relachement reactiverait les interruptions dans une section critique
     * imbriquee qui les avait volontairement coupees.
     *
     * L'etat est range dans le verrou lui-meme, ce qui est sur : il n'est ecrit
     * qu'entre la prise et le relachement, donc par son unique detenteur.
     */
    class IrqSpinlock {
    public:
        constexpr IrqSpinlock() = default;

        IrqSpinlock(const IrqSpinlock&)            = delete;
        IrqSpinlock& operator=(const IrqSpinlock&) = delete;

        void Lock() {
            // L'ordre compte : masquer d'abord, prendre ensuite. L'inverse
            // laisserait une fenetre ou une interruption trouverait le verrou
            // deja pris par le code qu'elle vient d'interrompre.
            const bool were_enabled = HAL::CPU::AreInterruptsEnabled();
            HAL::CPU::DisableInterrupts();

            m_lock.Lock();
            m_were_enabled = were_enabled;
        }

        [[nodiscard]] bool TryLock() {
            const bool were_enabled = HAL::CPU::AreInterruptsEnabled();
            HAL::CPU::DisableInterrupts();

            if (!m_lock.TryLock()) {
                // Echec : l'etat d'origine doit etre rendu, sinon l'appelant
                // repartirait avec les interruptions masquees a son insu.
                if (were_enabled) {
                    HAL::CPU::EnableInterrupts();
                }
                return false;
            }

            m_were_enabled = were_enabled;
            return true;
        }

        void Unlock() {
            // L'etat est relu avant le relachement : apres, le verrou appartient
            // deja a quelqu'un d'autre, qui aura ecrase le champ.
            const bool were_enabled = m_were_enabled;
            m_lock.Unlock();

            if (were_enabled) {
                HAL::CPU::EnableInterrupts();
            }
        }

        [[nodiscard]] bool IsHeld() const { return m_lock.IsHeld(); }

    private:
        Spinlock m_lock;
        bool     m_were_enabled = false;
    };

    /**
     * @brief Politique de verrouillage inerte.
     *
     * Les allocateurs sont parametres par leur politique de verrouillage (voir
     * la composition decrite au jalon 4). Un allocateur confine a un seul coeur
     * — cache per-CPU, structure d'amorcage anterieure au demarrage des autres
     * harts — n'a rien a verrouiller : cette politique fait disparaitre le cout
     * a la compilation, sans dupliquer le code de l'allocateur.
     */
    class NullLock {
    public:
        constexpr NullLock() = default;

        void Lock() {}
        void Unlock() {}
        [[nodiscard]] bool TryLock() { return true; }
        [[nodiscard]] bool IsHeld() const { return false; }
    };

} /* namespace kernel::memory */
