#pragma once

/**
 * @file canvas.hpp
 * @brief Surface de dessin logicielle du compositeur.
 *
 * Le noyau ne fournit que `Present` : une copie de XRGB8888 vers le framebuffer
 * materiel. Tout le reste — fond, fenetres, texte, ombres — est calcule ici, dans
 * un tampon ordinaire. Une capture de ce tampon est donc exactement ce que
 * l'ecran affiche, ce qui rend les tests visuels possibles sans QEMU graphique.
 */

#include <cstddef>
#include <cstdint>

#include "core/text.hpp"
#include "gfx/color.hpp"
#include "gfx/geometry.hpp"
#include "gfx/surface.hpp"

namespace aura::gfx {

    class Canvas {
    public:
        constexpr Canvas() = default;

        /// Adopte un tampon existant. Le canevas ne le possede pas.
        Canvas(std::uint32_t* pixels, std::int32_t width, std::int32_t height,
               std::int32_t stride_pixels);

        [[nodiscard]] std::int32_t Width() const { return m_width; }
        [[nodiscard]] std::int32_t Height() const { return m_height; }
        [[nodiscard]] std::int32_t Stride() const { return m_stride; }
        [[nodiscard]] std::uint32_t* Pixels() const { return m_pixels; }
        [[nodiscard]] bool IsValid() const { return m_pixels != nullptr; }

        /// Change la zone logique sans deplacer le tampon. Les lignes sont
        /// repaquées sur la nouvelle largeur ; l'appelant garantit que le
        /// tampon peut contenir `width * height` pixels.
        void SetSize(std::int32_t width, std::int32_t height);

        void Clear(Color color);
        void SetPixel(std::int32_t x, std::int32_t y, Color color);
        [[nodiscard]] Color Pixel(std::int32_t x, std::int32_t y) const;

        // --- Etats de rendu (SDL_Renderer) ---
        void SetBlendMode(BlendMode mode) { m_blend_mode = mode; }
        [[nodiscard]] BlendMode GetBlendMode() const { return m_blend_mode; }
        void SetDrawAlpha(std::uint8_t alpha) { m_draw_alpha = alpha; }
        [[nodiscard]] std::uint8_t DrawAlpha() const { return m_draw_alpha; }

        void SetClipRect(Rect<std::int32_t> clip);
        void ClearClipRect();
        void PushClip(Rect<std::int32_t> clip);
        void PopClip();
        [[nodiscard]] Rect<std::int32_t> ClipRect() const { return m_clip; }

        /// Le viewport translate les coordonnees de dessin ; le clip reste
        /// exprime dans l'espace du canevas comme dans SDL_Renderer.
        void SetViewport(Rect<std::int32_t> viewport);
        void ClearViewport();
        [[nodiscard]] Rect<std::int32_t> Viewport() const { return m_viewport; }
        [[nodiscard]] bool HasViewport() const { return m_viewport_set; }

        /// Dessine une texture logicielle avec ses etats de modulation/filtre.
        void DrawTexture(const Texture& texture, Rect<std::int32_t> destination);
        void DrawTexture(const Texture& texture, Rect<std::int32_t> source,
                         Rect<std::int32_t> destination);

        void FillRect(Rect<std::int32_t> rect, Color color);
        void FillRectBlend(Rect<std::int32_t> rect, Color color);
        void DrawRect(Rect<std::int32_t> rect, Color color, std::int32_t thickness = 1);
        void FillRoundedRect(Rect<std::int32_t> rect, std::int32_t radius, Color color);
        void DrawRoundedRect(Rect<std::int32_t> rect, std::int32_t radius, Color color,
                             std::int32_t thickness = 1);
        void DrawLine(Point<std::int32_t> from, Point<std::int32_t> to, Color color, std::int32_t thickness = 1);

        /// Dessine du texte UTF-8. La police est 8x16, mise a l'echelle entiere.
        void DrawText(std::int32_t x, std::int32_t y, core::StringView text,
                      Color color, std::int32_t scale = 1);
        /// Dessine dans un rectangle, en tronquant ce qui deborde.
        void DrawTextClipped(Rect<std::int32_t> clip, std::int32_t x, std::int32_t y,
                             core::StringView text, Color color,
                             std::int32_t scale = 1);

        [[nodiscard]] static std::int32_t TextWidth(core::StringView text,
                                                    std::int32_t scale = 1);
        [[nodiscard]] static std::int32_t LineHeight(std::int32_t scale = 1) {
            return 16 * scale;
        }

        /// Somme FNV-1a du tampon, pour les tests de rendu deterministes.
        [[nodiscard]] std::uint64_t Checksum() const;

        /// Copie le tampon source au point indique, avec transparence.
        void Blit(const Canvas& source, Point<std::int32_t> destination, std::uint8_t opacity = 255);

        /// Copie une surface XRGB8888 dans un rectangle, avec mise a l'echelle
        /// au plus proche voisin. Utilise par le compositeur de fenetres.
        void DrawPixels(const std::uint32_t* pixels, std::int32_t width,
                        std::int32_t height, Rect<std::int32_t> destination,
                        std::int32_t source_stride = 0,
                        ScaleMode scale = ScaleMode::Nearest);

    private:
        void BlendPixel(std::int32_t x, std::int32_t y, Color color);
        void WritePixel(std::int32_t x, std::int32_t y, Color color, BlendMode mode);
        [[nodiscard]] Rect<std::int32_t> TargetRect() const;
        [[nodiscard]] Rect<std::int32_t> EffectiveRect(Rect<std::int32_t> rect) const;
        void DrawGlyph(std::int32_t x, std::int32_t y, std::uint32_t codepoint,
                       Color color, std::int32_t scale);

        static constexpr std::size_t MAX_CLIP_STACK = 8;

        std::uint32_t* m_pixels = nullptr;
        std::int32_t m_width = 0;
        std::int32_t m_height = 0;
        std::int32_t m_stride = 0;
        BlendMode m_blend_mode = BlendMode::Blend;
        std::uint8_t m_draw_alpha = 255;
        Rect<std::int32_t> m_clip{};
        Rect<std::int32_t> m_clip_stack[MAX_CLIP_STACK]{};
        std::size_t m_clip_depth = 0;
        Rect<std::int32_t> m_viewport{};
        bool m_viewport_set = false;
    };

    /// Decode un point de code UTF-8. @returns Le caractere de remplacement si invalide.
    [[nodiscard]] std::uint32_t DecodeUtf8(core::StringView text, std::size_t& index);

    /// Convertit un point de code Unicode en indice CP437, ou '?' si absent.
    [[nodiscard]] std::uint8_t ToCp437(std::uint32_t codepoint);

} /* namespace aura::gfx */
