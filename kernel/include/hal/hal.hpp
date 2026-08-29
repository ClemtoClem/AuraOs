#pragma once

/**
 * @brief Point d'entrée des fonctionnalités de la HAL.
 *
 * La HAL (Hardware Abstraction Layer) expose au noyau et a l'OS une API
 * identique quelle que soit l'architecture cible. Chaque architecture fournit
 * sa propre implementation des declarations rassemblees ici, sous
 * kernel/src/arch/<architecture>/.
 *
 * Sequence d'initialisation attendue (voir kernel/main.cpp) :
 *   1. HAL::EarlyInit()   - console de diagnostic + carte memoire
 *   2. HAL::CPU::Init()   - GDT/TSS (x86_64) ou verification d'EL (AArch64)
 *   3. HAL::CPU::InitInterrupts() - IDT / table des vecteurs + controleur
 *   4. HAL::MMU::Init()   - reprise en main des tables de pages du boot
 *   5. HAL::Timer::Init() - source de temps periodique
 */

#include "types.hpp"
#include "boot_info.hpp"
#include "console.hpp"
#include "cpu.hpp"
#include "interrupt.hpp"
#include "io.hpp"
#include "mmu.hpp"
#include "thread.hpp"
#include "timer.hpp"

namespace HAL {

    /**
     * @brief Premiere phase d'initialisation, appelee par kmain avant tout le reste.
     *
     * Met en service la console de diagnostic puis traduit les parametres bruts
     * transmis par le stub de demarrage en une structure BootInfo portable.
     *
     * @param arg0 x86_64 : nombre magique Multiboot2 (0x36D76289). AArch64 : 0.
     * @param arg1 x86_64 : adresse de la structure Multiboot2. AArch64 : adresse du DTB.
     * @returns `false` si le protocole de boot n'a pas ete reconnu ; la console
     *          reste malgre tout utilisable pour rapporter l'erreur.
     */
    bool EarlyInit(std::uint64_t arg0, std::uint64_t arg1);

    /// Bornes de l'image du noyau, definies par le script d'edition de liens.
    extern "C" const char _kernel_start[];
    extern "C" const char _kernel_end[];

} /* namespace HAL */
