#pragma once

/**
 * @file current_crc32.hpp
 * @brief Sélection du backend d'accélération du CRC-32C.
 *
 * Cinquième point de sélection d'architecture du noyau, après `current.hpp`,
 * `current_paging.hpp`, `current_cache.hpp` et `current_smp.hpp`. Le contrat est
 * vérifié ici, une fois pour toutes.
 *
 * Deux niveaux de choix se superposent, et il vaut la peine de les distinguer :
 * le `#if` ci-dessous choisit **la famille de processeurs** à la compilation,
 * puisqu'une image ne tourne de toute façon que sur l'une d'elles ; et
 * `IsAvailable()` choisit **la génération** à l'exécution, parce qu'une même
 * famille compte des processeurs qui ont le jeu d'instructions et d'autres qui
 * ne l'ont pas.
 */

#include "lib/crc32.hpp"

#if defined(ARCH_X86_64)
#include "arch/x86_64/crc32.hpp"
namespace arch { using Crc32 = ::x86_64::Crc32; }
#elif defined(ARCH_AARCH64)
#include "arch/aarch64/crc32.hpp"
namespace arch { using Crc32 = ::aarch64::Crc32; }
#elif defined(ARCH_RISCV64)
#include "arch/riscv64/crc32.hpp"
namespace arch { using Crc32 = ::riscv64::Crc32; }
#else
#error "Aucun backend de CRC-32 pour cette architecture."
#endif

static_assert(aura::kernel::lib::Crc32Accelerator<arch::Crc32>,
              "Le backend de CRC-32 doit satisfaire le contrat Crc32Accelerator.");
