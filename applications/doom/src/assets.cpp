#include "doom/assets.hpp"

namespace doom {

namespace {

    [[nodiscard]] std::uint16_t ReadU16(const std::uint8_t* data) {
        return static_cast<std::uint16_t>(data[0]) |
               static_cast<std::uint16_t>(static_cast<std::uint16_t>(data[1]) << 8);
    }

    [[nodiscard]] std::int16_t ReadS16(const std::uint8_t* data) {
        return static_cast<std::int16_t>(ReadU16(data));
    }

    [[nodiscard]] std::uint32_t ReadU32(const std::uint8_t* data) {
        return static_cast<std::uint32_t>(data[0]) |
               (static_cast<std::uint32_t>(data[1]) << 8) |
               (static_cast<std::uint32_t>(data[2]) << 16) |
               (static_cast<std::uint32_t>(data[3]) << 24);
    }

    [[nodiscard]] bool NameMatches(const char* wad_name, const char* text) {
        std::size_t i = 0;
        while (text[i] != '\0') {
            if (i >= 8 || wad_name[i] != text[i]) return false;
            ++i;
        }
        for (std::size_t j = i; j < 8; ++j) {
            if (wad_name[j] != '\0' && wad_name[j] != ' ') return false;
        }
        return true;
    }

} // namespace

void AssetStore::CopyCacheName(char* destination, const char* source) const {
    std::size_t i = 0;
    for (; i < 8 && source[i] != '\0'; ++i) destination[i] = source[i];
    for (; i < 9; ++i) destination[i] = '\0';
}

void* AssetStore::Allocate(std::size_t bytes, std::size_t alignment) {
    if (alignment == 0) alignment = 1;
    const std::size_t mask = alignment - 1;
    const std::size_t aligned = (m_arena_used + mask) & ~mask;
    if (aligned + bytes > sizeof(m_arena)) return nullptr;
    void* result = m_arena + aligned;
    m_arena_used = aligned + bytes;
    return result;
}

bool AssetStore::Open(WadFile& wad) {
    m_wad = &wad;
    m_ready = false;
    m_arena_used = 0;
    m_texture_count = 0;
    m_patch_count = 0;
    m_sprite_count = 0;

    const Lump playpal = wad.Find("PLAYPAL");
    const Lump colormap = wad.Find("COLORMAP");
    if (!playpal.Valid() || playpal.size < 768 || !colormap.Valid()) return false;

    for (std::size_t i = 0; i < 256; ++i) {
        const std::uint8_t red = playpal.data[i * 3];
        const std::uint8_t green = playpal.data[i * 3 + 1];
        const std::uint8_t blue = playpal.data[i * 3 + 2];
        m_palette[i] = (static_cast<std::uint32_t>(red) << 16) |
                       (static_cast<std::uint32_t>(green) << 8) |
                       static_cast<std::uint32_t>(blue);
    }
    for (std::size_t i = 0; i < sizeof(m_colormap); ++i) {
        m_colormap[i] = colormap.size > i ? colormap.data[i] : static_cast<std::uint8_t>(i & 0xFF);
    }

    BuildSpriteIndex();
    m_ready = true;
    return true;
}

void AssetStore::BuildSpriteIndex() {
    m_sprite_count = 0;
    if (m_wad == nullptr) return;
    for (std::size_t i = 0; i < m_wad->LumpCount() && m_sprite_count < 512; ++i) {
        const char* name = m_wad->LumpName(i);
        const char c0 = name[0];
        const char c1 = name[1];
        const char c2 = name[2];
        const char c3 = name[3];
        const char frame = name[4];
        const char rot1 = name[5];
        const char rot2 = name[7];
        if (c0 < 'A' || c0 > 'Z' || c1 < 'A' || c1 > 'Z' ||
            c2 < 'A' || c2 > 'Z' || c3 < 'A' || c3 > 'Z' ||
            frame < 'A' || frame > 'Z' ||
            rot1 < '0' || rot1 > '8') {
            continue;
        }
        SpriteLump& sprite = m_sprites[m_sprite_count++];
        CopyCacheName(sprite.name, name);
        sprite.lump = static_cast<std::int16_t>(i);
        (void)rot2;
    }
}

const Patch* AssetStore::DecodePatch(std::size_t lump_index, const char* cache_name) {
    if (m_wad == nullptr) return nullptr;
    for (std::size_t i = 0; i < m_patch_count; ++i) {
        if (NameMatches(m_patches[i].name, cache_name)) return &m_patches[i].patch;
    }
    if (m_patch_count >= 320) return nullptr;

    const Lump lump = m_wad->LumpAt(lump_index);
    if (!lump.Valid() || lump.size < 8) return nullptr;
    const std::int16_t width = ReadS16(lump.data);
    const std::int16_t height = ReadS16(lump.data + 2);
    const std::int16_t left = ReadS16(lump.data + 4);
    const std::int16_t top = ReadS16(lump.data + 6);
    if (width <= 0 || height <= 0 || width > 1024 || height > 1024) return nullptr;

    const std::size_t pixel_count =
        static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    auto* pixels = static_cast<std::int16_t*>(
        Allocate(pixel_count * sizeof(std::int16_t), alignof(std::int16_t)));
    if (pixels == nullptr) return nullptr;
    for (std::size_t i = 0; i < pixel_count; ++i) pixels[i] = -1;

    for (std::int32_t x = 0; x < width; ++x) {
        const std::size_t column_offset_pos = 8u + static_cast<std::size_t>(x) * 4u;
        if (column_offset_pos + 4u > lump.size) break;
        const std::uint32_t column_offset = ReadU32(lump.data + column_offset_pos);
        if (column_offset >= lump.size) continue;
        std::size_t pos = column_offset;
        for (std::size_t guard = 0; guard < 4096; ++guard) {
            if (pos >= lump.size) break;
            const std::uint8_t topdelta = lump.data[pos++];
            if (topdelta == 0xFFu) break;
            if (pos + 2u > lump.size) break;
            const std::uint8_t length = lump.data[pos++];
            ++pos; // pixel de garde
            if (pos + length > lump.size) break;
            for (std::int32_t row = 0; row < length; ++row) {
                const std::int32_t y = static_cast<std::int32_t>(topdelta) + row;
                if (y >= 0 && y < height) {
                    pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                           static_cast<std::size_t>(x)] =
                        static_cast<std::int16_t>(lump.data[pos + static_cast<std::size_t>(row)]);
                }
            }
            pos += length;
            if (pos < lump.size) ++pos; // pixel de garde
        }
    }

