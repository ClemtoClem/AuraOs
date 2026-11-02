#pragma once

/**
 * @file current.hpp
 * @brief Point de sélection unique de l'architecture.
 *
 * C'est le SEUL fichier du noyau autorisé à contenir un `#if` d'architecture
 * pour la mémoire. Tout le reste du sous-système mémoire s'écrit contre les
 * alias définis ici, jamais contre une architecture nommée.
 *
 * Ajouter une architecture consiste donc à fournir son répertoire
 * `arch/<nom>/` et une branche dans ce fichier — rien d'autre.
 */

#if defined(ARCH_X86_64)

#include "arch/x86_64/memory.hpp"
namespace arch { using Memory = ::x86_64::MemoryLayout; }

#elif defined(ARCH_AARCH64)

#include "arch/aarch64/memory.hpp"
namespace arch { using Memory = ::aarch64::MemoryLayout; }

#elif defined(ARCH_RISCV64)

#include "arch/riscv64/memory.hpp"
namespace arch { using Memory = ::riscv64::MemoryLayout; }

#else
#error "Architecture inconnue : ajouter sa branche dans arch/current.hpp"
#endif