#include "doom/renderer.hpp"

namespace doom {

namespace {

    [[nodiscard]] bool HasTexture(const char* name) {
        return name != nullptr && name[0] != '\0' && name[0] != '-';
    }

    [[nodiscard]] std::int32_t PositiveMod(std::int32_t value, std::int32_t modulus) {
        if (modulus <= 0) return 0;
        std::int32_t result = value % modulus;
        if (result < 0) result += modulus;
        return result;
    }

} // namespace

bool Renderer::Initialise(WadFile& wad, AssetStore& assets) {
    m_wad = &wad;
    m_assets = &assets;
    m_frame = m_frame_storage;
    m_depth = m_depth_storage;
    m_fallback_texture_view.pixels = m_fallback_texture;
    m_fallback_texture_view.width = 64;
    m_fallback_texture_view.height = 64;
    for (std::int32_t y = 0; y < 64; ++y) {
        for (std::int32_t x = 0; x < 64; ++x) {
            const std::uint8_t pixel =
                ((x / 8 + y / 8) & 1) != 0 ? static_cast<std::uint8_t>(80)
                                          : static_cast<std::uint8_t>(81);
            m_fallback_texture[static_cast<std::size_t>(y) * 64u +
                               static_cast<std::size_t>(x)] = pixel;
            m_fallback_flat[static_cast<std::size_t>(y) * 64u +
                            static_cast<std::size_t>(x)] = pixel;
        }
    }
    m_ready = true;
    return true;
}

void Renderer::PrepareMap() {
    if (!m_ready || m_wad == nullptr) return;
    for (std::size_t i = 0; i < MAX_MAP_SIDES; ++i) {
        m_side_top[i] = nullptr;
        m_side_bottom[i] = nullptr;
        m_side_middle[i] = nullptr;
    }
    for (std::size_t i = 0; i < MAX_MAP_SECTORS; ++i) {
        m_sector_floor[i] = nullptr;
        m_sector_ceil[i] = nullptr;
        m_sky[i] = false;
    }
    m_sky_texture = m_assets->SkyTexture();
    if (m_sky_texture == nullptr) m_sky_texture = &m_fallback_texture_view;

    for (std::size_t i = 0; i < m_wad->SideCount(); ++i) {
        const MapSideDef& side = m_wad->Side(i);
        if (HasTexture(side.top)) m_side_top[i] = TextureOrFallback(side.top);
        if (HasTexture(side.bottom)) m_side_bottom[i] = TextureOrFallback(side.bottom);
        if (HasTexture(side.middle)) m_side_middle[i] = TextureOrFallback(side.middle);
    }
    for (std::size_t i = 0; i < m_wad->SectorCount(); ++i) {
        const MapSector& sector = m_wad->Sector(i);
        m_sector_floor[i] = FlatOrFallback(sector.floor_tex);
        m_sky[i] = m_assets->IsSky(sector.ceil_tex);
        m_sector_ceil[i] = m_sky[i] ? nullptr : FlatOrFallback(sector.ceil_tex);
    }
}

const Texture* Renderer::TextureOrFallback(const char* name) const {
    if (m_assets == nullptr || !HasTexture(name)) return &m_fallback_texture_view;
    const Texture* texture = m_assets->TextureNamed(name);
    return texture != nullptr ? texture : &m_fallback_texture_view;
}

const std::uint8_t* Renderer::FlatOrFallback(const char* name) const {
    if (m_assets == nullptr || !HasTexture(name)) return m_fallback_flat;
    const std::uint8_t* flat = m_assets->FlatNamed(name);
    return flat != nullptr ? flat : m_fallback_flat;
}

const Texture* Renderer::WallTexture(const MapSideDef& side, bool upper) const {
    if (upper && HasTexture(side.top)) {
        const Texture* texture = m_assets->TextureNamed(side.top);
        if (texture != nullptr) return texture;
    }
    if (!upper && HasTexture(side.bottom)) {
        const Texture* texture = m_assets->TextureNamed(side.bottom);
        if (texture != nullptr) return texture;
    }
    return &m_fallback_texture_view;
}

void Renderer::BeginFrame(const Camera& camera) {
    m_camera = camera;
    if (m_camera.sector < 0 && m_wad != nullptr) {
        m_camera.sector = m_wad->SectorAt(Vec2{camera.x, camera.y});
    }
    m_dir = Vec2{DirX(camera.angle), DirY(camera.angle)};
    // La droite de l'ecran est la rotation -90 degres du regard.
    m_plane = Vec2{m_dir.y, -m_dir.x};
    m_stats = RenderStats{};
}

void Renderer::Clear() {
    for (std::size_t i = 0; i < static_cast<std::size_t>(VIEW_WIDTH) * FRAME_HEIGHT; ++i) {
        m_frame[i] = 0x000000u;
    }
    for (std::size_t i = 0; i < static_cast<std::size_t>(VIEW_WIDTH) * FRAME_HEIGHT; ++i) {
        m_depth[i] = FAR_DEPTH;
    }
}

std::int16_t Renderer::WallSide(std::size_t line_index,
                                std::int16_t sector) const {
    if (m_wad == nullptr || line_index >= m_wad->LineCount()) return -1;
    const MapLineDef& line = m_wad->Line(line_index);
    if (line.front >= 0 &&
        m_wad->Side(static_cast<std::size_t>(line.front)).sector == sector) {
        return line.front;
    }
    if (line.back >= 0 &&
        m_wad->Side(static_cast<std::size_t>(line.back)).sector == sector) {
        return line.back;
    }
    return -1;
}

bool Renderer::FindNearestLine(const ColumnState& column,
                               std::uint16_t& line_index,
                               Fixed& distance) const {
    if (m_wad == nullptr || column.sector < 0 ||
        static_cast<std::size_t>(column.sector) >= m_wad->SectorCount()) {
        return false;
    }
    const MapSector& sector = m_wad->Sector(static_cast<std::size_t>(column.sector));
    const Fixed min_distance = column.near + 0x1000; // 1/16 unite
    Fixed best = 0x7FFFFFFF;
    std::uint16_t best_line = 0xFFFFu;

    for (std::size_t i = 0; i < sector.line_count; ++i) {
        const std::uint16_t candidate = m_wad->SectorLine(
            static_cast<std::size_t>(column.sector), i);
        if (candidate >= m_wad->LineCount()) continue;
        const MapLineDef& line = m_wad->Line(candidate);
        const MapVertex& v1 = m_wad->Vertex(line.v1);
        const std::int64_t edge_x = line.dx;
        const std::int64_t edge_y = line.dy;
        const std::int64_t ray_x = column.ray.x;
        const std::int64_t ray_y = column.ray.y;
        const std::int64_t denom = ray_x * edge_y - ray_y * edge_x;
        if (denom == 0) continue;
        const std::int64_t rel_x = v1.x - column.origin.x;
        const std::int64_t rel_y = v1.y - column.origin.y;
        const std::int64_t t_cross = rel_x * edge_y - rel_y * edge_x;
        const std::int64_t s_cross = rel_x * ray_y - rel_y * ray_x;

        // t = cross(rel, edge) / cross(ray, edge), en unites de carte.
        const std::int64_t t_whole = t_cross / denom;
        const std::int64_t t_remainder = t_cross % denom;
        const std::int64_t t_scaled =
            t_whole * ONE + (t_remainder * ONE) / denom;
        if (t_scaled <= min_distance) continue;
        const std::int64_t s_scaled = (s_cross * ONE) / denom;
        if (s_scaled < -64 || s_scaled > static_cast<std::int64_t>(ONE) + 64) {
            continue;
        }
        const Fixed t = static_cast<Fixed>(t_scaled);
        if (t < best) {
            best = t;
            best_line = candidate;
        }
    }
    if (best_line == 0xFFFFu) return false;
    line_index = best_line;
    distance = best;
    return true;
}

std::int32_t Renderer::ProjectZ(Fixed z, Fixed distance) const {
    if (distance <= 0) return HORIZON;
    const std::int64_t dz = static_cast<std::int64_t>(z - m_camera.z);
    const std::int64_t numerator = dz * FOCAL;
    return HORIZON - static_cast<std::int32_t>(numerator / distance);
}

void Renderer::DrawSkySpan(std::int32_t x, std::int32_t y0, std::int32_t y1) {
    if (m_sky_texture == nullptr || !m_sky_texture->Valid()) return;
    if (y0 < 0) y0 = 0;
    if (y1 >= VIEW_HEIGHT) y1 = VIEW_HEIGHT - 1;
    if (y0 > y1) return;
    const std::int32_t u =
        ((static_cast<std::int32_t>(m_camera.angle) >> 8) + (x * 64) / VIEW_WIDTH) & 255;
    const std::int32_t vertical_offset = (m_camera.z - FromInt(41)) >> 10;
    for (std::int32_t y = y0; y <= y1; ++y) {
        const std::size_t index = static_cast<std::size_t>(y) * VIEW_WIDTH +
                                  static_cast<std::size_t>(x);
        if (m_depth[index] < FAR_DEPTH) continue;
        std::int32_t v = (y * 128) / VIEW_HEIGHT + vertical_offset;
        v = PositiveMod(v, m_sky_texture->height);
        const std::uint8_t pixel =
            m_sky_texture->pixels[static_cast<std::size_t>(v) *
                                      static_cast<std::size_t>(m_sky_texture->width) +
                                  static_cast<std::size_t>(u)];
        m_frame[index] = m_assets->Color(pixel);
    }
}

void Renderer::DrawPlaneSpan(const ColumnState& column, std::size_t sector_index,
                             Fixed near, Fixed far, bool ceiling) {
    if (m_wad == nullptr || sector_index >= m_wad->SectorCount()) return;
    const MapSector& sector = m_wad->Sector(sector_index);
    const Fixed eye = m_camera.z;

    if (ceiling) {
        if (m_sky[sector_index]) {
            if (far <= 0) return;
            const std::int32_t near_units = near > 0 ? ToInt(near) : 1;
            const std::int32_t far_units = ToInt(far);
            const Fixed dz = sector.ceil_height - eye;
            if (dz <= 0 && near_units > 0) {
                // Un plafond sous l'oeil ne peut pas former de ciel visible.
            }
            std::int32_t y_far = HORIZON;
            if (near > 0) {
                const Fixed dz2 = sector.ceil_height - eye;
                if (dz2 > 0) {
                    y_far = HORIZON - static_cast<std::int32_t>(
                                         (static_cast<std::int64_t>(dz2) * FOCAL) /
                                         (near_units << 16));
                }
            }
            (void)far_units;
            DrawSkySpan(column.screen_x, 0, y_far > 0 ? y_far - 1 : 0);
            return;
        }
        const Fixed z = sector.ceil_height;
        if (z <= eye) return;
        const std::int32_t dz_units = ToInt(z - eye);
        if (dz_units <= 0) return;
        const std::int32_t near_units = near > 0 ? ToInt(near) : 1;
        const std::int32_t far_units = far > 0 ? ToInt(far) : near_units;
        if (far_units <= 0) return;
        const std::int64_t q = static_cast<std::int64_t>(dz_units) * FOCAL;
        std::int32_t y_near = HORIZON - static_cast<std::int32_t>(q / near_units);
        std::int32_t y_far = HORIZON - static_cast<std::int32_t>(q / far_units);
        if (y_near < 0) y_near = 0;
        if (y_far >= HORIZON) y_far = HORIZON - 1;
        for (std::int32_t y = y_near; y <= y_far; ++y) {
            const std::int32_t denominator = HORIZON - y;
            if (denominator <= 0) continue;
            const std::int32_t dist_units =
                static_cast<std::int32_t>(q / denominator);
            if (dist_units <= 0) continue;
            const Fixed distance = FromInt(dist_units);
            if (distance < near || distance > far) continue;
            const Fixed world_x = column.origin.x + Mul(column.ray.x, distance);
            const Fixed world_y = column.origin.y + Mul(column.ray.y, distance);
            const std::int32_t u = (world_x >> 16) & 63;
            const std::int32_t v = (world_y >> 16) & 63;
            const std::size_t index = static_cast<std::size_t>(y) * VIEW_WIDTH +
                                      static_cast<std::size_t>(column.screen_x);
            if (dist_units > m_depth[index]) continue;
            const std::uint8_t pixel = m_sector_ceil[sector_index][static_cast<std::size_t>(v) * 64u +
                                                                  static_cast<std::size_t>(u)];
            const std::int32_t shade = m_assets->ShadeLevel(sector.light, distance);
            m_frame[index] = m_assets->Shaded(pixel, shade);
            m_depth[index] = dist_units;
        }
        return;
    }

    const Fixed z = sector.floor_height;
    if (z >= eye) return;
    const std::int32_t dz_units = ToInt(eye - z);
    if (dz_units <= 0) return;
    const std::int32_t near_units = near > 0 ? ToInt(near) : 1;
    const std::int32_t far_units = far > 0 ? ToInt(far) : near_units;
    if (far_units <= 0) return;
    const std::int64_t q = static_cast<std::int64_t>(dz_units) * FOCAL;
    std::int32_t y_near = HORIZON + static_cast<std::int32_t>(q / near_units);
    std::int32_t y_far = HORIZON + static_cast<std::int32_t>(q / far_units);
    if (y_near >= VIEW_HEIGHT) y_near = VIEW_HEIGHT - 1;
    if (y_far <= HORIZON) y_far = HORIZON + 1;
    for (std::int32_t y = y_far; y <= y_near; ++y) {
        const std::int32_t denominator = y - HORIZON;
        if (denominator <= 0) continue;
        const std::int32_t dist_units = static_cast<std::int32_t>(q / denominator);
        if (dist_units <= 0) continue;
        const Fixed distance = FromInt(dist_units);
        if (distance < near || distance > far) continue;
        const Fixed world_x = column.origin.x + Mul(column.ray.x, distance);
        const Fixed world_y = column.origin.y + Mul(column.ray.y, distance);
        const std::int32_t u = (world_x >> 16) & 63;
        const std::int32_t v = (world_y >> 16) & 63;
        const std::size_t index = static_cast<std::size_t>(y) * VIEW_WIDTH +
                                  static_cast<std::size_t>(column.screen_x);
        if (dist_units > m_depth[index]) continue;
        const std::uint8_t pixel = m_sector_floor[sector_index][static_cast<std::size_t>(v) * 64u +
                                                                static_cast<std::size_t>(u)];
        const std::int32_t shade = m_assets->ShadeLevel(sector.light, distance);
        m_frame[index] = m_assets->Shaded(pixel, shade);
        m_depth[index] = dist_units;
    }
}

void Renderer::DrawWallSpan(const ColumnState& column, std::size_t line_index,
                            std::int16_t side_index, Fixed distance,
                            Fixed z_top, Fixed z_bottom, const Texture* texture,
                            std::int16_t light, bool upper) {
    (void)upper;
    if (texture == nullptr || !texture->Valid() || distance <= 0) return;
    const std::int32_t dist_units = ToInt(distance);
    if (dist_units <= 0) return;
    std::int32_t y_top = ProjectZ(z_top, distance);
    std::int32_t y_bottom = ProjectZ(z_bottom, distance);
    if (y_top > y_bottom) {
        const std::int32_t swap = y_top;
        y_top = y_bottom;
        y_bottom = swap;
    }
    if (y_top < 0) y_top = 0;
    if (y_bottom >= VIEW_HEIGHT) y_bottom = VIEW_HEIGHT - 1;
    if (y_top > y_bottom) return;

    const MapLineDef& line = m_wad->Line(line_index);
    const MapVertex& v1 = m_wad->Vertex(line.v1);
    const Fixed hit_x = column.origin.x +
                        static_cast<Fixed>(static_cast<std::int64_t>(column.ray.x) * dist_units);
    const Fixed hit_y = column.origin.y +
                        static_cast<Fixed>(static_cast<std::int64_t>(column.ray.y) * dist_units);
    const std::int64_t dot =
        static_cast<std::int64_t>(hit_x - v1.x) * line.dx +
        static_cast<std::int64_t>(hit_y - v1.y) * line.dy;
    const std::int32_t u_units =
        (line.length > 0 ? static_cast<std::int32_t>(dot / line.length) >> 16 : 0);
    const MapSideDef& side = m_wad->Side(static_cast<std::size_t>(side_index));
    const std::int32_t tex_x = PositiveMod(u_units + side.texture_offset, texture->width);

    const std::int32_t shade = m_assets->ShadeLevel(light, distance);
    for (std::int32_t y = y_top; y <= y_bottom; ++y) {
        // z au centre du pixel : la texture suit le plan vertical du mur.
        const Fixed z_world = m_camera.z +
                              static_cast<Fixed>((static_cast<std::int64_t>(HORIZON - y) *
                                                  distance) /
                                                 FOCAL);
        const std::int32_t v_units = ToInt(z_top - z_world) + side.row_offset;
        const std::int32_t tex_y = PositiveMod(v_units, texture->height);
        const std::size_t index = static_cast<std::size_t>(y) * VIEW_WIDTH +
                                  static_cast<std::size_t>(column.screen_x);
        if (dist_units > m_depth[index]) continue;
        const std::uint8_t pixel =
            texture->pixels[static_cast<std::size_t>(tex_y) *
                                static_cast<std::size_t>(texture->width) +
                            static_cast<std::size_t>(tex_x)];
        m_frame[index] = m_assets->Shaded(pixel, shade);
        m_depth[index] = dist_units;
    }
}

void Renderer::RenderColumn(std::int32_t x, Vec2 ray) {
    ColumnState column{};
    column.origin = Vec2{m_camera.x, m_camera.y};
    column.ray = ray;
    column.screen_x = x;
    column.sector = m_camera.sector;
    column.near = 0;
    if (column.sector < 0) {
        column.sector = m_wad->SectorAt(column.origin);
        if (column.sector < 0) return;
    }

    for (std::size_t step = 0; step < 40; ++step) {
        std::uint16_t line_index = 0;
        Fixed distance = 0;
        if (!FindNearestLine(column, line_index, distance)) {
            DrawPlaneSpan(column, static_cast<std::size_t>(column.sector),
                          column.near, FromInt(16384), false);
            DrawPlaneSpan(column, static_cast<std::size_t>(column.sector),
                          column.near, FromInt(16384), true);
            break;
        }

        const std::size_t sector_index = static_cast<std::size_t>(column.sector);
        DrawPlaneSpan(column, sector_index, column.near, distance, false);
        DrawPlaneSpan(column, sector_index, column.near, distance, true);

        const std::int16_t side_index = WallSide(line_index, column.sector);
        if (side_index < 0) break;
        const std::int16_t back_sector = m_wad->OtherSector(line_index, column.sector);
        const MapSideDef& side = m_wad->Side(static_cast<std::size_t>(side_index));
        const MapSector& front = m_wad->Sector(sector_index);

        // Un mur plein, ou une porte fermee (pas d'ouverture).
        if (back_sector < 0) {
            const Texture* texture =
                m_side_middle[static_cast<std::size_t>(side_index)];
            if (texture == nullptr) texture = TextureOrFallback(side.middle);
            DrawWallSpan(column, line_index, side_index, distance,
                         front.ceil_height, front.floor_height, texture,
                         front.light, false);
            ++m_stats.walls;
            break;
        }

        const MapSector& back = m_wad->Sector(static_cast<std::size_t>(back_sector));
        const Fixed lower_top = back.floor_height;
        const Fixed lower_bottom = front.floor_height;
        const Fixed upper_top = front.ceil_height;
        const Fixed upper_bottom = back.ceil_height;
        const Fixed opening_low = lower_top > lower_bottom ? lower_top : lower_bottom;
        const Fixed opening_high = upper_bottom < upper_top ? upper_bottom : upper_top;

        if (opening_high <= opening_low) {
            const Texture* texture =
                m_side_middle[static_cast<std::size_t>(side_index)];
            if (texture == nullptr && HasTexture(side.top)) {
                texture = m_side_top[static_cast<std::size_t>(side_index)];
            }
            if (texture == nullptr) texture = &m_fallback_texture_view;
            DrawWallSpan(column, line_index, side_index, distance,
                         front.ceil_height, front.floor_height, texture,
                         front.light, false);
            ++m_stats.walls;
            break;
        }

        if (back.floor_height > front.floor_height) {
            const Texture* texture =
                m_side_bottom[static_cast<std::size_t>(side_index)];
            if (texture == nullptr) texture = TextureOrFallback(side.bottom);
            DrawWallSpan(column, line_index, side_index, distance,
                         back.floor_height, front.floor_height, texture,
                         front.light, false);
        }
        if (back.ceil_height < front.ceil_height &&
            !(m_sky[sector_index] && m_sky[static_cast<std::size_t>(back_sector)])) {
            const Texture* texture =
                m_side_top[static_cast<std::size_t>(side_index)];
            if (texture == nullptr) texture = TextureOrFallback(side.top);
            DrawWallSpan(column, line_index, side_index, distance,
                         front.ceil_height, back.ceil_height, texture,
                         front.light, true);
        }

        column.sector = back_sector;
        column.near = distance;
        ++m_stats.portals;
    }
}

void Renderer::RenderWorld() {
    if (!m_ready || m_wad == nullptr) return;
    if (m_camera.sector < 0) {
        m_camera.sector = m_wad->SectorAt(Vec2{m_camera.x, m_camera.y});
    }
    for (std::int32_t x = 0; x < VIEW_WIDTH; ++x) {
        const Fixed camera_x =
            static_cast<Fixed>((static_cast<std::int64_t>(2 * x + 1 - VIEW_WIDTH) << 16) /
                               VIEW_WIDTH);
        const Vec2 ray{
            m_dir.x + Mul(m_plane.x, camera_x),
            m_dir.y + Mul(m_plane.y, camera_x),
        };
        RenderColumn(x, ray);
        ++m_stats.columns;
    }
}

void Renderer::Finish() {
}

std::int32_t Renderer::SpriteRotation(Vec2 position, Angle thing_angle) const {
    const Vec2 delta{position.x - m_camera.x, position.y - m_camera.y};
    const Angle to_thing = PointToAngle(delta);
    const Angle raw = static_cast<Angle>(to_thing - thing_angle + 36864u);
    return 1 + static_cast<std::int32_t>((raw >> 13) & 7u);
}

bool Renderer::DrawSprite(Vec2 position, Fixed z, Angle thing_angle,
                          const Patch& patch, std::int16_t light, bool shadow) {
    (void)thing_angle;
    if (!patch.Valid() || m_wad == nullptr) return false;
    const Vec2 delta{position.x - m_camera.x, position.y - m_camera.y};
    const Fixed forward = Dot(delta, m_dir);
    if (forward < ONE / 8) return false;
    const Fixed right = Dot(delta, m_plane);
    const Fixed scale = Div(FromInt(FOCAL), forward);
    const std::int32_t center = VIEW_WIDTH / 2 + ToInt(Mul(right, scale));
    const std::int32_t width = ToInt(Mul(FromInt(patch.width), scale));
    const std::int32_t height = ToInt(Mul(FromInt(patch.height), scale));
    if (width <= 0 || height <= 0) return false;
    std::int32_t left = center - ToInt(Mul(FromInt(patch.left), scale));
    const std::int32_t bottom = ProjectZ(z, forward);
    const std::int32_t top = bottom - height;
    if (left >= VIEW_WIDTH || left + width <= 0) return false;
    if (top >= VIEW_HEIGHT || bottom < 0) return false;

    const std::int32_t dist_units = ToInt(forward);
    const std::int32_t shade = m_assets->ShadeLevel(light, forward);
    const std::int32_t x0 = left < 0 ? 0 : left;
    const std::int32_t x1 = (left + width) > VIEW_WIDTH ? VIEW_WIDTH - 1 : left + width - 1;
    const std::int32_t y0 = top < 0 ? 0 : top;
    const std::int32_t y1 = (bottom) >= VIEW_HEIGHT ? VIEW_HEIGHT - 1 : bottom;
    if (x0 > x1 || y0 > y1) return false;

    for (std::int32_t y = y0; y <= y1; ++y) {
        const std::int32_t v = ((y - top) * patch.height) / height;
        if (v < 0 || v >= patch.height) continue;
        for (std::int32_t x = x0; x <= x1; ++x) {
            if (shadow && (((x + y) & 1) != 0)) continue;
            const std::int32_t u = ((x - left) * patch.width) / width;
            if (u < 0 || u >= patch.width) continue;
            const std::int16_t pixel = patch.Pixel(u, v);
            if (pixel < 0) continue;
            const std::size_t index = static_cast<std::size_t>(y) * VIEW_WIDTH +
                                      static_cast<std::size_t>(x);
            if (dist_units > m_depth[index]) continue;
            m_frame[index] = m_assets->Shaded(static_cast<std::uint8_t>(pixel), shade);
            m_depth[index] = dist_units;
        }
    }
    ++m_stats.sprites;
    return true;
}

void Renderer::BlitPatch(const Patch& patch, std::int32_t x, std::int32_t y,
                         std::int32_t shade, bool flip) {
    if (!patch.Valid()) return;
    for (std::int32_t py = 0; py < patch.height; ++py) {
        const std::int32_t destination_y = y + py;
        if (destination_y < 0 || destination_y >= FRAME_HEIGHT) continue;
        for (std::int32_t px = 0; px < patch.width; ++px) {
            const std::int32_t destination_x = x + px;
            if (destination_x < 0 || destination_x >= VIEW_WIDTH) continue;
            const std::int32_t source_x = flip ? patch.width - 1 - px : px;
            const std::int16_t pixel = patch.Pixel(source_x, py);
            if (pixel < 0) continue;
            const std::size_t index = static_cast<std::size_t>(destination_y) * VIEW_WIDTH +
                                      static_cast<std::size_t>(destination_x);
            m_frame[index] = m_assets->Shaded(static_cast<std::uint8_t>(pixel), shade);
        }
    }
}

void Renderer::FillRect(std::int32_t x, std::int32_t y, std::int32_t width,
                        std::int32_t height, std::uint32_t color) {
    if (x < 0) {
        width += x;
        x = 0;
    }
    if (y < 0) {
        height += y;
        y = 0;
    }
    if (x + width > VIEW_WIDTH) width = VIEW_WIDTH - x;
    if (y + height > FRAME_HEIGHT) height = FRAME_HEIGHT - y;
    if (width <= 0 || height <= 0) return;
    for (std::int32_t row = 0; row < height; ++row) {
        for (std::int32_t column = 0; column < width; ++column) {
            m_frame[static_cast<std::size_t>(y + row) * VIEW_WIDTH +
                    static_cast<std::size_t>(x + column)] = color;
        }
    }
}

} // namespace doom
