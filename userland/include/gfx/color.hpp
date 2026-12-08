#pragma once

/**
 * @file color.hpp
 * @brief Couleurs RGBA et palette du theme sombre.
 *
 * Les valeurs sont volontairement opaques sauf pour les ombres : le
 * framebuffer ne gere pas la transparence, mais le compositeur en a besoin
 * pour superposer les fenetres sans halo dur. Le melange est fait en logiciel.
 */

#include <cstdint>

namespace aura::gfx {

    struct Color {
        std::uint8_t red = 0;
        std::uint8_t green = 0;
        std::uint8_t blue = 0;
        std::uint8_t alpha = 255;

        [[nodiscard]] static constexpr Color Rgb(std::uint32_t value,
                                                 std::uint8_t opacity = 255) {
            return Color{static_cast<std::uint8_t>((value >> 16) & 0xFF),
                         static_cast<std::uint8_t>((value >> 8) & 0xFF),
                         static_cast<std::uint8_t>(value & 0xFF), opacity};
        }

        [[nodiscard]] static constexpr Color Rgba(std::uint8_t r, std::uint8_t g,
                                                   std::uint8_t b,
                                                   std::uint8_t a = 255) {
            return Color{r, g, b, a};
        }

        [[nodiscard]] constexpr std::uint32_t Xrgb() const {
            return (static_cast<std::uint32_t>(red) << 16) |
                   (static_cast<std::uint32_t>(green) << 8) |
                   static_cast<std::uint32_t>(blue);
        }

        [[nodiscard]] constexpr Color WithAlpha(std::uint8_t opacity) const {
            return Color{red, green, blue, opacity};
        }

        [[nodiscard]] constexpr bool operator==(Color other) const {
            return red == other.red && green == other.green && blue == other.blue &&
                   alpha == other.alpha;
        }

        [[nodiscard]] constexpr Color Mix(Color other, std::uint8_t amount) const {
            const auto blend = [amount](std::uint8_t a, std::uint8_t b) {
                return static_cast<std::uint8_t>(
                    (static_cast<std::uint32_t>(a) * (255u - amount) +
                     static_cast<std::uint32_t>(b) * amount) /
                    255u);
            };
            return Color{blend(red, other.red), blend(green, other.green),
                         blend(blue, other.blue), 255};
        }
    };

    /// Palette du compositeur, inspiree du theme sombre de SDL-UI.
    struct Palette {
        Color background = Color::Rgb(0x0F1115);
        Color background_alt = Color::Rgb(0x141821);
        Color surface = Color::Rgb(0x1B2029);
        Color surface_alt = Color::Rgb(0x232A36);
        Color surface_hover = Color::Rgb(0x2A3342);
        Color border = Color::Rgb(0x343E4D);
        Color text = Color::Rgb(0xE6EAF0);
        Color text_dim = Color::Rgb(0x9AA5B5);
        Color accent = Color::Rgb(0x4C9AFF);
        Color accent_hover = Color::Rgb(0x6AACFF);
        Color accent_active = Color::Rgb(0x3B82DB);
        Color success = Color::Rgb(0x4CC38A);
        Color warning = Color::Rgb(0xF2B84B);
        Color danger = Color::Rgb(0xE5645B);
        Color selection = Color::Rgb(0x263F63);
        Color control = Color::Rgb(0x232A36);
        Color control_hover = Color::Rgb(0x2A3342);
        Color track = Color::Rgb(0x343E4D);
        Color shadow = Color::Rgba(0, 0, 0, 110);
        Color transparent = Color::Rgba(0, 0, 0, 0);
    };

} /* namespace aura::gfx */
