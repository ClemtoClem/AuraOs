#pragma once

/**
 * @file crc32.hpp
 * @brief Accélération du CRC-32C par l'instruction `crc32` du SSE 4.2.
 *
 * ## L'instruction
 *
 * Introduite avec Nehalem en 2008, `crc32` prend un accumulateur dans un
 * registre général et un opérande de 1, 2, 4 ou 8 octets, et rend l'état mis à
 * jour. Elle **ne connaît qu'un polynôme**, celui de Castagnoli — ce qui a
 * décidé du polynôme de tout le module (voir `lib/crc32.hpp`).
 *
 * Malgré son nom, elle n'appartient au SSE que par son bit de présence : elle
 * n'utilise aucun registre XMM et ne touche pas à l'état SIMD. C'est ce qui la
 * rend utilisable ici, alors que le noyau compile avec `-mno-sse` et ne sauve
 * jamais l'état vectoriel lors d'une commutation.
 *
 * ## Pourquoi de l'assembleur en ligne
 *
 * Les intrinsèques `_mm_crc32_u*` exigent `<nmmintrin.h>` et `-msse4.2` sur
 * l'unité de compilation entière — ce qui autoriserait le compilateur à émettre
 * de vraies instructions SSE ailleurs dans le même fichier, et le noyau n'y
 * survivrait pas. L'assembleur en ligne demande exactement l'instruction voulue
 * et rien de plus.
 */

#include <cstddef>
#include <cstdint>

namespace x86_64 {

    class Crc32 {
    public:
        /**
         * @brief Le processeur possède-t-il le SSE 4.2 ?
         *
         * `CPUID.1:ECX[20]`. La feuille 1 existe sur tout processeur 64 bits :
         * aucune vérification de feuille maximale n'est nécessaire.
         */
        [[nodiscard]] static bool IsAvailable() {
            std::uint32_t eax = 1;
            std::uint32_t ebx = 0;
            std::uint32_t ecx = 0;
            std::uint32_t edx = 0;

            // `cpuid` écrase EBX, que l'ABI réserve à l'appelant en PIC : on le
            // sauve et le restaure à la main plutôt que de le déclarer écrasé.
            asm volatile("xchgq %%rbx, %q1\n\t"
                         "cpuid\n\t"
                         "xchgq %%rbx, %q1"
                         : "+a"(eax), "=&r"(ebx), "+c"(ecx), "=d"(edx));

            constexpr std::uint32_t SSE42 = 1u << 20;
            return (ecx & SSE42) != 0;
        }

        [[nodiscard]] static const char* Name() { return "SSE 4.2 (instruction crc32)"; }

        [[nodiscard]] static std::uint32_t Update(std::uint32_t crc,
                                                  const std::uint8_t* data,
                                                  std::size_t length) {
            // L'accumulateur est tenu sur 64 bits : la forme à huit octets de
            // l'instruction écrit un résultat de 64 bits dont seuls les 32 bits
            // de poids faible portent le CRC. Les manipuler en 32 bits ferait
            // tronquer l'opérande à chaque tour.
            std::uint64_t state = crc;

            // Huit octets par instruction tant que le tampon le permet.
            while (length >= sizeof(std::uint64_t)) {
                std::uint64_t chunk = 0;
                __builtin_memcpy(&chunk, data, sizeof(chunk));

                // `memcpy` plutôt qu'un déréférencement : le tampon n'a aucune
                // raison d'être aligné, et une lecture non alignée par pointeur
                // est un comportement indéfini que le compilateur exploite.
                asm("crc32q %1, %0" : "+r"(state) : "rm"(chunk));

                data += sizeof(std::uint64_t);
                length -= sizeof(std::uint64_t);
            }

            // Le reliquat, octet par octet.
            while (length != 0) {
                const std::uint8_t byte = *data;
                asm("crc32b %1, %0" : "+r"(state) : "rm"(byte));

                ++data;
                --length;
            }

            return static_cast<std::uint32_t>(state);
        }
    };

} /* namespace x86_64 */
