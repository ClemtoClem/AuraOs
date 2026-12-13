/**
 * @file test_gfx.cpp
 * @brief Etats de rendu SDL_Renderer : viewport, clip, blend, texture.
 */

#include "gfx/canvas.hpp"
#include "gfx/frame.hpp"
#include "gfx/math3d.hpp"
#include "gfx/rasterizer3d.hpp"
#include "gfx/surface.hpp"

#include "test/framework.hpp"

namespace {

    namespace gfx = aura::gfx;

    [[nodiscard]] std::uint32_t Raw(const std::uint32_t* pixels,
                                    std::int32_t stride, std::int32_t x,
                                    std::int32_t y) {
        return pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(stride) +
                      static_cast<std::size_t>(x)];
    }

}

REGISTER_TEST(gfx, viewport_et_clip, aura::kernel::test::Phase::Userland, 30) {
    std::uint32_t pixels[64]{};
    gfx::Canvas canvas{pixels, 8, 8, 8};
    canvas.Clear(gfx::Color::Rgb(0x000000));
    canvas.SetViewport(gfx::Rect<std::int32_t>{2, 2, 4, 4});
    canvas.SetClipRect(gfx::Rect<std::int32_t>{3, 3, 2, 2});
    canvas.FillRect(gfx::Rect<std::int32_t>{0, 0, 10, 10},
                    gfx::Color::Rgb(0xFFFFFF));

    KTEST_EXPECT_EQ(Raw(pixels, 8, 3, 3), 0x00FFFFFFu);
    KTEST_EXPECT_EQ(Raw(pixels, 8, 4, 4), 0x00FFFFFFu);
    KTEST_EXPECT_EQ(Raw(pixels, 8, 2, 2), 0x00000000u);
    KTEST_EXPECT_EQ(Raw(pixels, 8, 5, 3), 0x00000000u);
    KTEST_EXPECT_EQ(Raw(pixels, 8, 3, 5), 0x00000000u);

    canvas.ClearViewport();
    canvas.ClearClipRect();
    canvas.Clear(gfx::Color::Rgb(0x000000));
    canvas.PushClip(gfx::Rect<std::int32_t>{2, 2, 2, 2});
    canvas.FillRect(gfx::Rect<std::int32_t>{0, 0, 8, 8},
                    gfx::Color::Rgb(0xFF0000));
    canvas.PopClip();
    KTEST_EXPECT_EQ(Raw(pixels, 8, 2, 2), 0x00FF0000u);
    KTEST_EXPECT_EQ(Raw(pixels, 8, 1, 2), 0x00000000u);
    KTEST_EXPECT_EQ(Raw(pixels, 8, 4, 2), 0x00000000u);

    canvas.FillRect(gfx::Rect<std::int32_t>{6, 6, 1, 1},
                    gfx::Color::Rgb(0x00FF00));
    KTEST_EXPECT_EQ(Raw(pixels, 8, 6, 6), 0x0000FF00u);
}

REGISTER_TEST(gfx, modes_de_melange, aura::kernel::test::Phase::Userland, 40) {
    std::uint32_t pixels[16]{};
    gfx::Canvas canvas{pixels, 4, 4, 4};

    canvas.Clear(gfx::Color::Rgb(0x000000));
    canvas.SetBlendMode(gfx::BlendMode::Add);
    canvas.FillRect(gfx::Rect<std::int32_t>{0, 0, 2, 2},
                    gfx::Color::Rgb(0xFF0000));
    canvas.FillRect(gfx::Rect<std::int32_t>{0, 0, 2, 2},
                    gfx::Color::Rgb(0x0000FF));
    KTEST_EXPECT_EQ(Raw(pixels, 4, 0, 0), 0x00FF00FFu);

    canvas.SetBlendMode(gfx::BlendMode::Mod);
    canvas.Clear(gfx::Color::Rgb(0xFFFFFF));
    canvas.FillRect(gfx::Rect<std::int32_t>{0, 0, 1, 1},
                    gfx::Color::Rgb(0x808080));
    KTEST_EXPECT_EQ(Raw(pixels, 4, 0, 0), 0x00808080u);

    canvas.SetBlendMode(gfx::BlendMode::Blend);
    canvas.Clear(gfx::Color::Rgb(0x000000));
    canvas.SetDrawAlpha(128);
    canvas.FillRect(gfx::Rect<std::int32_t>{0, 0, 1, 1},
                    gfx::Color::Rgb(0xFFFFFF));
    const std::uint32_t blended = Raw(pixels, 4, 0, 0);
    KTEST_EXPECT_GE(blended, 0x007F7F7Fu);
    KTEST_EXPECT_LE(blended, 0x00808080u);
    canvas.SetDrawAlpha(255);
}

