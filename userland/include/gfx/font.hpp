#pragma once

/**
 * @file font.hpp
 * @brief Polices du système : Terminus intégrée, PSF, TrueType et OpenType.
 *
 * Un fichier de police est utilisé **tel quel**, sans conversion préalable sur
 * l'hôte :
 *
 * | Format            | Reconnu par                    | Rendu                      |
 * |-------------------|--------------------------------|----------------------------|
 * | intégrée          | —                              | bitmap 8x16, 12x24, 16x32  |
 * | PSF 1 et 2        | magie 36 04 / 72 B5 4A 86      | bitmap, échelle entière    |
 * | `.psf.gz`         | en-tête gzip (1F 8B)           | décompressé au chargement  |
 * | TrueType `.ttf`   | 00 01 00 00, `true`, `ttcf`    | contours quadratiques (glyf) |
 * | OpenType `.otf`   | `OTTO`                         | contours cubiques (CFF)    |
 *
 * ## Taille d'une police
 * Partout dans le système, la **taille** d'une police est la hauteur de sa
 * ligne en pixels, comme pour une police console. Une police vectorielle est
 * donc mise à l'échelle pour que `ascendante - descendante` occupe exactement
 * `size` pixels : à 16 px, une police TrueType occupe les mêmes lignes que la
 * police 8x16 intégrée et aucune mise en page n'a à changer.
 *
 * ## Rendu
 * Les contours sont aplatis en segments puis remplis avec la règle de
 * l'enroulement non nul, en virgule fixe (le noyau x86_64 est compilé sans
 * SSE) : 16 sous-lignes par pixel, couverture horizontale exacte. Les glyphes
 * rendus sont gardés dans un cache par police. Pas de hinting : le rendu est
 * fidèle au dessin, un peu plus doux qu'avec FreeType aux petites tailles.
 *
 * ## Durée de vie
 * `Font` n'a pas de destructeur, pour pouvoir vivre dans un objet `constinit`
 * sans enregistrement `atexit` (absent sur RISC-V) : `Release()` libère
 * explicitement les données possédées.
 */

#include <cstddef>
#include <cstdint>

#include "lib/text.hpp"

namespace aura::gfx {

    enum class FontFormat : std::uint8_t { Builtin, Psf, TrueType, OpenType };

    enum class FontError : std::uint8_t {
        None,
        NotFound,
        TooLarge,
        OutOfMemory,
        UnknownFormat,
        Corrupt,
        Unsupported,
    };

    [[nodiscard]] const char* Describe(FontError error);
    [[nodiscard]] const char* Describe(FontFormat format);

    /// Plus gros fichier de police accepté.
    inline constexpr std::size_t FONT_MAX_FILE = 16u * 1024u * 1024u;
    /// Bornes de la taille nominale (hauteur de ligne en pixels).
    inline constexpr std::int32_t FONT_MIN_SIZE = 8;
    inline constexpr std::int32_t FONT_MAX_SIZE = 256;

    /// Glyphe bitmap (police intégrée ou PSF) d'au plus 32 pixels de large.
    struct BitmapGlyph {
        /// Rangées en octets, poids fort à gauche (PSF, intégrée 8x16).
        const std::uint8_t* rows = nullptr;
        std::uint32_t row_bytes = 0;
        /// Rangées en `uint16_t` natifs (police intégrée 12x24 et 16x32).
        const std::uint16_t* words = nullptr;
        std::int32_t width = 0;
        std::int32_t height = 0;
        /// Facteur entier appliqué au rendu.
        std::int32_t scale = 1;

        /// Rangée `row`, pixel de gauche au bit 31.
        [[nodiscard]] std::uint32_t Row(std::int32_t row) const;
    };

    /// Glyphe vectoriel rendu : couverture 8 bits, 0 = transparent.
    struct GlyphImage {
        const std::uint8_t* coverage = nullptr;
        std::int32_t width = 0;
        std::int32_t height = 0;
        /// Décalage du bitmap depuis la plume.
        std::int32_t left = 0;
        /// Décalage du bitmap depuis le haut de la ligne.
        std::int32_t top = 0;
    };

    namespace detail {
        struct SfntFace;
        struct GlyphCache;
    } /* namespace detail */

