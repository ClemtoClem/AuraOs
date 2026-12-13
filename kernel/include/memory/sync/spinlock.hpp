#pragma once

/**
 * @brief Verrou par attente active.
 *
 * ## Pourquoi une attente active
 * Un noyau ne peut pas toujours endormir le cœur qui attend : le sous-système
 * mémoire est lui-même sous l'ordonnanceur, et un verrou pris dans un
 * gestionnaire d'interruption ne peut céder la main à personne. Le seul recours
 * est de boucler — mais en bouclant *poliment*.
 *
 * ## Test-and-test-and-set
 * L'attente ne répète pas l'échange atomique : elle se contente de lire. Un
 * échange en boucle prendrait la ligne de cache en propriété exclusive à chaque
 * tour, forçant tous les autres cœurs à se la réarracher — le verrou
 * s'effondre alors dès trois ou quatre concurrents. La lecture, elle, laisse la
 * ligne partagée.
 *
 * L'instruction de pause vient de HAL::CPU::Relax : `pause` sur x86_64, `yield`
 * sur AArch64, le hint "Zihintpause" sur RISC-V. Elle évite au cœur de brasser
 * du vide et, sur les processeurs à hyperthreading, rend le pipeline au jumeau.
 */

#include <cstdint>

#include "hal/cpu.hpp"
#include "lib/contract.hpp"
#include "memory/sync/atomic.hpp"

namespace aura::kernel::memory {

    /**
     * @brief Travail à exécuter pendant qu'un cœur attend un verrou.
     *
     * ## Pourquoi ce crochet existe
     * Un cœur qui attend un verrou le fait les interruptions **masquées**, si
     * le verrou est un IrqSpinlock. Il ne peut donc pas répondre à une
     * interruption inter-processeur — et si le détenteur du verrou attend
     * justement sa réponse, les deux tournent indéfiniment.
     *
     * C'est exactement la situation d'une invalidation de TLB : le cœur A tient
     * le verrou de l'espace d'adressage et attend que B ait invalidé ; B attend
     * ce même verrou, interruptions masquées. Aucun des deux ne cède.
     *
     * Le crochet ferme ce cycle : la boucle d'attente traite les demandes en
     * cours au lieu de seulement patienter. Il est installé par la couche SMP,
     * et vaut nullptr tant qu'un seul cœur s'exécute.
     */
    using SpinHook = void (*)();
    void SetSpinHook(SpinHook hook);

    // Appelée à chaque tour d'attente. Ne fait rien si aucun crochet n'est posé.
    void RunSpinHook();

    /**
     * @brief Verrou non réentrant, sans protection contre les interruptions.
     *
     * Invariants : un cœur qui détient le verrou ne doit pas tenter de le
     * reprendre — il s'auto-bloquerait. Un verrou pris dans un contexte
     * susceptible d'être interrompu par un gestionnaire qui le prend aussi doit
     * être un IrqSpinlock et non celui-ci ; c'est le classique interblocage à un
     * seul cœur.
     *
     * Garanties SMP : sûr, sans allocation, sans dépendance à l'ordonnanceur.
     */
    class Spinlock {
    public:
        constexpr Spinlock() = default;

        Spinlock(const Spinlock&)            = delete;
        Spinlock& operator=(const Spinlock&) = delete;

        void Lock() {
            for (;;) {
                // Une seule tentative d'échange, puis lecture seule tant que le
                // verrou paraît pris : voir la note sur test-and-test-and-set.
                if (m_held.Exchange(1, MemoryOrder::Acquire) == 0) {
                    return;
                }
                while (m_held.Load(MemoryOrder::Relaxed) != 0) {
                    // Attendre ne suffit pas : un cœur qui patiente les
                    // interruptions masquées doit traiter ce qu'on lui demande,
                    // sans quoi il bloque celui qui l'attend. Voir SpinHook.
                    RunSpinHook();
                    HAL::CPU::Relax();
                }
            }
        }

        // Tente la prise sans attendre.
        [[nodiscard]] bool TryLock() {
            // La lecture préalable évite une écriture — donc une invalidation de
            // ligne de cache — quand le verrou est visiblement déjà pris.
            if (m_held.Load(MemoryOrder::Relaxed) != 0) {
                return false;
            }
            return m_held.Exchange(1, MemoryOrder::Acquire) == 0;
        }

