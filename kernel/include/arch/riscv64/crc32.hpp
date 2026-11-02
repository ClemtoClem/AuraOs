#pragma once

/**
 * @file crc32.hpp
 * @brief Accélération du CRC-32C par le `clmul` de l'extension Zbc.
 *
 * ## Ce que RISC-V donne, et ce qu'il ne donne pas
 *
 * Contrairement au x86_64 et à l'ARM, RISC-V n'a **pas d'instruction CRC**.
 * L'extension Zbc — *carry-less multiplication* — offre `clmul`, `clmulh` et
 * `clmulr` : la multiplication sans retenue, c'est-à-dire le produit de deux
 * polynômes sur GF(2). C'est la brique à partir de laquelle un CRC se construit,
 * mais il faut construire.
 *
 * L'avantage est qu'elle n'est liée à aucun polynôme : le même code calcule
 * n'importe quel CRC-32 en changeant deux constantes.
 *
 * ## La réduction de Barrett, en représentation réfléchie
 *
 * Un CRC est un reste de division polynomiale. La division est chère, mais elle
 * se ramène à deux multiplications quand on connaît d'avance le quotient de
 * `x^64` par le polynôme — c'est la réduction de Barrett.
 *
 * Le calcul se fait ici **entièrement en représentation réfléchie**, celle où
 * vit déjà le CRC-32C, sans jamais inverser un mot. C'est possible grâce à
 * l'identité `clmul(rev(u), rev(v)) = rev(clmul(u, v))` : le produit sans
 * retenue commute avec l'inversion de bits, à un décalage près.
 *
 * Pour quatre octets, en notant `s` l'état mêlé aux données :
 *
 * ```text
 *   q   = clmul(s, MU) tronqué à 32 bits
 *   crc = clmul(q, POLY) décalé de 32 bits
 * ```
 *
 * Deux multiplications par mot de quatre octets, là où la table en demandait
 * quatre lectures et quatre décalages.
 *
 * ## Les constantes
 *
 * Elles ne se devinent pas, et une erreur d'un bit donnerait un CRC faux mais
 * parfaitement stable — donc indétectable sans référence. Elles ont été
 * dérivées puis vérifiées contre une implémentation de référence avant d'être
 * écrites ici, et le test `crc32.somme_materielle_egale_la_table` refait cette
 * vérification à chaque démarrage.
 */

#include <cstddef>
#include <cstdint>

namespace riscv64 {

    /**
     * @brief L'extension Zbc est-elle présente sur cette machine ?
     *
     * Définie dans `arch/riscv64/platform.cpp`, à partir de la chaîne
     * `riscv,isa` du Device Tree. Déclarée ici plutôt qu'incluse : `platform.hpp`
     * est un en-tête privé de l'architecture, et ce fichier-ci est atteint depuis
     * le code générique, qui ne voit que l'arbre public.
     */
    [[nodiscard]] bool HasZbc(void);

    class Crc32 {
    public:
        /**
         * @brief Le processeur possède-t-il l'extension Zbc ?
         *
         * RISC-V n'expose aucun registre d'identification des extensions au mode
         * superviseur : la seule source est la chaîne `riscv,isa` que le Device
         * Tree attache à chaque cœur, lue pendant `HAL::EarlyInit`.
         *
         * C'est une différence de fond avec les deux autres architectures, où
         * une instruction suffit à interroger le matériel lui-même.
         */
        [[nodiscard]] static bool IsAvailable() { return HasZbc(); }

        [[nodiscard]] static const char* Name() { return "Zbc (clmul)"; }

        [[nodiscard]] static std::uint32_t Update(std::uint32_t crc,
                                                  const std::uint8_t* data,
                                                  std::size_t length) {
            while (length >= sizeof(std::uint32_t)) {
                std::uint32_t chunk = 0;

                // `memcpy` plutôt qu'un déréférencement : le tampon n'a aucune
                // raison d'être aligné, et RV64 sans Zicclsm ne garantit pas les
                // accès non alignés.
                __builtin_memcpy(&chunk, data, sizeof(chunk));
                crc = Fold(crc ^ chunk);

                data += sizeof(std::uint32_t);
                length -= sizeof(std::uint32_t);
            }

            // Le reliquat : moins de quatre octets, traités un à un par la même
            // réduction sur un mot complété de zéros — ce qui reviendrait à
            // ajouter des octets au message. On repasse donc par le décalage
            // classique, qui reste exact et ne coûte que sur trois octets au plus.
            while (length != 0) {
                crc ^= *data;
                for (int bit = 0; bit < 8; ++bit) {
                    crc = (crc >> 1) ^ (POLYNOMIAL & -static_cast<std::uint32_t>(crc & 1));
                }

                ++data;
                --length;
            }

            return crc;
        }

    private:
        /// CRC-32C sous forme réfléchie, pour le reliquat traité bit à bit.
        static constexpr std::uint32_t POLYNOMIAL = 0x82F6'3B78u;

        /**
         * @brief Quotient de `x^64` par le polynôme, réfléchi sur 33 bits.
         *
         * `floor(x^64 / P)` vaut `0x1'1F91'CAF6` sous forme normale ; réfléchi,
         * il tient sur 32 bits.
         */
        static constexpr std::uint64_t BARRETT_MU = 0xDEA7'13F1ull;

        /**
         * @brief Le polynôme lui-même, terme en `x^32` compris, réfléchi sur 33 bits.
         *
         * Trente-trois bits, donc : le terme de plus haut degré ne disparaît pas
         * ici comme il le fait dans la constante `POLYNOMIAL`, où il est
         * implicite.
         */
        static constexpr std::uint64_t BARRETT_POLY = 0x1'05EC'76F1ull;

        /// Produit sans retenue, 64 bits de poids faible.
        [[nodiscard]] static std::uint64_t ClMul(std::uint64_t left,
                                                 std::uint64_t right) {
            std::uint64_t result = 0;

            // `.option arch,+zbc` autorise l'instruction pour ces quelques
            // lignes seulement : le noyau se compile pour `rv64imac`, et rien
            // d'autre n'a le droit de supposer Zbc présent.
            asm(".option push\n\t"
                ".option arch,+zbc\n\t"
                "clmul %0, %1, %2\n\t"
                ".option pop"
                : "=r"(result)
                : "r"(left), "r"(right));

            return result;
        }

        /// Réduit un mot de 32 bits en un CRC de 32 bits.
        [[nodiscard]] static std::uint32_t Fold(std::uint32_t state) {
            const std::uint64_t quotient = ClMul(state, BARRETT_MU) & 0xFFFF'FFFFull;
            return static_cast<std::uint32_t>(ClMul(quotient, BARRETT_POLY) >> 32);
        }
    };

} /* namespace riscv64 */
