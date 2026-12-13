#pragma once

/**
 * @file assets.hpp
 * @brief Palette, textures, flats, patches et sprites du WAD.
 *
 * Les donnees restent indexees par la palette Doom jusqu'au moment du rendu :
 * un pixel est un octet, la colormap choisit la rampe d'eclairage, puis la
 * palette donne la couleur XRGB. Les caches sont statiques et bornes.
 */

#include <cstddef>
#include <cstdint>

#include "doom/fixed.hpp"
#include "doom/wad.hpp"

namespace doom {

    struct Patch {
        std::int16_t width = 0;
        std::int16_t height = 0;
        std::int16_t left = 0;
        std::int16_t top = 0;
        const std::int16_t* pixels = nullptr; ///< -1 = transparent

        [[nodiscard]] bool Valid() const { return pixels != nullptr; }
        [[nodiscard]] std::int16_t Pixel(std::int32_t x, std::int32_t y) const {
            if (pixels == nullptr || x < 0 || y < 0 || x >= width || y >= height) {
                return -1;
            }
            return pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                          static_cast<std::size_t>(x)];
        }
    };

    struct Texture {
        std::int16_t width = 0;
        std::int16_t height = 0;
        const std::uint8_t* pixels = nullptr; ///< indices de palette

        [[nodiscard]] bool Valid() const { return pixels != nullptr; }
        [[nodiscard]] std::uint8_t Pixel(std::int32_t x, std::int32_t y) const {
            if (pixels == nullptr) return 0;
            if (width <= 0 || height <= 0) return 0;
            const std::int32_t tx = ((x % width) + width) % width;
            const std::int32_t ty = ((y % height) + height) % height;
            return pixels[static_cast<std::size_t>(ty) * static_cast<std::size_t>(width) +
                          static_cast<std::size_t>(tx)];
        }
    };

    class AssetStore {
    public:
        AssetStore() = default;

        [[nodiscard]] bool Open(WadFile& wad);

        [[nodiscard]] const Texture* TextureNamed(const char* name);
        [[nodiscard]] const std::uint8_t* FlatNamed(const char* name);
        [[nodiscard]] const Patch* PatchNamed(const char* name);
        [[nodiscard]] const Patch* SpriteFrame(const char* prefix, char frame,
                                                std::int32_t rotation);

        [[nodiscard]] std::uint32_t Color(std::uint8_t index) const {
            return m_palette[index];
        }
        [[nodiscard]] std::uint32_t Shaded(std::uint8_t index, std::int32_t shade) const {
            const std::int32_t level = shade < 0 ? 0 : (shade > 33 ? 33 : shade);
            return m_palette[m_colormap[static_cast<std::size_t>(level) * 256u + index]];
        }
        [[nodiscard]] std::int32_t ShadeLevel(std::int16_t light, Fixed distance) const {
            std::int32_t level = (33 * (255 - static_cast<std::int32_t>(light))) / 255;
            const std::int32_t units = ToInt(distance);
            level += units >> 8;
            return level > 33 ? 33 : (level < 0 ? 0 : level);
        }

        [[nodiscard]] const Patch* TitlePicture() { return PatchNamed("TITLEPIC"); }
        [[nodiscard]] const Patch* StatusBar() { return PatchNamed("STBAR"); }
        [[nodiscard]] const Texture* SkyTexture() { return TextureNamed("SKY1"); }

        [[nodiscard]] bool IsSky(const char* texture) const;
        [[nodiscard]] std::size_t CacheUsed() const { return m_arena_used; }

    private:
        struct TextureSlot {
            char name[9]{};
            Texture texture{};
        };
        struct PatchSlot {
            char name[9]{};
            Patch patch{};
        };
        struct SpriteLump {
            char name[9]{};
            std::int16_t lump = -1;
        };

        [[nodiscard]] const Patch* DecodePatch(std::size_t lump_index,
                                               const char* cache_name);
        [[nodiscard]] const Patch* PatchByLumpName(const char* name);
        [[nodiscard]] bool ComposeTexture(const char* name, Texture& out);
        [[nodiscard]] std::int16_t FindSpriteLump(const char* prefix, char frame,
                                                   std::int32_t rotation) const;
        void BuildSpriteIndex();

        [[nodiscard]] void* Allocate(std::size_t bytes, std::size_t alignment);
        void CopyCacheName(char* destination, const char* source) const;

        WadFile* m_wad = nullptr;
        std::uint32_t m_palette[256]{};
        std::uint8_t m_colormap[34 * 256]{};
        bool m_ready = false;

        alignas(16) unsigned char m_arena[6u * 1024u * 1024u]{};
        std::size_t m_arena_used = 0;

        TextureSlot m_textures[192]{};
        std::size_t m_texture_count = 0;

        PatchSlot m_patches[320]{};
        std::size_t m_patch_count = 0;

        SpriteLump m_sprites[512]{};
        std::size_t m_sprite_count = 0;
    };

} // namespace doom