        void Unlock() {
            KERNEL_REQUIRE(m_held.Load(MemoryOrder::Relaxed) != 0,
                           "Spinlock::Unlock sur un verrou non tenu");
            // Release : tout ce qui a été écrit sous le verrou devient visible
            // avant que le verrou ne paraisse libre.
            m_held.Store(0, MemoryOrder::Release);
        }

        // État instantané, sans valeur pour décider quoi que ce soit : le verrou
        // peut changer d'état entre la lecture et l'usage. Réservé au diagnostic.
        [[nodiscard]] bool IsHeld() const {
            return m_held.Load(MemoryOrder::Relaxed) != 0;
        }

    private:
        Atomic<std::uint32_t> m_held{0};
    };

    /**
     * @brief Verrou pris avec les interruptions masquées.
     *
     * ## Le problème qu'il résout
     * Un cœur prend un verrou ordinaire ; une interruption survient sur ce même
     * cœur ; son gestionnaire veut le même verrou. Il boucle indéfiniment, en
     * attendant un verrou que seul le code interrompu pourrait rendre. Le cœur
     * est mort, et aucun autre processeur n'est en cause : l'interblocage tient
     * à un seul cœur.
     *
     * Tout verrou susceptible d'être pris depuis un gestionnaire d'interruption
     * doit donc masquer les interruptions pendant qu'il est tenu.
     *
     * ## Restauration exacte
     * L'état précédent est *sauvegardé*, non supposé : démasquer inconditionnellement
     * au relâchement réactiverait les interruptions dans une section critique
     * imbriquée qui les avait volontairement coupées.
     *
     * L'état est rangé dans le verrou lui-même, ce qui est sûr : il n'est écrit
     * qu'entre la prise et le relâchement, donc par son unique détenteur.
     */
    class IrqSpinlock {
    public:
        constexpr IrqSpinlock() = default;

        IrqSpinlock(const IrqSpinlock&)            = delete;
        IrqSpinlock& operator=(const IrqSpinlock&) = delete;

        void Lock() {
            // L'ordre compte : masquer d'abord, prendre ensuite. L'inverse
            // laisserait une fenêtre où une interruption trouverait le verrou
            // déjà pris par le code qu'elle vient d'interrompre.
            const bool were_enabled = HAL::CPU::AreInterruptsEnabled();
            HAL::CPU::DisableInterrupts();

            m_lock.Lock();
            m_were_enabled = were_enabled;
        }

        [[nodiscard]] bool TryLock() {
            const bool were_enabled = HAL::CPU::AreInterruptsEnabled();
            HAL::CPU::DisableInterrupts();

            if (!m_lock.TryLock()) {
                // Échec : l'état d'origine doit être rendu, sinon l'appelant
                // repartirait avec les interruptions masquées à son insu.
                if (were_enabled) {
                    HAL::CPU::EnableInterrupts();
                }
                return false;
            }

            m_were_enabled = were_enabled;
            return true;
        }

        void Unlock() {
            // L'état est relu avant le relâchement : après, le verrou appartient
            // déjà à quelqu'un d'autre, qui aura écrasé le champ.
            const bool were_enabled = m_were_enabled;
            m_lock.Unlock();

            if (were_enabled) {
                HAL::CPU::EnableInterrupts();
            }
        }

        [[nodiscard]] bool IsHeld() const { return m_lock.IsHeld(); }

    private:
        Spinlock m_lock;
        bool
     m_were_enabled = false;
    };

    /**
     * @brief Politique de verrouillage inerte.
     *
     * Les allocateurs sont paramétrés par leur politique de verrouillage (voir
     * la composition décrite au jalon 4). Un allocateur confiné à un seul cœur
     * — cache per-CPU, structure d'amorçage antérieure au démarrage des autres
     * harts — n'a rien à verrouiller : cette politique fait disparaître le coût
     * à la compilation, sans dupliquer le code de l'allocateur.
     */
    class NullLock {
    public:
        constexpr NullLock() = default;

        void Lock() {}
        void Unlock() {}
        [[nodiscard]] bool TryLock() { return true; }
        [[nodiscard]] bool IsHeld() const { return false; }
    };

} /* namespace aura::kernel::memory */