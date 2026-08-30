#pragma once

/**
 * @brief Point de selection unique de l'architecture.
 *
 * C'est le SEUL fichier du noyau autorise a contenir un `#if` d'architecture
 * pour la memoire. Tout le reste du sous-systeme memoire s'ecrit contre les
 * alias definis ici, jamais contre une architecture nommee.
 *
 * Ajouter une architecture consiste donc a fournir son repertoire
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
