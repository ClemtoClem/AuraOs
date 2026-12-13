#pragma once

/**
 * @file framebuffer.hpp
 * @brief Affichage lineaire fourni par le chargeur.
 *
 * ## Un peripherique, pas une fenetre
 * Le noyau ne dessine pas : il expose une surface de pixels et un moyen sur et
 * borne d'y copier une image. Le compositeur du userland possede son tampon,
 * decide de ce qui est visible, puis demande sa presentation. Cette separation
 * rend l'affichage testable sans ecran et interdit au premier widget venu
 * d'ecrire directement dans une zone MMIO.
 *
 * ## Format et mise a l'echelle
 * La source est toujours du XRGB8888. `Present` copie a l'identique ;
 * `PresentScaled` adapte une image logique a n'importe quelle resolution
 * physique — 800x600 comme HDMI 4K — en conservant le rapport d'aspect et en
 * ajoutant des bandes noires si necessaire. C'est l'equivalent du renderer
 * logique de SDL3 : le compositeur travaille dans un espace stable, le
 * controleur graphique recoit la resolution native.
 *
 * ## Aucune allocation dans Present
 * La copie se fait ligne par ligne dans la projection MMIO. Un echec de place
 * memoire ne peut donc pas transformer un rafraichissement en panne.
 */

#include <cstddef>
#include <cstdint>

#include "hal/boot_info.hpp"
#include "lib/result.hpp"
#include "memory/core/address.hpp"
#include "memory/sync/spinlock.hpp"

namespace aura::kernel::gfx {

    /// Erreurs de la couche d'affichage.
    enum class GfxError : std::uint8_t {
        NotInitialised,
        InvalidFormat,
        InvalidSize,
        OutOfRange,
        NotImplemented,
    };

    const char* Describe(GfxError error);

    template <typename T>
    using GfxResult = lib::Result<T, GfxError>;

    /// Format d'un pixel source, independant de l'endianness du materiel.
    struct Pixel {
        std::uint8_t blue  = 0;
        std::uint8_t green = 0;
        std::uint8_t red   = 0;
        std::uint8_t alpha = 255;

        /// Depuis un mot XRGB8888.
        [[nodiscard]] static constexpr Pixel FromXrgb(std::uint32_t value) {
            return Pixel{
                static_cast<std::uint8_t>(value & 0xFFu),
                static_cast<std::uint8_t>((value >> 8) & 0xFFu),
                static_cast<std::uint8_t>((value >> 16) & 0xFFu),
                255,
            };
        }

        [[nodiscard]] constexpr std::uint32_t ToXrgb() const {
            return (static_cast<std::uint32_t>(red) << 16) |
                   (static_cast<std::uint32_t>(green) << 8) |
                   static_cast<std::uint32_t>(blue);
        }
    };

    /// Ce que le firmware a annonce, une fois valide.
    struct DisplayInfo {
        std::uint32_t width  = 0;
        std::uint32_t height = 0;
        std::uint32_t pitch  = 0;
        std::uint8_t  bpp    = 0;
        bool          ready  = false;
    };

    /**
     * @brief Pilote qui fournit la surface a la place du chargeur.
     *
     * Une surface en memoire ordinaire (virtio-gpu) n'apparait a l'ecran que
     * lorsque le pilote le demande a l'hote : `flush` recoit chaque rectangle
     * ecrit. `poll` verifie si l'affichage hote a change de taille (fenetre
     * redimensionnee) et, le cas echeant, re-adopte une surface ; `resize`
     * repond a une demande explicite de mode.
     */
    struct DisplayBackend {
        void* context = nullptr;
        void (*flush)(void* context, std::uint32_t x, std::uint32_t y, std::uint32_t width,
                      std::uint32_t height) = nullptr;
        void (*poll)(void* context) = nullptr;
        bool (*resize)(void* context, std::uint32_t width, std::uint32_t height) = nullptr;
    };

    /**
     * @brief Affectation d'une region de l'image logique a une zone de la
     *        surface (une sortie), avec mise a l'echelle et rotation.
     *
     * Sans plan, l'image est agrandie en conservant ses proportions sur toute
     * la surface (comportement historique, un seul ecran).
     */
    struct Plane {
        std::int32_t source_x = 0;
        std::int32_t source_y = 0;
        std::int32_t source_width = 0;
        std::int32_t source_height = 0;
        std::uint32_t x = 0;
        std::uint32_t y = 0;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::uint8_t rotation = 0;  ///< gfx::Rotation : 0 normal, 1 droite, 2 inverse, 3 gauche.
    };