    class Font {
    public:
        constexpr Font() = default;
        Font(const Font&) = delete;
        Font& operator=(const Font&) = delete;

        /// Police Terminus intégrée. Toujours valide, jamais libérée.
        [[nodiscard]] static Font& Builtin();

        /**
         * @brief Charge une police depuis la mémoire.
         * @param owned `data` vient de `malloc` et sera libéré par `Release` ;
         *              sinon il doit survivre à la police (données embarquées).
         *              En cas d'échec, une donnée possédée est libérée aussitôt.
         */
        [[nodiscard]] FontError Load(const std::uint8_t* data, std::size_t size, bool owned);

        /// Lit un fichier du système de fichiers puis le charge.
        [[nodiscard]] FontError LoadFile(aura::kernel::lib::StringView path);

        /// Libère les données possédées ; la police redevient invalide.
        void Release();

        [[nodiscard]] bool IsValid() const { return m_valid; }
        [[nodiscard]] FontFormat Format() const { return m_format; }
        [[nodiscard]] bool IsBitmap() const {
            return m_format == FontFormat::Builtin || m_format == FontFormat::Psf;
        }
        /// Toutes les avances identiques (police console, `isFixedPitch`).
        [[nodiscard]] bool IsMonospace() const { return m_monospace; }
        [[nodiscard]] std::uint32_t GlyphCount() const { return m_glyph_count; }
        /// Hauteur pour laquelle la police est dessinée : celle d'une police
        /// bitmap, 16 pour une police vectorielle.
        [[nodiscard]] std::int32_t NativeHeight() const;

        [[nodiscard]] bool HasGlyph(char32_t codepoint) const;

        /// Hauteur réelle d'une ligne pour la taille nominale `size`.
        [[nodiscard]] std::int32_t LineHeight(std::int32_t size) const;
        /// Ligne de base, depuis le haut de la ligne.
        [[nodiscard]] std::int32_t Baseline(std::int32_t size) const;
        /// Avance horizontale de `codepoint`. Un caractère absent avance comme
        /// son remplaçant.
        [[nodiscard]] std::int32_t Advance(char32_t codepoint, std::int32_t size) const;

        /// Glyphe d'une police bitmap ; '?' si le caractère est absent.
        [[nodiscard]] bool Bitmap(char32_t codepoint, std::int32_t size, BitmapGlyph& glyph) const;

        /**
         * @brief Glyphe vectoriel rendu, mis en cache.
         *
         * L'image reste valable jusqu'au prochain appel sur cette police :
         * l'appelant sérialise les accès (voir gfx/font_system.hpp). Un glyphe
         * sans contour (espace) donne une image vide et `true`.
         */
        [[nodiscard]] bool Render(char32_t codepoint, std::int32_t size, GlyphImage& image);

    private:
        struct BuiltinTag {};
        constexpr Font(BuiltinTag, std::uint32_t glyphs)
            : m_valid(true), m_monospace(true), m_glyph_count(glyphs) {}

        struct CodepointGlyph {
            char32_t codepoint;
            std::uint32_t glyph;
        };

        [[nodiscard]] FontError LoadPsf(const std::uint8_t* data, std::size_t size);
        [[nodiscard]] FontError LoadSfnt(const std::uint8_t* data, std::size_t size);
        [[nodiscard]] std::uint32_t PsfGlyph(char32_t codepoint) const;
        [[nodiscard]] std::int32_t BuiltinHeight(std::int32_t size) const;

        FontFormat m_format = FontFormat::Builtin;
        bool m_valid = false;
        bool m_owned = false;
        bool m_monospace = false;
        const std::uint8_t* m_data = nullptr;
        std::size_t m_size = 0;
        std::uint32_t m_glyph_count = 0;

        // PSF
        const std::uint8_t* m_glyphs = nullptr;
        std::int32_t m_width = 0;
        std::int32_t m_height = 0;
        std::uint32_t m_row_bytes = 0;
        std::uint32_t m_glyph_bytes = 0;
        CodepointGlyph* m_map = nullptr;
        std::uint32_t m_map_count = 0;

        // TrueType / OpenType
        detail::SfntFace* m_face = nullptr;
        detail::GlyphCache* m_cache = nullptr;
    };

} /* namespace aura::gfx */