namespace {

    gfx::Color ShaderVert(gfx::Color color, std::int32_t depth, void* user) {
        (void)depth;
        (void)user;
        color.green = 255;
        return color;
    }

}

REGISTER_TEST(gfx, pipeline_3d, aura::kernel::test::Phase::Userland, 46) {
    std::uint32_t pixels[16 * 16]{};
    std::int32_t depth[16 * 16]{};
    gfx::Canvas canvas{pixels, 16, 16, 16};
    canvas.Clear(gfx::Color::Rgb(0x000000));
    gfx::Rasterizer3D rasterizer;
    KTEST_ASSERT(rasterizer.Begin(canvas, depth, 16, 16));
    rasterizer.ClearDepth();

    const gfx::Vec3 vertices[3] = {
        {-gfx::FIXED_ONE, -gfx::FIXED_ONE, -gfx::FIXED_ONE},
        {gfx::FIXED_ONE, -gfx::FIXED_ONE, -gfx::FIXED_ONE},
        {0, gfx::FIXED_ONE, -gfx::FIXED_ONE},
    };
    const std::uint16_t indices[3] = {0, 1, 2};
    const gfx::Mesh3D mesh{vertices, 3, indices, 3};
    rasterizer.DrawIndexed(mesh, gfx::Mat4::Identity(),
                           gfx::Color::Rgb(0xFF0000), &ShaderVert, nullptr);
    KTEST_EXPECT_EQ(Raw(pixels, 16, 8, 8), 0x00FFFF00u);

    // Un triangle plus lointain ne doit pas ecraser le premier.
    const gfx::Vec3 far_vertices[3] = {
        {-gfx::FIXED_ONE, -gfx::FIXED_ONE, 0},
        {gfx::FIXED_ONE, -gfx::FIXED_ONE, 0},
        {0, gfx::FIXED_ONE, 0},
    };
    const gfx::Mesh3D far_mesh{far_vertices, 3, indices, 3};
    rasterizer.DrawIndexed(far_mesh, gfx::Mat4::Identity(),
                           gfx::Color::Rgb(0x0000FF), nullptr, nullptr);
    KTEST_EXPECT_EQ(Raw(pixels, 16, 8, 8), 0x00FFFF00u);

    // Une rotation change la projection et donc le tampon.
    const std::uint64_t before = canvas.Checksum();
    const gfx::Mat4 rotation = gfx::Mat4::RotationY(35);
    rasterizer.DrawIndexed(mesh, rotation, gfx::Color::Rgb(0x00FF00), nullptr,
                           nullptr);
    KTEST_EXPECT_NE(canvas.Checksum(), before);
}

REGISTER_TEST(gfx, maths_fixe_3d, aura::kernel::test::Phase::Userland, 44) {
    const gfx::Mat4 rotation = gfx::Mat4::RotationY(90);
    const gfx::Vec4 point = rotation * gfx::Vec4{gfx::FIXED_ONE, 0, 0,
                                                  gfx::FIXED_ONE};
    KTEST_EXPECT_GE(point.x, -4096);
    KTEST_EXPECT_LE(point.x, 4096);
    KTEST_EXPECT_LE(point.z, -60000);
    KTEST_EXPECT_GE(point.z, -70000);
}