    inline constexpr std::size_t MAX_PLANES = 8;

    /**
     * @brief Surface d'affichage du noyau.
     *
     * Instance unique : le materiel n'en fournit qu'une, et deux objets
     * projettant la meme plage finiraient par se contredire.
     */
    class Framebuffer {
    public:
        constexpr Framebuffer() = default;

        Framebuffer(const Framebuffer&)            = delete;
        Framebuffer& operator=(const Framebuffer&) = delete;

        /**
         * @brief Projette la surface decrite par le chargeur.
         *
         * @returns `InvalidFormat` si le framebuffer est absent (mode texte,
         *          machine sans video) ou si sa profondeur n'est ni 16 (RGB565),
         *          ni 24, ni 32 bits.
         */
        [[nodiscard]] GfxResult<void> Initialise(const HAL::BootInfo& info);

        /**
         * @brief Programme une nouvelle résolution et met la surface à jour.
         *
         * Le contrôleur est reprogrammé par `HAL::Display` ; la projection
         * existante est conservée si la nouvelle surface tient dedans. Les
         * architectures sans mode programmable rendent `NotImplemented`.
         */
        [[nodiscard]] GfxResult<void> SetMode(std::uint32_t width,
                                               std::uint32_t height,
                                               std::uint32_t bpp = 32);

        [[nodiscard]] bool IsReady() const { return m_info.ready; }
        [[nodiscard]] const DisplayInfo& Info() const { return m_info; }

        /**
         * @brief Copie une image XRGB8888 a l'identique vers l'ecran.
         *
         * @param pixels       Premiere ligne de l'image.
         * @param width,height Dimensions de l'image. Elles doivent tenir dans
         *                     l'ecran.
         * @param stride_bytes Pas d'une ligne source. Au moins `width * 4`.
         */
        [[nodiscard]] GfxResult<void> Present(const void* pixels, std::uint32_t width,
                                              std::uint32_t height,
                                              std::uint32_t stride_bytes);

        /**
         * @brief Adapte et presente une image logique a la resolution physique.
         *
         * Le rapport d'aspect est conserve ; les zones non couvertes sont
         * noires. Une image 1920x1080 sur un ecran 3840x2160 est agrandie
         * exactement deux fois, ce qui garde le texte et les traits nets.
         */
        [[nodiscard]] GfxResult<void> PresentScaled(const void* pixels,
                                                    std::uint32_t width,
                                                    std::uint32_t height,
                                                    std::uint32_t stride_bytes);

        /**
         * @brief Presente seulement un rectangle logique de l'image.
         *
         * Le reste de l'ecran conserve ce qui a deja ete presente. Le rectangle
         * est exprime dans l'espace de l'image source et elargi dans l'espace
         * physique pour couvrir tous les pixels qu'il touche.
         */
        [[nodiscard]] GfxResult<void> PresentScaledRegion(
            const void* pixels, std::uint32_t width, std::uint32_t height,
            std::uint32_t stride_bytes, std::int32_t x, std::int32_t y,
            std::int32_t region_width, std::int32_t region_height);

        /// Remplit l'ecran d'une couleur. Utilise au demarrage et par les tests.
        [[nodiscard]] GfxResult<void> Fill(Pixel colour);

        /// Remplit un rectangle, borne a l'ecran.
        [[nodiscard]] GfxResult<void> FillRect(std::uint32_t x, std::uint32_t y,
                                               std::uint32_t width,
                                               std::uint32_t height, Pixel colour);

        /// Dessine un texte ASCII avec la police CP437 8x16 mise a l'echelle.
        [[nodiscard]] GfxResult<void> DrawText(std::uint32_t x, std::uint32_t y,
                                               const char* text, Pixel colour,
                                               std::uint32_t scale = 1);

        /// Ecrit un seul pixel, borne. Sert aux diagnostics, pas au rendu.
        [[nodiscard]] GfxResult<void> SetPixel(std::uint32_t x, std::uint32_t y,
                                               Pixel colour);

