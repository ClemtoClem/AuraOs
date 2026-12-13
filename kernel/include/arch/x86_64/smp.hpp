#pragma once

/**
 * @brief Reveil des cœurs par le Local APIC (INIT-SIPI-SIPI).
 *
 * C'est le plus contraint des trois backends, pour trois raisons materielles
 * qu'aucune abstraction ne peut adoucir :
 *
 * 1. **Le vecteur d'un SIPI est un numero de page sur huit bits.** L'adresse de
 *    demarrage vaut `vecteur << 12` : elle ne peut donc pas depasser le premier
 *    mega-octet, la ou le noyau n'est pas charge. Le trampoline doit y etre
 *    recopie.
 * 2. **Le cœur demarre en mode reel 16 bits**, sans pagination ni GDT. Il faut
 *    refaire tout le chemin de `boot.asm`.
 * 3. **La page basse doit etre executable.** Elle est projetee en
 *    `MemoryType::Device` par l'espace du noyau, donc sans droit d'execution :
 *    il faut la reprojeter avant de s'en servir.
 */

#include <cstdint>

#include "cpu/cpu_id.hpp"
#include "memory/core/address.hpp"

namespace x86_64 {

    class Smp {
    public:
        [[nodiscard]] static bool Prepare();

        [[nodiscard]] static bool Start(aura::kernel::HardwareCpuId hardware,
                                        aura::kernel::memory::PhysicalAddress entry,
                                        aura::kernel::memory::VirtualAddress stack_top);

        [[nodiscard]] static aura::kernel::HardwareCpuId CurrentHardwareId();

        [[nodiscard]] static aura::kernel::memory::PhysicalAddress Trampoline();

        // --- Interruptions inter-processeurs ---

        [[nodiscard]] static bool InitialiseIpi();
        static void               SendIpi(aura::kernel::HardwareCpuId target);

        /// Page basse ou le trampoline est recopie. Doit tenir sous 1 Mio.
        static constexpr std::uint64_t TRAMPOLINE_ADDRESS = 0x8000;
    };

} /* namespace x86_64 */
