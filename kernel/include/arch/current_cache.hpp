#pragma once

/**
 * @file current_cache.hpp
 * @brief Sélection des opérations d'entretien du cache.
 *
 * Troisième et dernier point de sélection d'architecture du sous-système, avec
 * `arch/current.hpp` et `arch/current_paging.hpp`.
 */

#if defined(ARCH_X86_64)

#include "arch/x86_64/cache.hpp"
namespace arch { using Cache = ::x86_64::CacheOps; }

#elif defined(ARCH_AARCH64)

#include "arch/aarch64/cache.hpp"
namespace arch { using Cache = ::aarch64::CacheOps; }

#elif defined(ARCH_RISCV64)

#include "arch/riscv64/cache.hpp"
namespace arch { using Cache = ::riscv64::CacheOps; }

#else
#error "Architecture inconnue : ajouter sa branche dans arch/current_cache.hpp"
#endif