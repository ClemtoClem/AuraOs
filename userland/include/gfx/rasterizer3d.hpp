#pragma once

/**
 * @file rasterizer3d.hpp
 * @brief Pipeline 3D logiciel : transformation, projection, z-buffer, Gouraud.
 *
 * Le backend est volontairement logiciel : AuraOS n'a ni GPU ni Vulkan. Cette
 * interface reprend la séparation d'un pipeline graphique (vertex transform,
 * primitive assembly, rasterisation, fragment) et peut recevoir plus tard un
 * backend Vulkan/GPU derrière le même contrat.
 */

#include <cstddef>
#include <cstdint>

#include "gfx/canvas.hpp"
#include "gfx/color.hpp"
#include "gfx/math3d.hpp"

namespace aura::gfx {

    struct Mesh3D {
        const Vec3* positions = nullptr;
        std::size_t vertex_count = 0;
        const std::uint16_t* indices = nullptr;
        std::size_t index_count = 0;
    };

    using FragmentShader3D = Color (*)(Color color, int32_t depth, void* user);

    class Rasterizer3D {
    public:
        /// `depth` doit contenir `width * height` elements.
        bool Begin(Canvas& canvas, std::int32_t* depth, std::int32_t width,
                   std::int32_t height);
        void ClearDepth();

        void DrawIndexed(const Mesh3D& mesh, const Mat4& model_view_projection,
                         Color color, FragmentShader3D fragment = nullptr,
                         void* user = nullptr);
        void DrawTriangle(Vec3 a, Vec3 b, Vec3 c, const Mat4& mvp,
                          Color color, FragmentShader3D fragment = nullptr,
                          void* user = nullptr);

        void SetViewport(std::int32_t x, std::int32_t y, std::int32_t width,
                         std::int32_t height);

    public:
        struct Projected {
            std::int32_t x = 0;
            std::int32_t y = 0;
            std::int32_t z = 0;
            bool visible = false;
        };

    private:
        [[nodiscard]] Projected Project(const Vec3& position, const Mat4& mvp) const;
        void Triangle(const Projected& a, const Projected& b, const Projected& c,
                      Color color, FragmentShader3D fragment, void* user);

        Canvas* m_canvas = nullptr;
        std::int32_t* m_depth = nullptr;
        std::int32_t m_width = 0;
        std::int32_t m_height = 0;
        std::int32_t m_x = 0;
        std::int32_t m_y = 0;
    };

} /* namespace aura::gfx */
