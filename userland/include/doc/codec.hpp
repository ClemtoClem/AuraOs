#pragma once

/**
 * @file codec.hpp
 * @brief Petits codages binaires des formats de document (PDF, .docdb).
 *
 * - zlib (RFC 1950) : ecriture en blocs « stockes » (sans compression, mais
 *   lisibles par tout decodeur : PDF /FlateDecode, zlib, apps-lib) et lecture
 *   complete par `gfx::Inflate`.
 * - Nombres reels IEEE 754 binary64 : le noyau x86_64 est compile sans
 *   virgule flottante, les doubles des fichiers .docdb sont donc codes et
 *   decodes en arithmetique entiere, avec arrondi correct.
 */

#include <cstddef>
#include <cstdint>

#include "lib/string.hpp"

namespace aura::doc {

    [[nodiscard]] std::uint32_t Adler32(const std::uint8_t* data, std::size_t size);

    /// Ajoute a `out` un flux zlib a blocs stockes contenant `data`.
    void ZlibStore(const std::uint8_t* data, std::size_t size, aura::kernel::lib::String& out);

    /**
     * @brief Decompresse un flux zlib dans `output` (capacite `capacity`).
     * @returns faux si l'en-tete, le flux ou la somme Adler-32 sont invalides.
     */
    [[nodiscard]] bool ZlibInflate(const std::uint8_t* data, std::size_t size, std::uint8_t* output,
                                   std::size_t capacity, std::size_t& written);

    /// Bits IEEE 754 du quotient `numerator / denominator` (arrondi au plus proche pair).
    [[nodiscard]] std::uint64_t EncodeReal(std::int64_t numerator, std::int64_t denominator);

    /// round(valeur * scale) d'un double donne par ses bits ; 0 pour NaN, infini
    /// ou sous-normal ; sature a +/- 2^40.
    [[nodiscard]] std::int64_t DecodeReal(std::uint64_t bits, std::int64_t scale);

} /* namespace aura::doc */