        /**
         * @brief Ecrit une ligne XRGB8888, chaque pixel repete `scale` fois.
         *
         * Borne a l'ecran, sans vidage : l'appelant compose plusieurs lignes
         * puis appelle `Flush` une fois. Sert a l'ecran de demarrage, qui doit
         * aussi pouvoir ecrire pendant qu'un pilote adopte une surface (le
         * pilote vide alors lui-meme, et un vidage ici l'interbloquerait).
         */
        [[nodiscard]] GfxResult<void> WriteRow(std::uint32_t x, std::uint32_t y,
                                               const std::uint32_t* pixels,
                                               std::uint32_t count, std::uint32_t scale = 1);

        /**
         * @brief Remplace la surface par celle d'un pilote (XRGB8888).
         *
         * Appele par le pilote a sa mise en service, puis a chaque changement
         * de taille. `base` doit rester valide tant que le pilote existe.
         */
        [[nodiscard]] GfxResult<void> Adopt(void* base, std::uint32_t width,
                                            std::uint32_t height, std::uint32_t pitch,
                                            const DisplayBackend& backend);

        /// Rend visible un rectangle ecrit (sans effet sans backend).
        void Flush(std::uint32_t x, std::uint32_t y, std::uint32_t width, std::uint32_t height);

        /// Laisse le backend constater un redimensionnement de l'affichage hote.
        void PollBackend();

        [[nodiscard]] bool HasBackend() const { return m_backend.flush != nullptr; }

        /// Remplace les plans (0 : image unique sur toute la surface).
        void SetPlanes(const Plane* planes, std::size_t count);

    private:
        [[nodiscard]] GfxResult<void> SetModeRaw(std::uint32_t width, std::uint32_t height,
                                                 std::uint32_t bpp);
        void WritePixel(std::uint64_t offset, Pixel colour);
        [[nodiscard]] GfxResult<void> PresentRaw(const void* pixels, std::uint32_t width,
                                                 std::uint32_t height, std::uint32_t stride_bytes);
        [[nodiscard]] GfxResult<void> PresentScaledRaw(const void* pixels, std::uint32_t width,
                                                       std::uint32_t height,
                                                       std::uint32_t stride_bytes);
        [[nodiscard]] GfxResult<void> PresentScaledRegionRaw(
            const void* pixels, std::uint32_t width, std::uint32_t height,
            std::uint32_t stride_bytes, std::int32_t x, std::int32_t y,
            std::int32_t region_width, std::int32_t region_height);
        [[nodiscard]] GfxResult<void> FillRaw(Pixel colour);
        [[nodiscard]] GfxResult<void> FillRectRaw(std::uint32_t x, std::uint32_t y,
                                                  std::uint32_t width, std::uint32_t height,
                                                  Pixel colour);
        [[nodiscard]] GfxResult<void> DrawTextRaw(std::uint32_t x, std::uint32_t y,
                                                  const char* text, Pixel colour,
                                                  std::uint32_t scale);

        struct FlushRect {
            std::uint32_t x, y, width, height;
        };
        /// Copie par plans, verrou tenu ; les rectangles a vider sont rendus
        /// pour etre vides apres liberation du verrou (le pilote prend les
        /// verrous dans l'ordre inverse quand il re-adopte une surface).
        std::size_t BlitPlanes(const void* pixels, std::uint32_t width, std::uint32_t height,
                               std::uint32_t stride_bytes, std::int32_t x0, std::int32_t y0,
                               std::int32_t x1, std::int32_t y1, FlushRect* flushes);
        GfxResult<void> PresentPlanes(const void* pixels, std::uint32_t width, std::uint32_t height,
                                      std::uint32_t stride_bytes, std::int32_t x0, std::int32_t y0,
                                      std::int32_t x1, std::int32_t y1);

        DisplayBackend    m_backend{};
        Plane             m_planes[MAX_PLANES]{};
        std::size_t       m_plane_count = 0;

        DisplayInfo       m_info{};
        memory::PhysicalAddress m_physical{};
        std::uintptr_t    m_base = 0;
        std::uint64_t     m_bytes = 0;
        mutable memory::Spinlock m_lock;
    };

    /// Instance unique.
    [[nodiscard]] Framebuffer& Screen();

    /// Initialise l'instance unique. Idempotent.
    [[nodiscard]] GfxResult<void> InitialiseFramebuffer(const HAL::BootInfo& info);

} /* namespace aura::kernel::gfx */
