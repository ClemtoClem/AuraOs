#pragma once

/**
 * @file wad.hpp
 * @brief Lecture des fichiers WAD et des cartes Doom.
 *
 * Le lecteur ne copie pas le WAD : il garde des vues sur les morceaux utiles.
 * Les cartes sont decodees dans des tableaux statiques, aux capacites
 * dimensionnees sur le plus grand niveau de DOOM1.WAD. Aucune allocation.
 */

#include <cstddef>
#include <cstdint>

#include "doom/fixed.hpp"

namespace doom {

    inline constexpr std::size_t MAX_MAP_VERTICES = 1536;
    inline constexpr std::size_t MAX_MAP_LINES = 1600;
    inline constexpr std::size_t MAX_MAP_SIDES = 2048;
    inline constexpr std::size_t MAX_MAP_SECTORS = 320;
    inline constexpr std::size_t MAX_MAP_THINGS = 512;
    inline constexpr std::size_t MAX_MAP_NODES = 3072;
    inline constexpr std::size_t MAX_MAP_SUBSECTORS = 512;
    inline constexpr std::size_t MAX_MAP_SEGS = 4096;
    inline constexpr std::size_t MAX_SECTOR_LINES = 4096;

    struct Lump {
        const std::uint8_t* data = nullptr;
        std::uint32_t size = 0;

        [[nodiscard]] bool Valid() const { return data != nullptr; }
    };

    struct MapVertex {
        Fixed x = 0;
        Fixed y = 0;
    };

    struct MapSideDef {
        std::int16_t texture_offset = 0;
        std::int16_t row_offset = 0;
        char top[9]{};
        char bottom[9]{};
        char middle[9]{};
        std::int16_t sector = -1;
    };

    struct MapLineDef {
        std::uint16_t v1 = 0;
        std::uint16_t v2 = 0;
        std::uint16_t flags = 0;
        std::uint16_t special = 0;
        std::uint16_t tag = 0;
        std::int16_t front = -1;
        std::int16_t back = -1;
        Fixed dx = 0;
        Fixed dy = 0;
        Fixed length = 0;
    };

    struct MapSector {
        Fixed floor_height = 0;
        Fixed ceil_height = 0;
        Fixed base_floor = 0;
        Fixed base_ceil = 0;
        char floor_tex[9]{};
        char ceil_tex[9]{};
        std::int16_t light = 0;
        std::int16_t special = 0;
        std::int16_t tag = 0;
        std::uint16_t first_line = 0;
        std::uint16_t line_count = 0;

        // Etat mobile (portes, ascenseurs).
        Fixed target_height = 0;
        std::int16_t move_direction = 0; ///< -1 baisse, +1 monte, 0 immobile.
        std::int16_t move_speed = 0;
        std::int16_t wait_ticks = 0;
        std::uint8_t kind = 0; ///< 1 porte, 2 ascenseur.
        std::uint8_t started = 0;
    };

    struct MapThing {
        Fixed x = 0;
        Fixed y = 0;
        std::int16_t angle = 0;
        std::uint16_t type = 0;
        std::uint16_t flags = 0;
    };

    struct BspNode {
        Fixed x = 0;
        Fixed y = 0;
        Fixed dx = 0;
        Fixed dy = 0;
        std::int16_t bbox[2][4]{}; ///< top, bottom, left, right
        std::uint16_t children[2]{};
    };

    struct BspSubSector {
        std::uint16_t seg_count = 0;
        std::uint16_t first_seg = 0;
    };

    struct BspSeg {
        std::uint16_t v1 = 0;
        std::uint16_t v2 = 0;
        std::int16_t angle = 0;
        std::uint16_t linedef = 0;
        std::int16_t side = 0;
        std::int16_t offset = 0;
    };

    class WadFile {
    public:
        WadFile() = default;

        [[nodiscard]] bool Open(const std::uint8_t* data, std::size_t size);

