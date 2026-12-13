#pragma once

/**
 * @file inflate.hpp
 * @brief Décompression DEFLATE (RFC 1951) et gzip (RFC 1952).
 *
 * Les polices console des distributions sont livrées en `.psf.gz` : sans ce
 * décodeur il faudrait les décompresser sur l'hôte avant de les copier, ce qui
 * contredit l'idée de « déposer le fichier tel quel ».
 *
 * Le décodeur suit l'algorithme canonique de `puff` (zlib/contrib) : tables de
 * Huffman reconstruites depuis les longueurs de code, décodage bit à bit. Il
 * est lent comparé à zlib mais court, sans état global ni allocation, et ne
 * lit ni n'écrit jamais hors des tampons fournis : toute entrée corrompue ou
 * tronquée produit un échec, pas une faute.
 */

#include <cstddef>
#include <cstdint>

namespace aura::gfx {

    /// Plus grand fichier décompressé accepté (polices, petites ressources).
    inline constexpr std::size_t INFLATE_MAX_OUTPUT = 16u * 1024u * 1024u;

    /**
     * @brief Décompresse un flux DEFLATE brut.
     * @param written Octets produits ; valable seulement en cas de succès.
     * @returns `false` si le flux est invalide, tronqué ou dépasse `capacity`.
     */
    [[nodiscard]] bool Inflate(const std::uint8_t* input, std::size_t input_size,
                               std::uint8_t* output, std::size_t capacity,
                               std::size_t& written);

    /// `true` si `data` commence par l'en-tête gzip (1F 8B 08).
    [[nodiscard]] bool IsGzip(const std::uint8_t* data, std::size_t size);

    /**
     * @brief Décompresse un fichier gzip complet dans un tampon alloué.
     *
     * La taille annoncée par la fin du fichier (ISIZE) dimensionne le tampon ;
     * le CRC-32 et la taille sont vérifiés. L'appelant libère `output` avec
     * `free`.
     */
    [[nodiscard]] bool Gunzip(const std::uint8_t* data, std::size_t size,
                              std::uint8_t*& output, std::size_t& output_size);

    /// CRC-32 IEEE 802.3 (celui de gzip et de PNG, pas le CRC-32C du noyau).
    [[nodiscard]] std::uint32_t Crc32Ieee(const std::uint8_t* data, std::size_t size);

} /* namespace aura::gfx */