REGISTER_TEST(gfx, surface_pitch, aura::kernel::test::Phase::Userland, 48) {
    std::uint32_t source[8] = {0x00FF0000u, 0x0000FF00u, 0x00BADBADu, 0x00BADBADu,
                               0x000000FFu, 0x00FFFFFFu, 0x00BADBADu, 0x00BADBADu};
    const gfx::Surface surface{source, 2, 2, 4, gfx::PixelFormat::XRGB8888};
    KTEST_EXPECT_EQ(surface.Pitch(), 16);
    KTEST_EXPECT_EQ(surface.Pixel(0, 0).Xrgb(), 0x00FF0000u);
    KTEST_EXPECT_EQ(surface.Pixel(1, 0).Xrgb(), 0x0000FF00u);
    KTEST_EXPECT_EQ(surface.Pixel(0, 1).Xrgb(), 0x000000FFu);
    KTEST_EXPECT_EQ(surface.Pixel(1, 1).Xrgb(), 0x00FFFFFFu);

    std::uint32_t target[4]{};
    gfx::Canvas canvas{target, 2, 2, 2};
    gfx::Texture texture{surface};
    canvas.DrawTexture(texture, gfx::Rect<std::int32_t>{0, 0, 2, 2});
    KTEST_EXPECT_EQ(Raw(target, 2, 0, 1), 0x000000FFu);
}

REGISTER_TEST(gfx, cadence_vsync, aura::kernel::test::Phase::Userland, 45) {
    gfx::FramePacer pacer;
    pacer.Configure(gfx::VSyncMode::EveryRefresh, 60);
    pacer.MarkPresented(1000);
    KTEST_EXPECT_EQ(pacer.IntervalMs(), 16u);
    KTEST_EXPECT_EQ(pacer.DelayMs(1005), 11u);
    KTEST_EXPECT_EQ(pacer.DelayMs(1016), 0u);
    pacer.Configure(gfx::VSyncMode::EverySecondRefresh, 60);
    KTEST_EXPECT_EQ(pacer.IntervalMs(), 32u);
    pacer.Configure(gfx::VSyncMode::Disabled, 60);
    KTEST_EXPECT_EQ(pacer.DelayMs(1017), 0u);
}

REGISTER_TEST(gfx, texture_surface, aura::kernel::test::Phase::Userland, 50) {
    std::uint32_t texture_pixels[4] = {0x00FF0000u, 0x0000FF00u,
                                       0x000000FFu, 0x00FFFFFFu};
    gfx::Surface surface{texture_pixels, 2, 2, 2, gfx::PixelFormat::XRGB8888};
    gfx::Texture texture{surface};
    texture.SetScaleMode(gfx::ScaleMode::Nearest);

    std::uint32_t pixels[16]{};
    gfx::Canvas canvas{pixels, 4, 4, 4};
    canvas.Clear(gfx::Color::Rgb(0x000000));
    canvas.DrawTexture(texture, gfx::Rect<std::int32_t>{0, 0, 4, 4});
    KTEST_EXPECT_EQ(Raw(pixels, 4, 0, 0), 0x00FF0000u);
    KTEST_EXPECT_EQ(Raw(pixels, 4, 2, 0), 0x0000FF00u);
    KTEST_EXPECT_EQ(Raw(pixels, 4, 0, 2), 0x000000FFu);
    KTEST_EXPECT_EQ(Raw(pixels, 4, 3, 3), 0x00FFFFFFu);

    texture.SetColorMod(gfx::Color::Rgb(0x00FF00));
    canvas.Clear(gfx::Color::Rgb(0x000000));
    canvas.DrawTexture(texture, gfx::Rect<std::int32_t>{0, 0, 2, 2});
    KTEST_EXPECT_EQ(Raw(pixels, 4, 0, 0), 0x00000000u);
    KTEST_EXPECT_EQ(Raw(pixels, 4, 1, 0), 0x0000FF00u);
}
