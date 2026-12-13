#include "doom/wad.hpp"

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

    [[nodiscard]] std::int32_t ReadS32(const std::uint8_t* data) {
        return static_cast<std::int32_t>(ReadU32(data));
    }

    void CopyName(char* destination, const char* source) {
        for (std::size_t i = 0; i < 8; ++i) {
            destination[i] = source[i];
            if (source[i] == '\0') {
                for (std::size_t j = i + 1; j < 9; ++j) destination[j] = '\0';
                return;
            }
        }
        destination[8] = '\0';
    }

    [[nodiscard]] bool NameEquals(const char* wad_name, const char* text) {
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

    [[nodiscard]] bool IsMapName(const char* name) {
        const std::size_t length = [&name]() {
            std::size_t n = 0;
            while (n < 8 && name[n] != '\0') ++n;
            return n;
        }();
        if (length != 4 && length != 5) return false;
        if (name[0] != 'E' && name[0] != 'M') return false;
        for (std::size_t i = 1; i < length; ++i) {
            if (name[i] < '0' || name[i] > '9') return false;
        }
        return true;
    }

    [[nodiscard]] const char* MapLumpOrder(std::size_t index) {
        static const char* const names[] = {
            "THINGS", "LINEDEFS", "SIDEDEFS", "VERTEXES",
            "SEGS", "SSECTORS", "NODES", "SECTORS",
            "REJECT", "BLOCKMAP",
        };
        return index < 10 ? names[index] : nullptr;
    }

} // namespace

bool WadFile::Open(const std::uint8_t* data, std::size_t size) {
    m_data = data;
    m_size = size;
    m_count = 0;
    if (data == nullptr || size < 12) return false;

    const bool iwad = data[0] == 'I' && data[1] == 'W' && data[2] == 'A' && data[3] == 'D';
    const bool pwad = data[0] == 'P' && data[1] == 'W' && data[2] == 'A' && data[3] == 'D';
    if (!iwad && !pwad) return false;

    const std::int32_t count = ReadS32(data + 4);
    const std::int32_t directory = ReadS32(data + 8);
    if (count <= 0 || directory <= 0 ||
        static_cast<std::size_t>(directory) >= size ||
        static_cast<std::size_t>(count) >
            (size - static_cast<std::size_t>(directory)) / 16u) {
        return false;
    }
    if (static_cast<std::size_t>(count) > sizeof(m_directory) / sizeof(m_directory[0])) {
        return false;
    }

    for (std::int32_t i = 0; i < count; ++i) {
        const std::uint8_t* entry =
            data + static_cast<std::size_t>(directory) + static_cast<std::size_t>(i) * 16u;
        DirectoryEntry& out = m_directory[static_cast<std::size_t>(i)];
        out.offset = ReadU32(entry);
        out.size = ReadU32(entry + 4);
        for (std::size_t j = 0; j < 8; ++j) out.name[j] = static_cast<char>(entry[8 + j]);
        out.name[8] = '\0';
        if (out.offset > size || out.size > size - out.offset) {
            m_count = 0;
            return false;
        }
    }
    m_count = static_cast<std::size_t>(count);
    return true;
}

Lump WadFile::LumpAt(std::size_t index) const {
    if (index >= m_count) return Lump{};
    const DirectoryEntry& entry = m_directory[index];
    return Lump{m_data + entry.offset, entry.size};
}

int WadFile::FindIndex(const char* name) const {
    if (name == nullptr) return -1;
    for (std::size_t i = 0; i < m_count; ++i) {
        if (NameEquals(m_directory[i].name, name)) return static_cast<int>(i);
    }
    return -1;
}

Lump WadFile::Find(const char* name) const {
    const int index = FindIndex(name);
    return index < 0 ? Lump{} : LumpAt(static_cast<std::size_t>(index));
}

bool WadFile::ReadMapLump(const char* name, std::size_t index, Lump& out) const {
    (void)index;
    out = Find(name);
    return out.Valid();
}

