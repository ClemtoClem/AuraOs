#pragma once

/**
 * @brief Operations atomiques.
 *
 * ## Pourquoi ne pas employer std::atomic
 *
 * Le noyau compile en -nostdinc++ : la libstdc++ de l'hote n'est pas
 * utilisable. Mais l'essentiel de std::atomic n'est de toute facon pas une
 * bibliotheque — c'est le compilateur qui emet les instructions, a travers les
 * builtins __atomic_*. Cette classe n'en est qu'une facade typee.
 *
 * ## Verrouillage materiel obligatoire
 *
 * Un std::atomic hote peut, pour un type trop large, retomber sur un verrou
 * cache. Un noyau ne peut pas se le permettre : une telle operation employee
 * dans un gestionnaire d'interruption s'auto-bloquerait. Chaque instanciation
 * verifie donc a la compilation que l'architecture sait traiter le type
 * atomiquement, et refuse la compilation sinon.
 */

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace kernel::memory {

    /**
     * @brief Contraintes d'ordonnancement entre acces memoire.
     *
     * Les valeurs sont celles des builtins du compilateur, ce qui evite toute
     * table de correspondance.
     */
    enum class MemoryOrder : int {
        /// Aucune garantie d'ordre : seule l'atomicite est assuree. Suffit aux
        /// compteurs statistiques, jamais a une prise de verrou.
        Relaxed = __ATOMIC_RELAXED,

        /// Rien de ce qui suit ne peut remonter avant cette lecture. C'est
        /// l'ordre d'une prise de verrou.
        Acquire = __ATOMIC_ACQUIRE,

        /// Rien de ce qui precede ne peut descendre apres cette ecriture. C'est
        /// l'ordre d'une liberation de verrou.
        Release = __ATOMIC_RELEASE,

        /// Les deux a la fois, pour une lecture-modification-ecriture.
        AcquireRelease = __ATOMIC_ACQ_REL,

        /// Ordre total unique observe par tous les coeurs. Le plus couteux ;
        /// c'est la valeur par defaut, faute de raison de faire plus fin.
        Sequential = __ATOMIC_SEQ_CST,
    };

    /**
     * @brief Valeur manipulable atomiquement par plusieurs coeurs.
     *
     * Invariants : l'objet ne doit jamais etre copie — deux copies seraient deux
     * emplacements distincts, ce qui ruinerait l'exclusion. La copie et le
     * deplacement sont donc supprimes.
     *
     * Garanties SMP : toutes les operations sont sures entre coeurs et vis-a-vis
     * des interruptions, sans verrou.
     */
    template <typename T>
    class Atomic {
        static_assert(std::is_integral_v<T> || std::is_pointer_v<T>,
                      "Atomic ne porte que des entiers et des pointeurs.");
        static_assert(__atomic_always_lock_free(sizeof(T), nullptr),
                      "Ce type n'est pas atomique sans verrou sur cette architecture : "
                      "l'employer dans un gestionnaire d'interruption bloquerait le coeur.");

    public:
        using ValueType = T;

        constexpr Atomic() = default;
        constexpr explicit Atomic(T initial) : m_value(initial) {}

        Atomic(const Atomic&)            = delete;
        Atomic& operator=(const Atomic&) = delete;

        [[nodiscard]] T Load(MemoryOrder order = MemoryOrder::Sequential) const {
            return __atomic_load_n(&m_value, static_cast<int>(order));
        }

        void Store(T value, MemoryOrder order = MemoryOrder::Sequential) {
            __atomic_store_n(&m_value, value, static_cast<int>(order));
        }

        /// Ecrit `value` et renvoie l'ancienne valeur.
        [[nodiscard]] T Exchange(T value, MemoryOrder order = MemoryOrder::Sequential) {
            return __atomic_exchange_n(&m_value, value, static_cast<int>(order));
        }

        /**
         * @brief Remplace la valeur si elle vaut encore `expected`.
         *
         * @param expected Valeur attendue ; mise a jour avec la valeur reelle en
         *                 cas d'echec, ce qui permet de reboucler sans relire.
         * @returns `true` si l'echange a eu lieu.
         *
         * La forme « faible » peut echouer spuriousement sur les architectures a
         * paire load-linked / store-conditional — AArch64 et RISC-V — mais s'y
         * compile en une boucle plus courte. Elle convient des lors que
         * l'appelant reboucle de toute facon.
         */
        [[nodiscard]] bool CompareExchangeWeak(
            T& expected, T desired,
            MemoryOrder success = MemoryOrder::Sequential,
            MemoryOrder failure = MemoryOrder::Sequential) {
            return __atomic_compare_exchange_n(&m_value, &expected, desired, true,
                                               static_cast<int>(success),
                                               static_cast<int>(failure));
        }

        /// Comme CompareExchangeWeak, mais sans echec spurieux.
        [[nodiscard]] bool CompareExchangeStrong(
            T& expected, T desired,
            MemoryOrder success = MemoryOrder::Sequential,
            MemoryOrder failure = MemoryOrder::Sequential) {
            return __atomic_compare_exchange_n(&m_value, &expected, desired, false,
                                               static_cast<int>(success),
                                               static_cast<int>(failure));
        }

        // --- Arithmetique : renvoient toutes la valeur *precedente* ---

        T FetchAdd(T operand, MemoryOrder order = MemoryOrder::Sequential) {
            return __atomic_fetch_add(&m_value, operand, static_cast<int>(order));
        }

        T FetchSub(T operand, MemoryOrder order = MemoryOrder::Sequential) {
            return __atomic_fetch_sub(&m_value, operand, static_cast<int>(order));
        }

        T FetchAnd(T operand, MemoryOrder order = MemoryOrder::Sequential) {
            return __atomic_fetch_and(&m_value, operand, static_cast<int>(order));
        }

        T FetchOr(T operand, MemoryOrder order = MemoryOrder::Sequential) {
            return __atomic_fetch_or(&m_value, operand, static_cast<int>(order));
        }

        T FetchXor(T operand, MemoryOrder order = MemoryOrder::Sequential) {
            return __atomic_fetch_xor(&m_value, operand, static_cast<int>(order));
        }

        // Les operateurs de confort renvoient la valeur *nouvelle*, comme leurs
        // homologues non atomiques.
        T operator++() { return FetchAdd(1) + 1; }
        T operator--() { return FetchSub(1) - 1; }
        T operator++(int) { return FetchAdd(1); }
        T operator--(int) { return FetchSub(1); }

        [[nodiscard]] operator T() const { return Load(); }

    private:
        T m_value{};
    };

    /**
     * @brief Barriere memoire independante de tout objet.
     *
     * Necessaire lorsque l'ordre porte sur des acces ordinaires et non sur une
     * variable atomique — typiquement entre le remplissage d'un descripteur et
     * la publication du pointeur qui le designe.
     */
    inline void Fence(MemoryOrder order = MemoryOrder::Sequential) {
        __atomic_thread_fence(static_cast<int>(order));
    }

} /* namespace kernel::memory */
