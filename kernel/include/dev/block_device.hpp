#pragma once

/**
 * @file block_device.hpp
 * @brief Un support adressé par blocs : disque, carte, disque en RAM.
 *
 * ## Les quatre décisions de signature
 * 1. **`DeviceError`**, pas `MemoryError` : un secteur illisible n'est pas un
 *    tas épuisé.
 * 2. **Une vue `lib::Span`**, pas un `DmaBuffer` : un disque en mode PIO, un
 *    disque en RAM ou un pilote de test n'ont aucun DMA à programmer. C'est au
 *    pilote de décider s'il fait traverser la vue par un `DmaBuffer`.
 * 3. **`std::uint64_t`** pour un numéro de bloc : deux téraoctets en secteurs
 *    de 512 octets dépassent déjà 32 bits.
 * 4. **Des blocs entiers, seulement.** Aligner à la volée demanderait de lire
 *    le bloc, d'y modifier quelques octets et de le réécrire — c'est-à-dire un
 *    cache de pages, qui n'existe pas.
 *
 * ## Les contrôles sont écrits une fois
 * `ReadBlocks` et `WriteBlocks` ne sont **pas** virtuelles : elles vérifient
 * l'alignement, les bornes et le droit d'écrire, puis confient le transfert
 * validé à `DoRead` / `DoWrite`. Un pilote n'a donc jamais à refaire ces
 * contrôles — et ne peut pas les oublier.
 */

#include <cstdint>

#include "dev/error.hpp"
#include "lib/span.hpp"

namespace aura::kernel::dev {

    class BlockDevice {
    public:
        BlockDevice()                              = default;
        BlockDevice(const BlockDevice&)            = delete;
        BlockDevice& operator=(const BlockDevice&) = delete;

        virtual ~BlockDevice() = default;

        /// Taille d'un bloc en octets. Une puissance de deux, jamais nulle.
        [[nodiscard]] virtual std::uint32_t BlockSize() const = 0;

        /// Nombre de blocs du support.
        [[nodiscard]] virtual std::uint64_t BlockCount() const = 0;

        [[nodiscard]] virtual bool IsReadOnly() const { return false; }

        /// Taille du support en octets.
        [[nodiscard]] std::uint64_t Capacity() const {
            return BlockCount() * BlockSize();
        }

        /**
         * @brief Lit des blocs consécutifs.
         *
         * @param first       Premier bloc lu.
         * @param destination Vue dont la taille est un multiple de `BlockSize`.
         *
         * @returns `Unaligned` si la vue n'est pas faite de blocs entiers,
         *          `OutOfRange` si elle déborde la fin du support. Rien n'est
         *          transféré dans ces deux cas.
         */
        [[nodiscard]] DeviceStatus ReadBlocks(std::uint64_t first, lib::Span<std::uint8_t> destination);

        /// Écrit des blocs consécutifs. Mêmes règles, et `ReadOnly` en plus.
        [[nodiscard]] DeviceStatus WriteBlocks(std::uint64_t first, lib::Span<const std::uint8_t> source);

        /// Vide les caches d'écriture du matériel, s'il en a.
        [[nodiscard]] virtual DeviceStatus Flush() { return {}; }

    protected:
        /**
         * @brief Transfert validé : `count` blocs entiers, tous dans le support.
         *
         * La vue fait exactement `count × BlockSize()` octets.
         */
        [[nodiscard]] virtual DeviceStatus DoRead(std::uint64_t first, std::uint64_t count, lib::Span<std::uint8_t> destination) = 0;

        [[nodiscard]] virtual DeviceStatus DoWrite(std::uint64_t first, std::uint64_t count, lib::Span<const std::uint8_t> source) = 0;

    private:
        /// Contrôles communs. @returns le nombre de blocs visés.
        [[nodiscard]] DeviceResult<std::uint64_t> Validate(std::uint64_t first, std::size_t bytes) const;
    };

} // namespace aura::kernel::dev