    PatchSlot& slot = m_patches[m_patch_count++];
    CopyCacheName(slot.name, cache_name);
    slot.patch.width = width;
    slot.patch.height = height;
    slot.patch.left = left;
    slot.patch.top = top;
    slot.patch.pixels = pixels;
    return &slot.patch;
}

const Patch* AssetStore::PatchByLumpName(const char* name) {
    if (m_wad == nullptr) return nullptr;
    const int index = m_wad->FindIndex(name);
    if (index < 0) return nullptr;
    char cache_name[9]{};
    CopyCacheName(cache_name, m_wad->LumpName(static_cast<std::size_t>(index)));
    return DecodePatch(static_cast<std::size_t>(index), cache_name);
}

const Patch* AssetStore::PatchNamed(const char* name) {
    return PatchByLumpName(name);
}

const Patch* AssetStore::SpriteFrame(const char* prefix, char frame,
                                     std::int32_t rotation) {
    if (prefix == nullptr) return nullptr;
    std::int16_t lump = FindSpriteLump(prefix, frame, rotation);
    if (lump < 0 && rotation != 0) lump = FindSpriteLump(prefix, frame, 0);
    if (lump < 0 && rotation != 1) lump = FindSpriteLump(prefix, frame, 1);
    if (lump < 0) return nullptr;
    const char* name = m_wad->LumpName(static_cast<std::size_t>(lump));
    return DecodePatch(static_cast<std::size_t>(lump), name);
}

std::int16_t AssetStore::FindSpriteLump(const char* prefix, char frame,
                                        std::int32_t rotation) const {
    if (rotation < 0) rotation = 0;
    if (rotation > 8) rotation = 8;
    const char rotation_char = static_cast<char>('0' + rotation);
    for (std::size_t i = 0; i < m_sprite_count; ++i) {
        const char* name = m_sprites[i].name;
        if (name[0] != prefix[0] || name[1] != prefix[1] ||
            name[2] != prefix[2] || name[3] != prefix[3] || name[4] != frame) {
            continue;
        }
        if (name[5] == rotation_char || name[7] == rotation_char) {
            return m_sprites[i].lump;
        }
    }
    return -1;
}

