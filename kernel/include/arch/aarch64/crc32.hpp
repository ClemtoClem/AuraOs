#pragma once

/**
 * @file crc32.hpp
 * @brief Accélération du CRC-32C par le jeu d'instructions CRC d'ARMv8[cite: 65].
 *
 * ## Le jeu
 *
 * ARMv8-A définit huit instructions CRC : quatre pour le polynôme de l'IEEE
 * 802.3 (`crc32b/h/w/x`) et quatre pour celui de Castagnoli (`crc32cb/h/w/x`)[cite: 65].
 * C'est la seule des trois architectures à savoir faire les deux — d'où le
 * choix des secondes, seules à s'accorder avec le SSE 4.2 du x86_64[cite: 65].
 *
 * L'ACLE — *ARM C Language Extensions* — les expose sous forme d'intrinsèques
 * dans `<arm_acle.h>`, un en-tête fourni par le **compilateur** et non par une
 * bibliothèque C : il reste donc disponible en freestanding, où `-nostdinc++`
 * a écarté tout le reste[cite: 65].
 *
 * ## Facultatives jusqu'à ARMv8.1
 *
 * Le jeu n'est obligatoire qu'à partir d'ARMv8.1[cite: 65]. Sur ARMv8.0 il est optionnel,
 * et `ID_AA64ISAR0_EL1.CRC32` dit s'il est là[cite: 65]. Le noyau compile donc pour la
 * base commune, et n'active l'extension que sur la fonction qui en a besoin,
 * par `__attribute__((target("crc")))` : le reste du fichier — et du noyau —
 * continue de ne produire que des instructions du socle[cite: 65].
 *
 * Les instructions CRC n'emploient que des registres généraux : elles ne
 * heurtent pas le `-mgeneral-regs-only` du noyau, qui interdit le SIMD faute de
 * sauver son état à la commutation[cite: 65].
 */

#include <cstddef>
#include <cstdint>

#include <arm_acle.h>

#include "arch/aarch64/arch_registers.hpp"

namespace aarch64 {

    class Crc32 {
    public:
        /**
         * @brief Le processeur possède-t-il le jeu CRC ?
         *
         * `ID_AA64ISAR0_EL1`, bits 19 à 16 : 0 signifie absent, 1 présent[cite: 65]. Le
         * registre est lisible depuis EL1, où le noyau s'exécute[cite: 65].
         */
        [[nodiscard]] static bool IsAvailable() {
            const std::uint64_t features = AARCH64_READ_SYSREG("id_aa64isar0_el1");

            constexpr std::uint64_t CRC32_SHIFT = 16;
            constexpr std::uint64_t CRC32_MASK  = 0xF;

            return ((features >> CRC32_SHIFT) & CRC32_MASK) != 0;
        }

        [[nodiscard]] static const char* Name() { return "ARMv8 CRC (crc32c*)"; }

        [[gnu::target("+crc")]] [[nodiscard]] static std::uint32_t Update(
            std::uint32_t crc, const std::uint8_t* data, std::size_t length) {
            // Huit octets par instruction tant que le tampon le permet.
            while (length >= sizeof(std::uint64_t)) {
                std::uint64_t chunk = 0;

                // `memcpy` plutôt qu'un déréférencement : le tampon n'a aucune
                // raison d'être aligné, et `-mstrict-align` interdit au
                // processeur les accès non alignés que le compilateur émettrait
                // sinon volontiers[cite: 65].
                __builtin_memcpy(&chunk, data, sizeof(chunk));
                crc = __crc32cd(crc, chunk);

                data += sizeof(std::uint64_t);
                length -= sizeof(std::uint64_t);
            }

            while (length != 0) {
                crc = __crc32cb(crc, *data);

                ++data;
                --length;
            }

            return crc;
        }
    };

} /* namespace aarch64 */