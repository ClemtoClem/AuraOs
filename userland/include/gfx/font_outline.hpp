#pragma once

/**
 * @file font_outline.hpp
 * @brief Internes des polices vectorielles : tables sfnt, CFF et remplissage.
 *
 * Ce n'est pas une API publique : seuls gfx/font.cpp et les tests l'emploient.
 *
 * Toutes les coordonnées sont entières :
 * - contour : unités de la police multipliées par 64 (26.6), ce qui garde
 *   les fractions d'une composante transformée (F2Dot14) ou d'un nombre CFF
 *   en 16.16 ;
 * - remplissage : pixels en 24.8, axe y vers le bas.
 */

#include <cstddef>
#include <cstdint>

namespace aura::gfx::detail {

    /// Reçoit un contour en unités de police x 64, axe y vers le haut.
    class OutlineSink {
    public:
        virtual void MoveTo(std::int32_t x, std::int32_t y) = 0;
        virtual void LineTo(std::int32_t x, std::int32_t y) = 0;
        virtual void QuadTo(std::int32_t cx, std::int32_t cy, std::int32_t x, std::int32_t y) = 0;
        virtual void CubicTo(std::int32_t c1x, std::int32_t c1y, std::int32_t c2x,
                             std::int32_t c2y, std::int32_t x, std::int32_t y) = 0;
        /// Ferme le contour courant (retour au point de départ).
        virtual void Close() = 0;

    protected:
        ~OutlineSink() = default;
    };

    /// Tables d'une police sfnt (TrueType ou OpenType/CFF), sans copie.
    struct SfntFace {
        const std::uint8_t* data = nullptr;
        std::size_t size = 0;

        bool cff = false;
        std::uint16_t units_per_em = 0;
        std::int16_t ascender = 0;
        std::int16_t descender = 0;
        std::uint16_t glyph_count = 0;
        std::uint16_t metric_count = 0;
        bool fixed_pitch = false;

        // TrueType
        std::size_t glyf = 0;
        std::size_t glyf_size = 0;
        std::size_t loca = 0;
        std::size_t loca_size = 0;
        bool long_loca = false;
        // Commun
        std::size_t hmtx = 0;
        std::size_t hmtx_size = 0;
        std::size_t cmap = 0;  ///< sous-table retenue
        std::size_t cmap_end = 0;
        std::uint16_t cmap_format = 0;
        bool cmap_symbol = false;
        // CFF
        std::size_t cff_base = 0;
        std::size_t cff_end = 0;
        std::size_t charstrings = 0;
        std::size_t global_subrs = 0;
        std::size_t local_subrs = 0;  ///< 0 : aucune (police non CID)
        std::size_t fd_array = 0;     ///< 0 : police non CID
        std::size_t fd_select = 0;

        // Points d'un glyphe TrueType, réutilisés d'un glyphe à l'autre.
        struct Point {
            std::int32_t x;
            std::int32_t y;
            bool on_curve;
        };
        Point* points = nullptr;
        std::uint32_t point_capacity = 0;

        /// Analyse les tables. @returns `false` si la police est inutilisable.
        [[nodiscard]] bool Parse(const std::uint8_t* bytes, std::size_t length);
        void Release();

        /// Glyphe d'un point de code ; 0 (.notdef) s'il est absent.
        [[nodiscard]] std::uint32_t GlyphIndex(char32_t codepoint) const;
        /// Avance en unités de police.
        [[nodiscard]] std::int32_t AdvanceUnits(std::uint32_t glyph) const;
        /// Émet le contour du glyphe. @returns `false` si ses données sont invalides.
        [[nodiscard]] bool Outline(std::uint32_t glyph, OutlineSink& sink);

    private:
        struct Transform {
            std::int32_t xx = 1 << 14;
            std::int32_t yx = 0;
            std::int32_t xy = 0;
            std::int32_t yy = 1 << 14;
            std::int32_t dx = 0;
            std::int32_t dy = 0;
        };

        [[nodiscard]] bool TrueTypeOutline(std::uint32_t glyph, OutlineSink& sink,
                                           const Transform& transform, std::uint32_t depth);
        [[nodiscard]] bool CffOutline(std::uint32_t glyph, OutlineSink& sink);
        [[nodiscard]] bool ParseCff(std::size_t offset, std::size_t length);
        [[nodiscard]] std::size_t LocalSubrsFor(std::uint32_t glyph) const;
    };

    /**
     * @brief Remplit un contour en couverture 8 bits.
     *
     * Usage : `Begin`, contour via l'interface `OutlineSink`, puis `Finish`.
     * Les tampons grandissent à la demande et sont gardés pour le glyphe
     * suivant.
     */
    class Rasterizer final : public OutlineSink {
    public:
        constexpr Rasterizer() = default;
        ~Rasterizer() = default;

        /// `scale_num / scale_den` convertit une unité x 64 en pixels 24.8 ;
        /// `baseline` est la ligne de base en pixels 24.8 depuis le haut.
        void Begin(std::int64_t scale_num, std::int64_t scale_den, std::int32_t baseline);

        void MoveTo(std::int32_t x, std::int32_t y) override;
        void LineTo(std::int32_t x, std::int32_t y) override;
        void QuadTo(std::int32_t cx, std::int32_t cy, std::int32_t x, std::int32_t y) override;
        void CubicTo(std::int32_t c1x, std::int32_t c1y, std::int32_t c2x, std::int32_t c2y,
                     std::int32_t x, std::int32_t y) override;
        void Close() override;

        /**
         * @brief Rend la couverture dans un tampon alloué (`malloc`).
         * @returns `false` faute de mémoire ou si le contour a débordé ; un
         *          contour vide donne `true` et un tampon nul.
         */
        [[nodiscard]] bool Finish(std::uint8_t*& coverage, std::int32_t& width,
                                  std::int32_t& height, std::int32_t& left, std::int32_t& top);

        void Release();

    private:
        struct Edge {
            std::int32_t x0;
            std::int32_t y0;
            std::int32_t x1;
            std::int32_t y1;
        };

        void MapPoint(std::int32_t x, std::int32_t y, std::int32_t& px, std::int32_t& py) const;
        void AddLine(std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1);

        std::int64_t m_num = 1;
        std::int64_t m_den = 1;
        std::int32_t m_baseline = 0;
        // Dernier point et départ du contour, en pixels 24.8.
        std::int32_t m_x = 0;
        std::int32_t m_y = 0;
        std::int32_t m_start_x = 0;
        std::int32_t m_start_y = 0;
        bool m_open = false;
        bool m_overflow = false;

        Edge* m_edges = nullptr;
        std::uint32_t m_edge_count = 0;
        std::uint32_t m_edge_capacity = 0;
        std::int32_t m_min_x = 0;
        std::int32_t m_min_y = 0;
        std::int32_t m_max_x = 0;
        std::int32_t m_max_y = 0;

        struct Crossing {
            std::int32_t x;
            std::int32_t winding;
        };
        Crossing* m_crossings = nullptr;
        std::uint32_t m_crossing_capacity = 0;
        std::int32_t* m_accumulator = nullptr;
        std::uint32_t m_accumulator_capacity = 0;
    };

} /* namespace aura::gfx::detail */
