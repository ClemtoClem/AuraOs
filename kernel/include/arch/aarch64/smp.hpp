#pragma once

/**
 * @file smp.hpp
 * @brief Réveil des cœurs par PSCI[cite: 68].
 *
 * PSCI (« Power State Coordination Interface ») est le service que le firmware
 * ARM rend au noyau pour allumer, éteindre et suspendre les cœurs[cite: 68]. Il s'invoque
 * par une instruction d'appel sécurisé — `hvc` ou `smc` selon que le firmware
 * réside en EL2 ou en EL3[cite: 68].
 *
 * **Le conduit ne se devine pas.** Émettre `smc` là où le firmware attend `hvc`
 * ne produit pas une erreur : l'instruction part vers un niveau d'exception qui
 * n'existe pas, et la machine s'arrête[cite: 68]. Le Device Tree le déclare dans la
 * propriété `method` du nœud `/psci`, et c'est de là qu'il est lu[cite: 68].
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

        /// Conduit d'appel déclaré par le firmware[cite: 68].
        enum class Conduit : std::uint8_t { Unknown, Hvc, Smc };

        /// Renseigné depuis le Device Tree, pendant EarlyInit[cite: 68].
        static void SetConduit(Conduit conduit);
        [[nodiscard]] static Conduit CurrentConduit();
    };

} /* namespace aarch64 */