        [[nodiscard]] std::size_t LumpCount() const { return m_count; }
        [[nodiscard]] const char* LumpName(std::size_t index) const {
            return index < m_count ? m_directory[index].name : "";
        }
        [[nodiscard]] Lump LumpAt(std::size_t index) const;
        [[nodiscard]] Lump Find(const char* name) const;
        [[nodiscard]] int FindIndex(const char* name) const;

        /// Charge une carte (E1M1, E1M2...). Les tableaux du lecteur sont
        /// remplaces ; une carte precedente n'a pas besoin d'etre liberee.
        [[nodiscard]] bool ReadMap(const char* name);

        [[nodiscard]] const char* MapName() const { return m_map_name; }
        [[nodiscard]] std::size_t VertexCount() const { return m_vertex_count; }
        [[nodiscard]] std::size_t LineCount() const { return m_line_count; }
        [[nodiscard]] std::size_t SideCount() const { return m_side_count; }
        [[nodiscard]] std::size_t SectorCount() const { return m_sector_count; }
        [[nodiscard]] std::size_t ThingCount() const { return m_thing_count; }

        [[nodiscard]] const MapVertex& Vertex(std::size_t i) const { return m_vertices[i]; }
        [[nodiscard]] const MapLineDef& Line(std::size_t i) const { return m_lines[i]; }
        [[nodiscard]] const MapSideDef& Side(std::size_t i) const { return m_sides[i]; }
        [[nodiscard]] MapSector& Sector(std::size_t i) { return m_sectors[i]; }
        [[nodiscard]] const MapSector& Sector(std::size_t i) const { return m_sectors[i]; }
        [[nodiscard]] const MapThing& Thing(std::size_t i) const { return m_things[i]; }

        /// Ligne d'un secteur (indice dans le tableau global).
        [[nodiscard]] std::uint16_t SectorLine(std::size_t sector,
                                               std::size_t index) const {
            return m_sector_lines[m_sectors[sector].first_line + index];
        }

        /// Secteur contenant un point, par descente du BSP.
        [[nodiscard]] std::int16_t SectorAt(Vec2 point) const;

        /// Vrai si le point est dans le secteur (test geometrique de secours).
        [[nodiscard]] bool PointInSector(std::size_t sector, Vec2 point) const;

        /// Secteur adjacent a une ligne, vu depuis `from_sector`.
        [[nodiscard]] std::int16_t OtherSector(std::size_t line,
                                                std::int16_t from_sector) const;

    private:
        struct DirectoryEntry {
            std::uint32_t offset = 0;
            std::uint32_t size = 0;
            char name[9]{};
        };

        [[nodiscard]] bool ReadMapLump(const char* name, std::size_t index,
                                       Lump& out) const;
        [[nodiscard]] bool ParseMap(const int first_lump);
        [[nodiscard]] bool ParseBsp(const Lump& nodes, const Lump& subsectors,
                                    const Lump& segs);
        void BuildSectorLines();

        const std::uint8_t* m_data = nullptr;
        std::size_t m_size = 0;
        DirectoryEntry m_directory[1400]{};
        std::size_t m_count = 0;

        char m_map_name[9]{};
        MapVertex m_vertices[MAX_MAP_VERTICES]{};
        MapLineDef m_lines[MAX_MAP_LINES]{};
        MapSideDef m_sides[MAX_MAP_SIDES]{};
        MapSector m_sectors[MAX_MAP_SECTORS]{};
        MapThing m_things[MAX_MAP_THINGS]{};
        std::uint16_t m_sector_lines[MAX_SECTOR_LINES]{};

        std::size_t m_vertex_count = 0;
        std::size_t m_line_count = 0;
        std::size_t m_side_count = 0;
        std::size_t m_sector_count = 0;
        std::size_t m_thing_count = 0;
        std::size_t m_sector_line_count = 0;

        BspNode m_nodes[MAX_MAP_NODES]{};
        BspSubSector m_subsectors[MAX_MAP_SUBSECTORS]{};
        BspSeg m_segs[MAX_MAP_SEGS]{};
        std::size_t m_node_count = 0;
        std::size_t m_subsector_count = 0;
        std::size_t m_seg_count = 0;
    };

} // namespace doom
