#pragma once

/**
 * @brief Reveil des cœurs par PSCI.
 *
 * PSCI (« Power State Coordination Interface ») est le service que le firmware
 * ARM rend au noyau pour allumer, eteindre et suspendre les cœurs. Il s'invoque
 * par une instruction d'appel securise — `hvc` ou `smc` selon que le firmware
 * reside en EL2 ou en EL3.
 *
 * **Le conduit ne se devine pas.** Emettre `smc` la ou le firmware attend `hvc`
 * ne produit pas une erreur : l'instruction part vers un niveau d'exception qui
 * n'existe pas, et la machine s'arrete. Le Device Tree le declare dans la
 * propriete `method` du noeud `/psci`, et c'est de la qu'il est lu.
 */

#include <cstdint>

#include "cpu/cpu_id.hpp"
#include "memory/core/address.hpp"

namespace aarch64 {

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

        /// Conduit d'appel declare par le firmware.
        enum class Conduit : std::uint8_t { Unknown, Hvc, Smc };

        /// Renseigne depuis le Device Tree, pendant EarlyInit.
        static void SetConduit(Conduit conduit);
        [[nodiscard]] static Conduit CurrentConduit();
    };

} /* namespace aarch64 */
