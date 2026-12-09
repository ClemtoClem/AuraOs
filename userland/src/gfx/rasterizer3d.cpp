#include "gfx/rasterizer3d.hpp"

namespace aura::gfx {

namespace {

    [[nodiscard]] std::int64_t Edge(const Rasterizer3D::Projected& a,
                                     const Rasterizer3D::Projected& b,
                                     std::int32_t x, std::int32_t y) {
        return static_cast<std::int64_t>(x - a.x) * (b.y - a.y) -
               static_cast<std::int64_t>(y - a.y) * (b.x - a.x);
    }

} /* namespace */

bool Rasterizer3D::Begin(Canvas& canvas, std::int32_t* depth,
                         std::int32_t width, std::int32_t height) {
    if (!canvas.IsValid() || depth == nullptr || width <= 0 || height <= 0) {
        m_canvas = nullptr;
        return false;
    }
    m_canvas = &canvas;
    m_depth = depth;
    m_width = width;
    m_height = height;
    SetViewport(0, 0, width, height);
    return true;
}

void Rasterizer3D::SetViewport(std::int32_t x, std::int32_t y,
                               std::int32_t width, std::int32_t height) {
    if (width < 1) width = 1;
    if (height < 1) height = 1;
    m_x = x;
    m_y = y;
    m_width = width;
    m_height = height;
}

void Rasterizer3D::ClearDepth() {
    if (m_depth == nullptr) return;
    for (std::int32_t index = 0; index < m_width * m_height; ++index) {
        m_depth[index] = 0x7FFFFFFF;
    }
}

Rasterizer3D::Projected Rasterizer3D::Project(const Vec3& position,
                                               const Mat4& mvp) const {
    Projected result{};
    const Vec4 clip = mvp * Vec4{position.x, position.y, position.z, FIXED_ONE};
    if (clip.w <= 0) return result;
    const Fixed ndc_x = Div(clip.x, clip.w);
    const Fixed ndc_y = Div(clip.y, clip.w);
    const Fixed ndc_z = Div(clip.z, clip.w);
    result.x = m_x + static_cast<std::int32_t>(
                           (static_cast<std::int64_t>(ndc_x + FIXED_ONE) *
                            (m_width - 1)) /
                           (2 * FIXED_ONE));
    result.y = m_y + static_cast<std::int32_t>(
                           (static_cast<std::int64_t>(FIXED_ONE - ndc_y) *
                            (m_height - 1)) /
                           (2 * FIXED_ONE));
    result.z = ndc_z;
    result.visible = true;
    return result;
}

void Rasterizer3D::Triangle(const Projected& a, const Projected& b,
                            const Projected& c, Color color,
                            FragmentShader3D fragment, void* user) {
    if (!a.visible || !b.visible || !c.visible) return;
    std::int64_t area = Edge(a, b, c.x, c.y);
    if (area == 0) return;
    if (area < 0) {
        // Reordonne pour que l'aire soit positive.
        return Triangle(a, c, b, color, fragment, user);
    }
    std::int32_t min_x = a.x < b.x ? (a.x < c.x ? a.x : c.x) : (b.x < c.x ? b.x : c.x);
    std::int32_t max_x = a.x > b.x ? (a.x > c.x ? a.x : c.x) : (b.x > c.x ? b.x : c.x);
    std::int32_t min_y = a.y < b.y ? (a.y < c.y ? a.y : c.y) : (b.y < c.y ? b.y : c.y);
    std::int32_t max_y = a.y > b.y ? (a.y > c.y ? a.y : c.y) : (b.y > c.y ? b.y : c.y);
    if (min_x < m_x) min_x = m_x;
    if (min_y < m_y) min_y = m_y;
    if (max_x >= m_x + m_width) max_x = m_x + m_width - 1;
    if (max_y >= m_y + m_height) max_y = m_y + m_height - 1;
    if (min_x > max_x || min_y > max_y) return;

    for (std::int32_t y = min_y; y <= max_y; ++y) {
        for (std::int32_t x = min_x; x <= max_x; ++x) {
            const std::int64_t w0 = Edge(b, c, x, y);
            const std::int64_t w1 = Edge(c, a, x, y);
            const std::int64_t w2 = Edge(a, b, x, y);
            if (w0 < 0 || w1 < 0 || w2 < 0) continue;
            const std::int32_t depth = static_cast<std::int32_t>(
                (static_cast<std::int64_t>(a.z) * w0 +
                 static_cast<std::int64_t>(b.z) * w1 +
                 static_cast<std::int64_t>(c.z) * w2) /
                area);
            const std::int32_t local_x = x - m_x;
            const std::int32_t local_y = y - m_y;
            std::int32_t& target_depth =
                m_depth[static_cast<std::size_t>(local_y) *
                            static_cast<std::size_t>(m_width) +
                        static_cast<std::size_t>(local_x)];
            if (depth > target_depth) continue;
            target_depth = depth;
            Color pixel = color;
            if (fragment != nullptr) pixel = fragment(color, depth, user);
            m_canvas->SetPixel(x, y, pixel);
        }
    }
}

void Rasterizer3D::DrawTriangle(Vec3 a, Vec3 b, Vec3 c, const Mat4& mvp,
                                Color color, FragmentShader3D fragment,
                                void* user) {
    if (m_canvas == nullptr) return;
    Triangle(Project(a, mvp), Project(b, mvp), Project(c, mvp), color, fragment,
             user);
}

void Rasterizer3D::DrawIndexed(const Mesh3D& mesh,
                               const Mat4& model_view_projection, Color color,
                               FragmentShader3D fragment, void* user) {
    if (mesh.positions == nullptr || mesh.indices == nullptr ||
        mesh.index_count < 3) {
        return;
    }
    for (std::size_t index = 0; index + 2 < mesh.index_count; index += 3) {
        const std::uint16_t ia = mesh.indices[index];
        const std::uint16_t ib = mesh.indices[index + 1];
        const std::uint16_t ic = mesh.indices[index + 2];
        if (ia >= mesh.vertex_count || ib >= mesh.vertex_count ||
            ic >= mesh.vertex_count) {
            continue;
        }
        DrawTriangle(mesh.positions[ia], mesh.positions[ib], mesh.positions[ic],
                     model_view_projection, color, fragment, user);
    }
}

} /* namespace aura::gfx */