bool WadFile::ParseBsp(const Lump& nodes, const Lump& subsectors, const Lump& segs) {
    if (nodes.size % 28u != 0 || subsectors.size % 4u != 0 || segs.size % 12u != 0) {
        return false;
    }
    m_node_count = nodes.size / 28u;
    m_subsector_count = subsectors.size / 4u;
    m_seg_count = segs.size / 12u;
    if (m_node_count > MAX_MAP_NODES || m_subsector_count > MAX_MAP_SUBSECTORS ||
        m_seg_count > MAX_MAP_SEGS) {
        return false;
    }

    for (std::size_t i = 0; i < m_node_count; ++i) {
        const std::uint8_t* p = nodes.data + i * 28u;
        BspNode& node = m_nodes[i];
        node.x = FromInt(ReadS16(p));
        node.y = FromInt(ReadS16(p + 2));
        node.dx = FromInt(ReadS16(p + 4));
        node.dy = FromInt(ReadS16(p + 6));
        for (std::size_t side = 0; side < 2; ++side) {
            for (std::size_t edge = 0; edge < 4; ++edge) {
                node.bbox[side][edge] = ReadS16(p + 8 + side * 8 + edge * 2);
            }
            node.children[side] = ReadU16(p + 24 + side * 2);
        }
    }
    for (std::size_t i = 0; i < m_subsector_count; ++i) {
        const std::uint8_t* p = subsectors.data + i * 4u;
        m_subsectors[i].seg_count = ReadU16(p);
        m_subsectors[i].first_seg = ReadU16(p + 2);
    }
    for (std::size_t i = 0; i < m_seg_count; ++i) {
        const std::uint8_t* p = segs.data + i * 12u;
        m_segs[i].v1 = ReadU16(p);
        m_segs[i].v2 = ReadU16(p + 2);
        m_segs[i].angle = ReadS16(p + 4);
        m_segs[i].linedef = ReadU16(p + 6);
        m_segs[i].side = ReadS16(p + 8);
        m_segs[i].offset = ReadS16(p + 10);
    }
    return true;
}

void WadFile::BuildSectorLines() {
    m_sector_line_count = 0;
    for (std::size_t i = 0; i < m_sector_count; ++i) {
        m_sectors[i].first_line = 0;
        m_sectors[i].line_count = 0;
    }
    // Compte, puis place : les listes restent contigues et indexables.
    for (std::size_t line = 0; line < m_line_count; ++line) {
        const MapLineDef& l = m_lines[line];
        if (l.front >= 0 && static_cast<std::size_t>(l.front) < m_side_count) {
            const std::int16_t sector = m_sides[l.front].sector;
            if (sector >= 0 && static_cast<std::size_t>(sector) < m_sector_count) {
                ++m_sectors[sector].line_count;
            }
        }
        if (l.back >= 0 && static_cast<std::size_t>(l.back) < m_side_count) {
            const std::int16_t sector = m_sides[l.back].sector;
            if (sector >= 0 && static_cast<std::size_t>(sector) < m_sector_count) {
                ++m_sectors[sector].line_count;
            }
        }
    }
    std::uint16_t cursor = 0;
    for (std::size_t i = 0; i < m_sector_count; ++i) {
        m_sectors[i].first_line = cursor;
        cursor = static_cast<std::uint16_t>(cursor + m_sectors[i].line_count);
    }
    if (cursor > MAX_SECTOR_LINES) {
        m_sector_line_count = 0;
        return;
    }
    std::uint16_t fill[MAX_MAP_SECTORS]{};
    for (std::size_t line = 0; line < m_line_count; ++line) {
        const MapLineDef& l = m_lines[line];
        const std::int16_t sectors[2] = {l.front, l.back};
        for (std::size_t s = 0; s < 2; ++s) {
            const std::int16_t side = sectors[s];
            if (side < 0 || static_cast<std::size_t>(side) >= m_side_count) continue;
            const std::int16_t sector = m_sides[side].sector;
            if (sector < 0 || static_cast<std::size_t>(sector) >= m_sector_count) continue;
            MapSector& sec = m_sectors[sector];
            const std::uint16_t offset = static_cast<std::uint16_t>(
                sec.first_line + fill[sector]++);
            if (offset < MAX_SECTOR_LINES) {
                m_sector_lines[offset] = static_cast<std::uint16_t>(line);
            }
        }
    }
    m_sector_line_count = cursor;
}

