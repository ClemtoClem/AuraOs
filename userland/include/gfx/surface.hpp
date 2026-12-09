#pragma once

/**
 * @file surface.hpp
 * @brief Surface et texture logicielles, inspirées de SDL_Surface/SDL_Texture.
 *
 * AuraOS ne possède pas encore de backend GPU : une texture est une vue sur
 * une surface XRGB8888 ou ARGB8888, avec les mêmes états que SDL_Texture
 * (modulation de couleur, alpha, mode de mélange, filtre). Les tampons sont
 * fournis par l'appelant ; aucun objet n'alloue.
 */

#include <cstddef>
#include <cstdint>

#include "gfx/color.hpp"
#include "gfx/geometry.hpp"

namespace aura::gfx {

    enum class PixelFormat : std::uint8_t { XRGB8888, ARGB8888 };

    enum class BlendMode : std::uint8_t { None, Blend, Add, Mod };

    enum class ScaleMode : std::uint8_t { Nearest, Linear };

    class Surface {
    public:
        constexpr Surface() = default;
        constexpr Surface(std::uint32_t* pixels, std::int32_t width,
                          std::int32_t height, std::int32_t stride_pixels = 0,
                          PixelFormat format = PixelFormat::XRGB8888)
            : m_pixels(pixels), m_width(width), m_height(height),
              m_stride(stride_pixels > 0 ? stride_pixels : width), m_format(format) {}

        [[nodiscard]] bool Valid() const {
            return m_pixels != nullptr && m_width > 0 && m_height > 0 &&
                   m_stride >= m_width;
        }
        [[nodiscard]] std::uint32_t* Pixels() const { return m_pixels; }
        [[nodiscard]] std::int32_t Width() const { return m_width; }
        [[nodiscard]] std::int32_t Height() const { return m_height; }
        [[nodiscard]] std::int32_t Pitch() const { return m_stride * 4; }
        [[nodiscard]] std::int32_t Stride() const { return m_stride; }
        [[nodiscard]] PixelFormat Format() const { return m_format; }

        [[nodiscard]] Color Pixel(std::int32_t x, std::int32_t y) const {
            if (!Valid() || x < 0 || y < 0 || x >= m_width || y >= m_height) {
                return Color{};
            }
            const std::uint32_t word = m_pixels[static_cast<std::size_t>(y) *
                                                    static_cast<std::size_t>(m_stride) +
                                                static_cast<std::size_t>(x)];
            const std::uint8_t alpha =
                m_format == PixelFormat::ARGB8888
                    ? static_cast<std::uint8_t>((word >> 24) & 0xFF)
                    : 255;
            return Color{static_cast<std::uint8_t>((word >> 16) & 0xFF),
                         static_cast<std::uint8_t>((word >> 8) & 0xFF),
                         static_cast<std::uint8_t>(word & 0xFF), alpha};
        }

        void SetPixel(std::int32_t x, std::int32_t y, Color color) {
            if (!Valid() || x < 0 || y < 0 || x >= m_width || y >= m_height) {
                return;
            }
            m_pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(m_stride) +
                     static_cast<std::size_t>(x)] =
                (static_cast<std::uint32_t>(m_format == PixelFormat::ARGB8888
                                                ? color.alpha
                                                : 0)
                 << 24) |
                color.Xrgb();
        }

        void Fill(Color color) {
            for (std::int32_t y = 0; y < m_height; ++y) {
                for (std::int32_t x = 0; x < m_width; ++x) SetPixel(x, y, color);
            }
        }

    private:
        std::uint32_t* m_pixels = nullptr;
        std::int32_t m_width = 0;
        std::int32_t m_height = 0;
        std::int32_t m_stride = 0;
        PixelFormat m_format = PixelFormat::XRGB8888;
    };

    class Texture {
    public:
        constexpr Texture() = default;
        explicit Texture(const Surface& surface) : m_surface(surface) {}

        void SetSurface(const Surface& surface) { m_surface = surface; }
        [[nodiscard]] const Surface& GetSurface() const { return m_surface; }
        [[nodiscard]] std::int32_t Width() const { return m_surface.Width(); }
        [[nodiscard]] std::int32_t Height() const { return m_surface.Height(); }

        void SetColorMod(Color color) { m_color_mod = color; }
        [[nodiscard]] Color ColorMod() const { return m_color_mod; }
        void SetAlphaMod(std::uint8_t alpha) { m_alpha_mod = alpha; }
        [[nodiscard]] std::uint8_t AlphaMod() const { return m_alpha_mod; }
        void SetBlendMode(BlendMode mode) { m_blend = mode; }
        [[nodiscard]] BlendMode GetBlendMode() const { return m_blend; }
        void SetScaleMode(ScaleMode mode) { m_scale_mode = mode; }
        [[nodiscard]] ScaleMode GetScaleMode() const { return m_scale_mode; }

        [[nodiscard]] Color Sample(std::int32_t x, std::int32_t y) const {
            Color color = m_surface.Pixel(x, y);
            color.red = static_cast<std::uint8_t>(
                (static_cast<std::uint32_t>(color.red) * m_color_mod.red) / 255u);
            color.green = static_cast<std::uint8_t>(
                (static_cast<std::uint32_t>(color.green) * m_color_mod.green) / 255u);
            color.blue = static_cast<std::uint8_t>(
                (static_cast<std::uint32_t>(color.blue) * m_color_mod.blue) / 255u);
            color.alpha = static_cast<std::uint8_t>(
                (static_cast<std::uint32_t>(color.alpha) * m_alpha_mod) / 255u);
            return color;
        }

    private:
        Surface m_surface{};
        Color m_color_mod{255, 255, 255, 255};
        std::uint8_t m_alpha_mod = 255;
        BlendMode m_blend = BlendMode::Blend;
        ScaleMode m_scale_mode = ScaleMode::Nearest;
    };

} /* namespace aura::gfx */
