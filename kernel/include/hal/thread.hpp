#pragma once

/**
 * @brief Abstraction du contexte materiel d'un fil d'execution.
 *
 * Le modele retenu est celui du *stack switching* : tous les registres devant
 * survivre à un changement de contexte (callee-saved) sont empiles sur la pile
 * du fil sortant, et seul le pointeur de pile est conserve dans le Context.
 * Ce modele est identique sur x86_64 et AArch64, seule la routine assembleur
 * qui empile les registres change.
 */

#include "types.hpp"

namespace HAL::Thread {

    /// Contexte materiel sauvegarde d'un fil d'execution.
    struct Context {
        /// Pointeur de pile du fil, pointant sur son bloc de registres empiles.
        std::uint64_t stack_pointer;

        /// Etat FP/SIMD optionnel. AArch64 l'utilise pour q0..q31, FPCR et FPSR ;
        /// les autres architectures l'ignorent tant que leur ABI n'expose pas
        /// de registres vectoriels au userland.
        alignas(16) std::uint8_t fpu[512]{};
        std::uint64_t fpcr = 0;
        std::uint64_t fpsr = 0;
    };

    /// Point d'entree d'un fil d'execution.
    using Entry = void (*)(void* argument);

    /**
     * @brief Preparer une pile neuve pour qu'un premier SwitchContext y saute.
     *
     * @param context    Contexte a initialiser.
     * @param stack_base Adresse basse de la pile allouee par l'appelant.
     * @param stack_size Taille de la pile en octets (multiple de 16 conseille).
     * @param entry      Fonction executee au premier basculement.
     * @param argument   Valeur passee a `entry`.
     * @returns `false` si la pile est trop petite pour accueillir un contexte.
     */
    bool CreateContext(Context& context, void* stack_base, std::size_t stack_size,
                       Entry entry, void* argument);

    /**
     * @brief Sauvegarder le contexte courant dans `from` et reprendre celui de `to`.
     *
     * Ne revient dans l'appelant que lorsqu'un autre fil bascule a nouveau vers
     * `from`. Les interruptions doivent etre masquees pendant l'appel.
     */
    extern "C" void SwitchContext(Context* from, Context* to);

    /**
     * @brief Basculer vers `to` sans rien sauvegarder (demarrage du premier fil).
     */
    extern "C" [[noreturn]] void StartContext(Context* to);

    /// Taille de pile par defaut d'un fil noyau.
    constexpr std::size_t DEFAULT_STACK_SIZE = 256 * 1024;

} /* namespace HAL::Thread */
