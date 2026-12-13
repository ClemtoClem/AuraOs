#pragma once

/**
 * @brief Rupture de contrat.
 *
 * Le noyau est compile en -fno-exceptions : un acces invalide — la valeur d'un
 * Option vide, l'erreur d'un Result reussi — ne peut pas etre signale par une
 * exception. Il ne peut pas non plus etre ignore : continuer reviendrait a lire
 * de la memoire non initialisee.
 *
 * Ce fichier existe pour que lib/ n'ait pas a inclure kernel/panic.hpp, qui
 * traine derriere lui toute la HAL des interruptions.
 */

namespace aura::kernel::lib {

    /**
     * @brief Arrete definitivement le noyau apres avoir affiche le contrat viole.
     * @param what Description du contrat, en clair.
     */
    [[noreturn]] void ContractViolation(const char* what, const char* file, int line);

} /* namespace aura::kernel::lib */

/// Verifie un contrat ; interrompt le noyau s'il est rompu.
#define KERNEL_REQUIRE(condition_, what_)                                      \
    do {                                                                       \
        if (!(condition_)) {                                                   \
            aura::kernel::lib::ContractViolation((what_), __FILE__, __LINE__);     \
        }                                                                      \
    } while (false)