bool WadFile::ParseMap(const int first_lump) {
    m_vertex_count = 0;
    m_line_count = 0;
    m_side_count = 0;
    m_sector_count = 0;
    m_thing_count = 0;
    m_sector_line_count = 0;
    m_node_count = 0;
    m_subsector_count = 0;
    m_seg_count = 0;

    Lump things{};
    Lump linedefs{};
    Lump sidedefs{};
    Lump vertexes{};
    Lump segs{};
    Lump subsectors{};
    Lump nodes{};
    Lump sectors{};

    for (std::size_t offset = 1; offset <= 10; ++offset) {
        const std::size_t index = static_cast<std::size_t>(first_lump) + offset;
        if (index >= m_count) break;
        const char* name = m_directory[index].name;
        const char* expected = MapLumpOrder(offset - 1);
        if (expected == nullptr || !NameEquals(name, expected)) {
            // Le WAD peut omettre REJECT/BLOCKMAP : on s'arrete au premier
            // morceau qui n'appartient plus a la carte.
            if (offset >= 8) continue;
            break;
        }
        Lump lump = LumpAt(index);
        if (offset == 1) things = lump;
        else if (offset == 2) linedefs = lump;
        else if (offset == 3) sidedefs = lump;
        else if (offset == 4) vertexes = lump;
        else if (offset == 5) segs = lump;
        else if (offset == 6) subsectors = lump;
        else if (offset == 7) nodes = lump;
        else if (offset == 8) sectors = lump;
    }

    if (!things.Valid() || !linedefs.Valid() || !sidedefs.Valid() ||
        !vertexes.Valid() || !sectors.Valid()) {
        return false;
    }
    if (things.size % 10u != 0 || linedefs.size % 14u != 0 ||
        sidedefs.size % 30u != 0 || vertexes.size % 4u != 0 ||
        sectors.size % 26u != 0) {
        return false;
    }

    m_vertex_count = vertexes.size / 4u;
    m_line_count = linedefs.size / 14u;
    m_side_count = sidedefs.size / 30u;
    m_sector_count = sectors.size / 26u;
    m_thing_count = things.size / 10u;
    if (m_vertex_count > MAX_MAP_VERTICES || m_line_count > MAX_MAP_LINES ||
        m_side_count > MAX_MAP_SIDES || m_sector_count > MAX_MAP_SECTORS ||
        m_thing_count > MAX_MAP_THINGS) {
        return false;
    }

    for (std::size_t i = 0; i < m_vertex_count; ++i) {
        const std::uint8_t* p = vertexes.data + i * 4u;
        m_vertices[i].x = FromInt(ReadS16(p));
        m_vertices[i].y = FromInt(ReadS16(p + 2));
    }
    for (std::size_t i = 0; i < m_line_count; ++i) {
        const std::uint8_t* p = linedefs.data + i * 14u;
        MapLineDef& line = m_lines[i];
        line.v1 = ReadU16(p);
        line.v2 = ReadU16(p + 2);
        line.flags = ReadU16(p + 4);
        line.special = ReadU16(p + 6);
        line.tag = ReadU16(p + 8);
        line.front = ReadS16(p + 10);
        line.back = ReadS16(p + 12);
        if (line.v1 >= m_vertex_count || line.v2 >= m_vertex_count ||
            line.front >= static_cast<std::int16_t>(m_side_count) ||
            line.back >= static_cast<std::int16_t>(m_side_count)) {
            return false;
        }
        line.dx = m_vertices[line.v2].x - m_vertices[line.v1].x;
        line.dy = m_vertices[line.v2].y - m_vertices[line.v1].y;
        line.length = Length2D(Vec2{line.dx, line.dy});
    }
    for (std::size_t i = 0; i < m_side_count; ++i) {
        const std::uint8_t* p = sidedefs.data + i * 30u;
        MapSideDef& side = m_sides[i];
        side.texture_offset = ReadS16(p);
        side.row_offset = ReadS16(p + 2);
        CopyName(side.top, reinterpret_cast<const char*>(p + 4));
        CopyName(side.bottom, reinterpret_cast<const char*>(p + 12));
        CopyName(side.middle, reinterpret_cast<const char*>(p + 20));
        side.sector = ReadS16(p + 28);
        if (side.sector >= static_cast<std::int16_t>(m_sector_count)) return false;
    }
    for (std::size_t i = 0; i < m_sector_count; ++i) {
        const std::uint8_t* p = sectors.data + i * 26u;
        MapSector& sector = m_sectors[i];
        sector.floor_height = FromInt(ReadS16(p));
        sector.ceil_height = FromInt(ReadS16(p + 2));
        sector.base_floor = sector.floor_height;
        sector.base_ceil = sector.ceil_height;
        CopyName(sector.floor_tex, reinterpret_cast<const char*>(p + 4));
        CopyName(sector.ceil_tex, reinterpret_cast<const char*>(p + 12));
        sector.light = ReadS16(p + 20);
        sector.special = ReadS16(p + 22);
        sector.tag = ReadS16(p + 24);
        sector.target_height = sector.ceil_height;
        sector.move_direction = 0;
        sector.move_speed = 0;
        sector.wait_ticks = 0;
        sector.kind = 0;
        sector.started = 0;
    }
    for (std::size_t i = 0; i < m_thing_count; ++i) {
        const std::uint8_t* p = things.data + i * 10u;
        MapThing& thing = m_things[i];
        thing.x = FromInt(ReadS16(p));
        thing.y = FromInt(ReadS16(p + 2));
        thing.angle = static_cast<std::int16_t>(AngleFromDegrees(ReadS16(p + 4)));
        thing.type = ReadU16(p + 6);
        thing.flags = ReadU16(p + 8);
    }

    BuildSectorLines();

    if (nodes.Valid() && subsectors.Valid() && segs.Valid()) {
        (void)ParseBsp(nodes, subsectors, segs);
    }
    return true;
}

