#pragma once

/**
 * @file current_paging.hpp
 * @brief Sélection du backend de pagination de l'architecture courante.
 *
 * Séparé de `arch/current.hpp` pour une raison de dépendances : les backends de
 * pagination s'appuient sur le gestionnaire de mémoire physique, qui s'appuie
 * lui-même sur `arch/current.hpp` pour ses bornes d'adresse. Les réunir
 * fabriquerait un cycle d'inclusion.
 *
 * C'est, avec `arch/current.hpp`, le seul endroit du sous-système où une
 * architecture est nommée.
 */

#include "memory/vmm/hardware_paging.hpp"

#if defined(ARCH_X86_64)

#include "arch/x86_64/paging.hpp"
namespace arch { using Paging = ::x86_64::Paging; }

#elif defined(ARCH_AARCH64)

#include "arch/aarch64/paging.hpp"
namespace arch { using Paging = ::aarch64::Paging; }

#elif defined(ARCH_RISCV64)

#include "arch/riscv64/paging.hpp"
namespace arch { using Paging = ::riscv64::Paging; }

#else
#error "Architecture inconnue : ajouter sa branche dans arch/current_paging.hpp"
#endif

namespace arch {

    // Le contrat est vérifié ici, une fois pour toutes : un backend incomplet
    // produit une erreur à cet endroit précis, et non une cascade
    // d'instanciations illisibles au premier appel.
    static_assert(aura::kernel::memory::HardwarePaging<Paging>,
                  "Le backend de pagination ne satisfait pas le contrat HardwarePaging.");

}
 // namespace arch