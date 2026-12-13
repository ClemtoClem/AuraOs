#pragma once

/**
 * @brief Arret fatal du noyau.
 */

#include "hal/interrupt.hpp"

namespace aura::kernel {

    /**
     * @brief Afficher un message d'erreur fatale puis arreter definitivement le CPU.
     */
    [[noreturn, gnu::format(printf, 1, 2)]]
    void Panic(const char* format, ...);

    /**
     * @brief Variante utilisee par les gestionnaires d'exception : affiche en plus
     *        l'etat du processeur au moment de la faute.
     */
    [[noreturn]]
    void PanicFrame(const char* reason, const HAL::Interrupt::Frame& frame);

} /* namespace aura::kernel */

/// Verification d'invariant : declenche un Panic si `condition` est fausse.
#define KERNEL_ASSERT(condition)                                              \
    do {                                                                      \
        if (!(condition)) {                                                   \
            ::aura::kernel::Panic("Assertion echouee : %s (%s:%d)",                 \
                            #condition, __FILE__, __LINE__);                  \
        }                                                                     \
    } while (false)