bool WadFile::ReadMap(const char* name) {
    if (name == nullptr) return false;
    const int index = FindIndex(name);
    if (index < 0) return false;
    CopyName(m_map_name, name);
    return ParseMap(index);
}

bool WadFile::PointInSector(std::size_t sector, Vec2 point) const {
    if (sector >= m_sector_count) return false;
    const MapSector& sec = m_sectors[sector];
    if (sec.line_count == 0) return false;
    for (std::size_t i = 0; i < sec.line_count; ++i) {
        const std::uint16_t line_index = m_sector_lines[sec.first_line + i];
        if (line_index >= m_line_count) continue;
        const MapLineDef& line = m_lines[line_index];
        const MapVertex& v1 = m_vertices[line.v1];
        // Produit vectoriel a precision reduite : les coordonnees Q16.16
        // completees depasseraient 32 bits sur les grands secteurs.
        const Fixed cross = (line.dx >> 16) * ((point.y - v1.y) >> 16) -
                            (line.dy >> 16) * ((point.x - v1.x) >> 16);
        const bool front = line.front >= 0 &&
                           static_cast<std::size_t>(m_sides[line.front].sector) == sector;
        const bool back = line.back >= 0 &&
                          static_cast<std::size_t>(m_sides[line.back].sector) == sector;
        if (front && back) continue; // ligne interne au secteur
        if (front && cross > 0) return false;
        if (back && cross < 0) return false;
        if (!front && !back) continue;
    }
    return true;
}

std::int16_t WadFile::SectorAt(Vec2 point) const {
    if (m_node_count == 0) {
        for (std::size_t i = 0; i < m_sector_count; ++i) {
            if (PointInSector(i, point)) return static_cast<std::int16_t>(i);
        }
        return -1;
    }

    std::uint16_t node_index = static_cast<std::uint16_t>(m_node_count - 1);
    for (std::size_t guard = 0; guard < m_node_count + 4; ++guard) {
        if ((node_index & 0x8000u) != 0) {
            const std::uint16_t sub = static_cast<std::uint16_t>(node_index & 0x7FFFu);
            if (sub >= m_subsector_count) return -1;
            const BspSubSector& ss = m_subsectors[sub];
            for (std::size_t s = 0; s < ss.seg_count; ++s) {
                const std::size_t seg_index = ss.first_seg + s;
                if (seg_index >= m_seg_count) continue;
                const BspSeg& seg = m_segs[seg_index];
                if (seg.linedef >= m_line_count) continue;
                const MapLineDef& line = m_lines[seg.linedef];
                const std::int16_t side_index =
                    seg.side == 0 ? line.front : line.back;
                if (side_index >= 0 &&
                    static_cast<std::size_t>(side_index) < m_side_count) {
                    return m_sides[side_index].sector;
                }
            }
            return -1;
        }
        if (node_index >= m_node_count) return -1;
        const BspNode& node = m_nodes[node_index];
        const Fixed dx = point.x - node.x;
        const Fixed dy = point.y - node.y;
        const Fixed cross = (node.dx >> 16) * (dy >> 16) -
                            (node.dy >> 16) * (dx >> 16);
        const std::size_t side = cross < 0 ? 0u : 1u;
        node_index = node.children[side];
    }
    return -1;
}

std::int16_t WadFile::OtherSector(std::size_t line_index,
                                  std::int16_t from_sector) const {
    if (line_index >= m_line_count) return -1;
    const MapLineDef& line = m_lines[line_index];
    const std::int16_t front =
        line.front >= 0 ? m_sides[line.front].sector : -1;
    const std::int16_t back =
        line.back >= 0 ? m_sides[line.back].sector : -1;
    if (front == from_sector) return back;
    if (back == from_sector) return front;
    return -1;
}

} // namespace doom
