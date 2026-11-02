#pragma once

/**
 * @brief Global Descriptor Table définitive du noyau (interne à l'architecture).
 *
 * La GDT chargée par boot.asm est minimale et vit en .rodata du trampoline :
 * elle ne contient ni segments de données, ni segments utilisateur, ni TSS.
 * Ce module en construit une complète, seule capable de gérer un futur passage
 * en Ring 3 et de fournir une pile dédiée aux doubles fautes.
 */

#include <cstdint>

namespace x86_64::GDT {

    /**
     * @brief Construire et charger la GDT définitive, puis la TSS associée.
     */
    bool Init(void);

    /**
     * @brief Définir la pile Ring 0 utilisée lors d'un retour d'interruption
     *        depuis le Ring 3 (champ RSP0 de la TSS).
     */
    void SetKernelStack(std::uint64_t stack_top);

} // namespace x86_64::GDT
