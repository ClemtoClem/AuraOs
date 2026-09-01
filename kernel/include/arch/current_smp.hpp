#pragma once

/**
 * @brief Selection du backend de demarrage multi-cœur.
 *
 * Quatrieme et dernier point de selection d'architecture du noyau, apres
 * `arch/current.hpp`, `current_paging.hpp` et `current_cache.hpp`. Le contrat
 * est verifie ici, une fois pour toutes.
 */

#include "cpu/smp.hpp"

#if defined(ARCH_X86_64)
#include "arch/x86_64/smp.hpp"
namespace arch { using Smp = ::x86_64::Smp; }
#elif defined(ARCH_AARCH64)
#include "arch/aarch64/smp.hpp"
namespace arch { using Smp = ::aarch64::Smp; }
#elif defined(ARCH_RISCV64)
#include "arch/riscv64/smp.hpp"
namespace arch { using Smp = ::riscv64::Smp; }
#else
#error "Aucun backend de demarrage multi-cœur pour cette architecture."
#endif

static_assert(kernel::SmpBackend<arch::Smp>,
              "Le backend de demarrage doit satisfaire le contrat SmpBackend.");
