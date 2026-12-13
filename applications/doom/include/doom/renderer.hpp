#pragma once

/**
 * @file renderer.hpp
 * @brief Rendu logiciel du monde Doom.
 *
 * Le renderer projette le monde par colonnes : pour chaque rayon d'ecran il
 * traverse les secteurs, dessine les murs et les sols/plafonds, et ecrit un
 * z-buffer en distance perpendiculaire. Les sprites et l'arme sont dessines
 * par-dessus avec ce meme z-buffer.
 *
 * Le rendu interne est en 320x168 (la barre d'etat occupe les 32 dernieres
 * lignes de l'image 320x200), ce qui correspond a la fenetre de vue du Doom
 * original.
 */

#include <cstddef>
#include <cstdint>

#include "doom/assets.hpp"
#include "doom/fixed.hpp"
#include "doom/wad.hpp"

namespace doom {

    inline constexpr std::int32_t VIEW_WIDTH = 320;
    inline constexpr std::int32_t VIEW_HEIGHT = 168;
    inline constexpr std::int32_t FRAME_HEIGHT = 200;
    inline constexpr std::int32_t STATUS_HEIGHT = 32;
    inline constexpr std::int32_t HORIZON = VIEW_HEIGHT / 2;
    inline constexpr std::int32_t FOCAL = VIEW_WIDTH / 2;
    inline constexpr std::int32_t FAR_DEPTH = 0x3FFFFFFF;

    struct Camera {
        Fixed x = 0;
        Fixed y = 0;
        Fixed z = 0;
        Angle angle = 0;
        std::int16_t sector = -1;
    };

    struct RenderStats {
        std::uint32_t columns = 0;
        std::uint32_t walls = 0;
        std::uint32_t portals = 0;
        std::uint32_t sprites = 0;
    };

    class Renderer {
    public:
        Renderer() = default;

        [[nodiscard]] bool Initialise(WadFile& wad, AssetStore& assets);
        void PrepareMap();

        void BeginFrame(const Camera& camera);
        void Clear();
        void RenderWorld();
        void Finish();

        /// Projette et dessine un sprite vertical. `z` est le bas du sprite
        /// (les pieds pour un monstre). Retourne faux si le sprite est hors
        /// champ ou cache.
        bool DrawSprite(Vec2 position, Fixed z, Angle thing_angle,
                        const Patch& patch, std::int16_t light, bool shadow = false);

        /// Rotation de sprite (1..8) pour un objet vu depuis la camera.
        [[nodiscard]] std::int32_t SpriteRotation(Vec2 position,
                                                   Angle thing_angle) const;

        /// Dessine une texture plein ecran (arme, HUD, image de titre).
        void BlitPatch(const Patch& patch, std::int32_t x, std::int32_t y,
                       std::int32_t shade = 0, bool flip = false);

        /// Remplit un rectangle de la frame avec une couleur XRGB.
        void FillRect(std::int32_t x, std::int32_t y, std::int32_t width,
                      std::int32_t height, std::uint32_t color);

        [[nodiscard]] std::uint32_t* Frame() { return m_frame; }
        [[nodiscard]] std::int32_t* Depth() { return m_depth; }
        [[nodiscard]] const Camera& CurrentCamera() const { return m_camera; }
        [[nodiscard]] const RenderStats& Stats() const { return m_stats; }

        [[nodiscard]] const Texture* WallTexture(const MapSideDef& side,
                                                  bool upper) const;
        [[nodiscard]] bool SideIsSky(std::size_t sector) const {
            return sector < MAX_MAP_SECTORS && m_sky[sector];
        }

    private:
        struct ColumnState {
            Vec2 origin{};
            Vec2 ray{};
            std::int32_t screen_x = 0;
            std::int16_t sector = -1;
            Fixed near = 0;
        };

        [[nodiscard]] bool FindNearestLine(const ColumnState& column,
                                            std::uint16_t& line_index,
                                            Fixed& distance) const;
        [[nodiscard]] std::int16_t WallSide(std::size_t line_index,
                                             std::int16_t sector) const;
        void RenderColumn(std::int32_t x, Vec2 ray);
        void DrawPlaneSpan(const ColumnState& column, std::size_t sector,
                           Fixed near, Fixed far, bool ceiling);
        void DrawSkySpan(std::int32_t x, std::int32_t y0, std::int32_t y1);
        void DrawWallSpan(const ColumnState& column, std::size_t line_index,
                          std::int16_t side_index, Fixed distance,
                          Fixed z_top, Fixed z_bottom, const Texture* texture,
                          std::int16_t light, bool upper);
        [[nodiscard]] std::int32_t ProjectZ(Fixed z, Fixed distance) const;
        [[nodiscard]] const Texture* TextureOrFallback(const char* name) const;
        [[nodiscard]] const std::uint8_t* FlatOrFallback(const char* name) const;

        WadFile* m_wad = nullptr;
        AssetStore* m_assets = nullptr;
        bool m_ready = false;

        Camera m_camera{};
        Vec2 m_dir{};
        Vec2 m_plane{};
        std::uint32_t* m_frame = nullptr;
        std::int32_t* m_depth = nullptr;
        RenderStats m_stats{};

        // Cache par carte : evite de chercher une texture a chaque colonne.
        const Texture* m_side_top[MAX_MAP_SIDES]{};
        const Texture* m_side_bottom[MAX_MAP_SIDES]{};
        const Texture* m_side_middle[MAX_MAP_SIDES]{};
        const std::uint8_t* m_sector_floor[MAX_MAP_SECTORS]{};
        const std::uint8_t* m_sector_ceil[MAX_MAP_SECTORS]{};
        bool m_sky[MAX_MAP_SECTORS]{};
        const Texture* m_sky_texture = nullptr;

        std::uint8_t m_fallback_flat[64 * 64]{};
        std::uint8_t m_fallback_texture[64 * 64]{};
        Texture m_fallback_texture_view{};

        alignas(16) std::uint32_t m_frame_storage[VIEW_WIDTH * FRAME_HEIGHT]{};
        alignas(16) std::int32_t m_depth_storage[VIEW_WIDTH * FRAME_HEIGHT]{};
    };

} // namespace doom
