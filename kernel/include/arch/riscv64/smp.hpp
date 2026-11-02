#pragma once

/**
 * @brief Reveil des harts par l'extension HSM du firmware SBI.
 *
 * RISC-V est le cas le plus simple des trois : le firmware en mode machine
 * reste resident et sait demarrer un hart pour nous. Il n'y a ni trampoline a
 * ecrire, ni mode a changer — le hart arrive directement en mode superviseur,
 * a l'adresse demandee, avec `a0 = hartid` et `a1 = opaque`.
 *
 * La pagination, en revanche, est **eteinte** a l'arrivee : `satp` vaut zero.
 * L'adresse d'entree doit donc etre physique. Le noyau s'executant a l'identite,
 * les deux coincident.
 */

#include <cstdint>

#include "cpu/cpu_id.hpp"
#include "memory/core/address.hpp"

namespace riscv64 {

    class Smp {
    public:
        [[nodiscard]] static bool Prepare();

        [[nodiscard]] static bool Start(kernel::HardwareCpuId hardware,
                                        kernel::memory::PhysicalAddress entry,
                                        kernel::memory::VirtualAddress stack_top);

        [[nodiscard]] static kernel::HardwareCpuId CurrentHardwareId();

        [[nodiscard]] static kernel::memory::PhysicalAddress Trampoline();

        // --- Interruptions inter-processeurs ---

        [[nodiscard]] static bool InitialiseIpi();
        static void               SendIpi(kernel::HardwareCpuId target);
    };

} /* namespace riscv64 */