bool AssetStore::ComposeTexture(const char* name, Texture& out) {
    if (m_wad == nullptr) return false;
    const Lump textures = m_wad->Find("TEXTURE1");
    const Lump pnames = m_wad->Find("PNAMES");
    if (!textures.Valid() || textures.size < 4 || !pnames.Valid() || pnames.size < 4) {
        return false;
    }
    const std::int32_t count = static_cast<std::int32_t>(ReadU32(textures.data));
    if (count <= 0 || count > 4096) return false;
    const std::size_t offset_table = 4u;
    const std::size_t needed = offset_table + static_cast<std::size_t>(count) * 4u;
    if (needed > textures.size) return false;
    const std::int32_t pname_count = static_cast<std::int32_t>(ReadU32(pnames.data));
    if (pname_count <= 0 || pname_count > 4096) return false;

    for (std::int32_t texture_index = 0; texture_index < count; ++texture_index) {
        const std::uint32_t texture_offset =
            ReadU32(textures.data + offset_table + static_cast<std::size_t>(texture_index) * 4u);
        if (texture_offset + 22u > textures.size) continue;
        const std::uint8_t* texture = textures.data + texture_offset;
        if (!NameMatches(reinterpret_cast<const char*>(texture), name)) continue;

        const std::int16_t width = ReadS16(texture + 12);
        const std::int16_t height = ReadS16(texture + 14);
        const std::uint16_t patch_count = ReadU16(texture + 20);
        if (width <= 0 || height <= 0 || width > 1024 || height > 1024) return false;
        const std::size_t pixel_count =
            static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
        if (texture_offset + 22u + static_cast<std::size_t>(patch_count) * 10u >
            textures.size) {
            return false;
        }
        auto* pixels = static_cast<std::uint8_t*>(Allocate(pixel_count, 1));
        if (pixels == nullptr) return false;
        for (std::size_t i = 0; i < pixel_count; ++i) pixels[i] = 0;

        for (std::uint16_t patch_index = 0; patch_index < patch_count; ++patch_index) {
            const std::uint8_t* patch_data =
                texture + 22u + static_cast<std::size_t>(patch_index) * 10u;
            const std::int16_t origin_x = ReadS16(patch_data);
            const std::int16_t origin_y = ReadS16(patch_data + 2);
            const std::uint16_t pnum = ReadU16(patch_data + 4);
            if (pnum >= pname_count) continue;
            const std::size_t pname_pos = 4u + static_cast<std::size_t>(pnum) * 8u;
            if (pname_pos + 8u > pnames.size) continue;
            char patch_name[9]{};
            for (std::size_t i = 0; i < 8; ++i) {
                patch_name[i] = static_cast<char>(pnames.data[pname_pos + i]);
            }
            patch_name[8] = '\0';
            const Patch* patch = PatchByLumpName(patch_name);
            if (patch == nullptr || !patch->Valid()) continue;
            for (std::int32_t y = 0; y < patch->height; ++y) {
                const std::int32_t destination_y = origin_y + y;
                if (destination_y < 0 || destination_y >= height) continue;
                for (std::int32_t x = 0; x < patch->width; ++x) {
                    const std::int32_t destination_x = origin_x + x;
                    if (destination_x < 0 || destination_x >= width) continue;
                    const std::int16_t source =
                        patch->Pixel(x, y);
                    if (source < 0) continue;
                    pixels[static_cast<std::size_t>(destination_y) *
                               static_cast<std::size_t>(width) +
                           static_cast<std::size_t>(destination_x)] =
                        static_cast<std::uint8_t>(source);
                }
            }
        }

        out.width = width;
        out.height = height;
        out.pixels = pixels;
        return true;
    }
    return false;
}

const Texture* AssetStore::TextureNamed(const char* name) {
    if (!m_ready || name == nullptr) return nullptr;
    for (std::size_t i = 0; i < m_texture_count; ++i) {
        if (NameMatches(m_textures[i].name, name)) return &m_textures[i].texture;
    }
    if (m_texture_count >= 192) return nullptr;
    if (!ComposeTexture(name, m_textures[m_texture_count].texture)) return nullptr;
    CopyCacheName(m_textures[m_texture_count].name, name);
    return &m_textures[m_texture_count++].texture;
}

const std::uint8_t* AssetStore::FlatNamed(const char* name) {
    if (!m_ready || name == nullptr || m_wad == nullptr) return nullptr;
    const Lump lump = m_wad->Find(name);
    if (!lump.Valid() || lump.size < 64u * 64u) return nullptr;
    return lump.data;
}

bool AssetStore::IsSky(const char* texture) const {
    if (texture == nullptr) return false;
    return texture[0] == 'F' && texture[1] == '_' &&
           texture[2] == 'S' && texture[3] == 'K' &&
           texture[4] == 'Y' && texture[5] == '1' && texture[6] == '\0';
}

} // namespace doom
