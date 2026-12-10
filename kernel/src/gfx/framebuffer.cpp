#include "gfx/framebuffer.hpp"

#include "gfx/font_cp437.hpp"

#include "hal/io.hpp"
#include "kernel/console.hpp"
#include "memory/core/memory_medium.hpp"
#include "memory/core/page.hpp"
#include "memory/mmio/mmio_mapping.hpp"

namespace kernel::gfx {

namespace {

    /// Une projection de la surface, conservée pour la vie du noyau.
    ///
    /// Pas de destructeur global : le noyau n'exécute pas `__cxa_atexit`, et il
    /// n'y a de toute façon rien à rendre à la sortie.
    alignas(memory::MmioRegion) std::uint8_t g_projection[sizeof(memory::MmioRegion)];
    memory::MmioRegion* g_mapped = nullptr;

    /// Le support mémoire qui décrit la surface graphique. Construit en place
    /// au premier affichage : `Framebuffer` reste trivialement constructible,
    /// donc le global n'exige aucun constructeur statique.
    alignas(memory::DirectMappedMedium)
        std::uint8_t g_fb_medium_storage[sizeof(memory::DirectMappedMedium)];
    bool g_fb_medium_registered = false;

    Framebuffer g_screen;

    constexpr std::uint32_t MAX_DIMENSION = 8192;

    /// RGB565 : le format des modes VBE 16 bpp, tres courant en 4K quand la
    /// memoire video ne suffit pas pour 32 bpp.
    [[nodiscard]] constexpr std::uint16_t ToRgb565Word(std::uint32_t xrgb) {
        return static_cast<std::uint16_t>(((xrgb >> 8) & 0xF800u) |
                                          ((xrgb >> 5) & 0x07E0u) |
                                          ((xrgb >> 3) & 0x001Fu));
    }

    [[nodiscard]] constexpr std::uint16_t ToRgb565(Pixel colour) {
        return ToRgb565Word(colour.ToXrgb());
    }

    /// Lit un pixel source XRGB8888 sans supposer l'alignement du pointeur.
    [[nodiscard]] inline std::uint32_t LoadXrgb(const std::uint8_t* row,
                                                std::uint32_t x) {
        std::uint32_t word = 0;
        __builtin_memcpy(&word, row + static_cast<std::size_t>(x) * 4u,
                         sizeof(word));
        return word & 0x00FFFFFFu;
    }

    // Un ecrivain par format de destination. Le format est choisi une fois,
    // hors de la boucle : le chemin 4K ne paie plus un test par pixel.
    struct Xrgb32Span {
        volatile std::uint8_t* base;

        void Store(std::uint64_t offset, std::uint32_t count,
                   std::uint32_t xrgb) const {
            auto* out = reinterpret_cast<volatile std::uint32_t*>(base + offset);
            for (std::uint32_t i = 0; i < count; ++i) {
                out[i] = xrgb;
            }
        }
    };

    struct Rgb565Span {
        volatile std::uint8_t* base;

        void Store(std::uint64_t offset, std::uint32_t count,
                   std::uint32_t xrgb) const {
            auto* out = reinterpret_cast<volatile std::uint16_t*>(base + offset);
            const std::uint16_t value = ToRgb565Word(xrgb);
            for (std::uint32_t i = 0; i < count; ++i) {
                out[i] = value;
            }
        }
    };

    struct Bgr24Span {
        volatile std::uint8_t* base;

        void Store(std::uint64_t offset, std::uint32_t count,
                   std::uint32_t xrgb) const {
            auto* out = base + offset;
            const std::uint8_t blue  = static_cast<std::uint8_t>(xrgb);
            const std::uint8_t green = static_cast<std::uint8_t>(xrgb >> 8);
            const std::uint8_t red   = static_cast<std::uint8_t>(xrgb >> 16);
            for (std::uint32_t i = 0; i < count; ++i) {
                out[0] = blue;
                out[1] = green;
                out[2] = red;
                out += 3;
            }
        }
    };

    /// Agrandit ou reduit une image XRGB8888 vers un rectangle de l'ecran.
    ///
    /// Les coordonnees source avancent en virgule fixe 32.32 : une addition et
    /// un decalage par pixel, aucune division. Une colonne source identique
    /// n'est convertie qu'une fois, meme lorsque l'echelle la repete.
    template <typename Span>
    void ScaleImage(Span span, const std::uint8_t* source,
                    std::uint32_t stride_bytes, std::uint32_t width,
                    std::uint32_t height, std::uint32_t destination_width,
                    std::uint32_t destination_height, std::uint32_t offset_x,
                    std::uint32_t offset_y, std::uint64_t pitch,
                    std::uint32_t bytes_per_pixel) {
        const std::uint64_t step_x =
            (static_cast<std::uint64_t>(width) << 32) / destination_width;
        const std::uint64_t step_y =
            (static_cast<std::uint64_t>(height) << 32) / destination_height;

        std::uint64_t fixed_y = 0;
        for (std::uint32_t y = 0; y < destination_height; ++y) {
            const std::uint32_t source_y =
                static_cast<std::uint32_t>(fixed_y >> 32);
            fixed_y += step_y;

            const auto* row =
                source + static_cast<std::uint64_t>(source_y) * stride_bytes;
            const std::uint64_t row_offset =
                static_cast<std::uint64_t>(offset_y + y) * pitch +
                static_cast<std::uint64_t>(offset_x) * bytes_per_pixel;

            std::uint64_t fixed_x = 0;
            std::uint32_t run_start = 0;
            std::uint32_t run_source = 0;
            std::uint32_t run_colour = 0;
            for (std::uint32_t x = 0; x < destination_width; ++x) {
                const std::uint32_t source_x =
                    static_cast<std::uint32_t>(fixed_x >> 32);
                fixed_x += step_x;

                if (x == 0) {
                    run_source = source_x;
                    run_colour = LoadXrgb(row, source_x);
                    continue;
                }
                if (source_x != run_source) {
                    span.Store(row_offset + static_cast<std::uint64_t>(run_start) *
                                                bytes_per_pixel,
                               x - run_start, run_colour);
                    run_start   = x;
                    run_source  = source_x;
                    run_colour  = LoadXrgb(row, source_x);
                }
            }

            span.Store(row_offset +
                           static_cast<std::uint64_t>(run_start) * bytes_per_pixel,
                       destination_width - run_start, run_colour);
        }
    }

    /// Meme mise a l'echelle, mais limitee a un rectangle de la destination.
    /// Les coordonnees de depart restent absolues : le damier de letterbox et
    /// les autres regions deja presentees ne bougent pas.
    template <typename Span>
    void ScaleImageRegion(Span span, const std::uint8_t* source,
                          std::uint32_t stride_bytes, std::uint32_t width,
                          std::uint32_t height,
                          std::uint32_t destination_width,
                          std::uint32_t destination_height,
                          std::uint32_t offset_x, std::uint32_t offset_y,
                          std::uint32_t destination_x,
                          std::uint32_t destination_y,
                          std::uint32_t region_width,
                          std::uint32_t region_height, std::uint64_t pitch,
                          std::uint32_t bytes_per_pixel) {
        const std::uint64_t step_x =
            (static_cast<std::uint64_t>(width) << 32) / destination_width;
        const std::uint64_t step_y =
            (static_cast<std::uint64_t>(height) << 32) / destination_height;
        std::uint64_t fixed_x0 =
            (static_cast<std::uint64_t>(destination_x) * width << 32) /
            destination_width;
        std::uint64_t fixed_y0 =
            (static_cast<std::uint64_t>(destination_y) * height << 32) /
            destination_height;

        for (std::uint32_t y = 0; y < region_height; ++y) {
            const std::uint32_t source_y =
                static_cast<std::uint32_t>(fixed_y0 >> 32);
            fixed_y0 += step_y;

            const auto* row =
                source + static_cast<std::uint64_t>(source_y) * stride_bytes;
            const std::uint64_t row_offset =
                static_cast<std::uint64_t>(offset_y + destination_y + y) * pitch +
                static_cast<std::uint64_t>(offset_x + destination_x) *
                    bytes_per_pixel;

            std::uint64_t fixed_x = fixed_x0;
            std::uint32_t run_start = 0;
            std::uint32_t run_source = 0;
            std::uint32_t run_colour = 0;
            for (std::uint32_t x = 0; x < region_width; ++x) {
                const std::uint32_t source_x =
                    static_cast<std::uint32_t>(fixed_x >> 32);
                fixed_x += step_x;

                if (x == 0) {
                    run_source = source_x;
                    run_colour = LoadXrgb(row, source_x);
                    continue;
                }
                if (source_x != run_source) {
                    span.Store(row_offset + static_cast<std::uint64_t>(run_start) *
                                                bytes_per_pixel,
                               x - run_start, run_colour);
                    run_start   = x;
                    run_source  = source_x;
                    run_colour  = LoadXrgb(row, source_x);
                }
            }

            span.Store(row_offset +
                           static_cast<std::uint64_t>(run_start) * bytes_per_pixel,
                       region_width - run_start, run_colour);
        }
    }

    /// Calcul de la zone d'image logique dans l'ecran physique.
    struct ScaledDestination {
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::uint32_t offset_x = 0;
        std::uint32_t offset_y = 0;
    };

    [[nodiscard]] ScaledDestination ComputeScaledDestination(
        std::uint32_t screen_width, std::uint32_t screen_height,
        std::uint32_t width, std::uint32_t height) {
        ScaledDestination destination{};
        destination.width = screen_width;
        destination.height = screen_height;
        const std::uint64_t source_ratio =
            static_cast<std::uint64_t>(width) * screen_height;
        const std::uint64_t screen_ratio =
            static_cast<std::uint64_t>(height) * screen_width;
        if (source_ratio > screen_ratio) {
            destination.height = static_cast<std::uint32_t>(
                static_cast<std::uint64_t>(height) * screen_width / width);
        } else {
            destination.width = static_cast<std::uint32_t>(
                static_cast<std::uint64_t>(width) * screen_height / height);
        }
        if (destination.width == 0) destination.width = 1;
        if (destination.height == 0) destination.height = 1;
        if (destination.width > screen_width) destination.width = screen_width;
        if (destination.height > screen_height) destination.height = screen_height;
        destination.offset_x = (screen_width - destination.width) / 2;
        destination.offset_y = (screen_height - destination.height) / 2;
        return destination;
    }

} /* namespace */

const char* Describe(GfxError error) {
    switch (error) {
    case GfxError::NotInitialised:
        return "affichage non initialise";
    case GfxError::InvalidFormat:
        return "format de pixels non pris en charge";
    case GfxError::InvalidSize:
        return "dimensions d'image invalides";
    case GfxError::OutOfRange:
        return "image hors de l'ecran";
    case GfxError::NotImplemented:
        return "operation non implementee";
    }
    return "erreur d'affichage inconnue";
}

GfxResult<void> Framebuffer::Initialise(const HAL::BootInfo& info) {
    if (m_info.ready) {
        return lib::Ok<void>{};
    }

    const HAL::Framebuffer& screen = info.framebuffer;
    kernel::Console::Printf(
        "[GFX] firmware : valide=%d adresse=0x%lx %lux%lu bpp=%u pas=%lu\n",
        screen.valid ? 1 : 0, static_cast<unsigned long>(screen.address),
        static_cast<unsigned long>(screen.width),
        static_cast<unsigned long>(screen.height),
        static_cast<unsigned>(screen.bpp),
        static_cast<unsigned long>(screen.pitch));
    if (!screen.valid || screen.address == 0 || screen.width == 0 || screen.height == 0 ||
        screen.pitch == 0) {
        return lib::Err(GfxError::InvalidFormat);
    }
    if (screen.bpp != 16 && screen.bpp != 24 && screen.bpp != 32) {
        return lib::Err(GfxError::InvalidFormat);
    }
    // Les chemins rapides ecrivent des mots de 16 ou 32 bits : un pas impair
    // rendrait la deuxieme ligne non alignee.
    if ((screen.bpp == 32 && (screen.pitch % 4u) != 0) ||
        (screen.bpp == 16 && (screen.pitch % 2u) != 0)) {
        return lib::Err(GfxError::InvalidFormat);
    }
    if (screen.width > MAX_DIMENSION || screen.height > MAX_DIMENSION) {
        return lib::Err(GfxError::InvalidSize);
    }

    const std::uint64_t bytes =
        static_cast<std::uint64_t>(screen.pitch) * static_cast<std::uint64_t>(screen.height);

    // La memoire video est une surface, pas un registre : elle est projetee en
    // write-combining, sinon un plein ecran 4K part en ecritures non combinees.
    // Elle reste hors du cache (WC ne conserve rien), donc le controleur lit
    // toujours les pixels presentes.
    auto mapped = memory::MapDevice(memory::PhysicalAddress{screen.address}, bytes,
                                    "framebuffer", memory::Attributes::Framebuffer);
    if (mapped.IsError()) {
        return lib::Err(GfxError::NotImplemented);
    }

    g_mapped = new (static_cast<void*>(g_projection))
        memory::MmioRegion(static_cast<memory::MmioRegion&&>(mapped.Value()));

    m_base  = static_cast<std::uintptr_t>(g_mapped->Base().Value());
    m_bytes = bytes;

    m_info.width  = screen.width;
    m_info.height = screen.height;
    m_info.pitch  = screen.pitch;
    m_info.bpp    = screen.bpp;
    m_info.ready  = true;
    return lib::Ok<void>{};
}

void Framebuffer::WritePixel(std::uint64_t offset, Pixel colour) {
    auto* base = reinterpret_cast<volatile std::uint8_t*>(m_base);

    if (m_info.bpp == 32) {
        // Un mot de 32 bits est aligné par construction : le pas d'une ligne
        // est un multiple de quatre sur toutes les cartes que le noyau accepte.
        *reinterpret_cast<volatile std::uint32_t*>(base + offset) = colour.ToXrgb();
        return;
    }
    if (m_info.bpp == 16) {
        *reinterpret_cast<volatile std::uint16_t*>(base + offset) = ToRgb565(colour);
        return;
    }

    base[offset + 0] = colour.blue;
    base[offset + 1] = colour.green;
    base[offset + 2] = colour.red;
}

GfxResult<void> Framebuffer::Present(const void* pixels, std::uint32_t width,
                                     std::uint32_t height, std::uint32_t stride_bytes) {
    if (!m_info.ready || m_base == 0) {
        return lib::Err(GfxError::NotInitialised);
    }
    if (pixels == nullptr || width == 0 || height == 0) {
        return lib::Err(GfxError::InvalidSize);
    }
    if (width > m_info.width || height > m_info.height) {
        return lib::Err(GfxError::OutOfRange);
    }
    if (stride_bytes < static_cast<std::uint64_t>(width) * sizeof(std::uint32_t)) {
        return lib::Err(GfxError::InvalidSize);
    }

    const auto* source = static_cast<const std::uint8_t*>(pixels);
    auto* base = reinterpret_cast<volatile std::uint8_t*>(m_base);

    if (m_info.bpp == 32) {
        // Source et destination partagent le meme mot XRGB : la copie se fait
        // mot par mot, sans reconstruire un objet Pixel.
        for (std::uint32_t y = 0; y < height; ++y) {
            const auto* row = source + static_cast<std::uint64_t>(y) * stride_bytes;
            auto* out = reinterpret_cast<volatile std::uint32_t*>(
                base + static_cast<std::uint64_t>(y) * m_info.pitch);
            for (std::uint32_t x = 0; x < width; ++x) {
                out[x] = LoadXrgb(row, x);
            }
        }
    } else if (m_info.bpp == 16) {
        for (std::uint32_t y = 0; y < height; ++y) {
            const auto* row = source + static_cast<std::uint64_t>(y) * stride_bytes;
            auto* out = reinterpret_cast<volatile std::uint16_t*>(
                base + static_cast<std::uint64_t>(y) * m_info.pitch);
            for (std::uint32_t x = 0; x < width; ++x) {
                out[x] = ToRgb565Word(LoadXrgb(row, x));
            }
        }
    } else {
        for (std::uint32_t y = 0; y < height; ++y) {
            const auto* row = source + static_cast<std::uint64_t>(y) * stride_bytes;
            auto* out = base + static_cast<std::uint64_t>(y) * m_info.pitch;
            for (std::uint32_t x = 0; x < width; ++x) {
                const std::uint32_t word = LoadXrgb(row, x);
                *out++ = static_cast<std::uint8_t>(word);
                *out++ = static_cast<std::uint8_t>(word >> 8);
                *out++ = static_cast<std::uint8_t>(word >> 16);
            }
        }
    }

    HAL::IO::Barrier();
    return lib::Ok<void>{};
}

GfxResult<void> Framebuffer::PresentScaled(const void* pixels, std::uint32_t width,
                                             std::uint32_t height,
                                             std::uint32_t stride_bytes) {
    if (!m_info.ready || m_base == 0) {
        return lib::Err(GfxError::NotInitialised);
    }
    if (pixels == nullptr || width == 0 || height == 0) {
        return lib::Err(GfxError::InvalidSize);
    }
    if (stride_bytes < static_cast<std::uint64_t>(width) * sizeof(std::uint32_t)) {
        return lib::Err(GfxError::InvalidSize);
    }

    // Rapport d'aspect conserve, comme le mode LETTERBOX de SDL3 : l'image
    // logique est agrandie ou reduite au maximum, puis centree. Les bandes
    // noires ne sont effacees que si elles existent.
    const ScaledDestination destination =
        ComputeScaledDestination(m_info.width, m_info.height, width, height);
    const std::uint32_t destination_width = destination.width;
    const std::uint32_t destination_height = destination.height;
    const std::uint32_t offset_x = destination.offset_x;
    const std::uint32_t offset_y = destination.offset_y;
    const Pixel black = Pixel::FromXrgb(0);

    if (offset_y != 0) {
        (void)FillRect(0, 0, m_info.width, offset_y, black);
        (void)FillRect(0, offset_y + destination_height, m_info.width,
                       m_info.height - offset_y - destination_height, black);
    }
    if (offset_x != 0) {
        (void)FillRect(0, offset_y, offset_x, destination_height, black);
        (void)FillRect(offset_x + destination_width, offset_y,
                       m_info.width - offset_x - destination_width,
                       destination_height, black);
    }

    if (destination_width == width && destination_height == height &&
        offset_x == 0 && offset_y == 0) {
        // Cas exact : la copie rapide, sans interpolation.
        return Present(pixels, width, height, stride_bytes);
    }

    auto* base = reinterpret_cast<volatile std::uint8_t*>(m_base);
    const std::uint32_t bytes_per_pixel =
        static_cast<std::uint32_t>(m_info.bpp / 8u);
    const auto* source = static_cast<const std::uint8_t*>(pixels);

    // Cas 4K : l'image logique 1920x1080 est agrandie exactement deux fois.
    // Chaque pixel source alimente quatre pixels de destination ; les ecrire
    // par paires de 64 bits divise par deux le nombre d'acces au framebuffer.
    if (destination_width == width * 2 && destination_height == height * 2) {
        if (m_info.bpp == 32 && (m_info.pitch % 8u) == 0 && (offset_x % 2u) == 0) {
            for (std::uint32_t y = 0; y < height; ++y) {
                const auto* row = source +
                                  static_cast<std::uint64_t>(y) * stride_bytes;
                const std::uint64_t first =
                    static_cast<std::uint64_t>(offset_y + y * 2u) * m_info.pitch +
                    static_cast<std::uint64_t>(offset_x) * 4u;
                auto* out0 = reinterpret_cast<volatile std::uint64_t*>(base + first);
                auto* out1 = reinterpret_cast<volatile std::uint64_t*>(
                    base + first + m_info.pitch);
                for (std::uint32_t x = 0; x < width; ++x) {
                    const std::uint64_t word = LoadXrgb(row, x);
                    out0[x] = word | (word << 32);
                }
                for (std::uint32_t x = 0; x < width; ++x) {
                    const std::uint64_t word = LoadXrgb(row, x);
                    out1[x] = word | (word << 32);
                }
            }
            HAL::IO::Barrier();
            return lib::Ok<void>{};
        }
        if (m_info.bpp == 16 && (m_info.pitch % 4u) == 0 && (offset_x % 2u) == 0) {
            for (std::uint32_t y = 0; y < height; ++y) {
                const auto* row = source +
                                  static_cast<std::uint64_t>(y) * stride_bytes;
                const std::uint64_t first =
                    static_cast<std::uint64_t>(offset_y + y * 2u) * m_info.pitch +
                    static_cast<std::uint64_t>(offset_x) * 2u;
                auto* out0 = reinterpret_cast<volatile std::uint32_t*>(base + first);
                auto* out1 = reinterpret_cast<volatile std::uint32_t*>(
                    base + first + m_info.pitch);
                for (std::uint32_t x = 0; x < width; ++x) {
                    const std::uint32_t value = ToRgb565Word(LoadXrgb(row, x));
                    out0[x] = value | (value << 16);
                }
                for (std::uint32_t x = 0; x < width; ++x) {
                    const std::uint32_t value = ToRgb565Word(LoadXrgb(row, x));
                    out1[x] = value | (value << 16);
                }
            }
            HAL::IO::Barrier();
            return lib::Ok<void>{};
        }
    }

    if (m_info.bpp == 32) {
        ScaleImage(Xrgb32Span{base}, source, stride_bytes, width, height,
                   destination_width, destination_height, offset_x, offset_y,
                   m_info.pitch, bytes_per_pixel);
    } else if (m_info.bpp == 16) {
        ScaleImage(Rgb565Span{base}, source, stride_bytes, width, height,
                   destination_width, destination_height, offset_x, offset_y,
                   m_info.pitch, bytes_per_pixel);
    } else {
        ScaleImage(Bgr24Span{base}, source, stride_bytes, width, height,
                   destination_width, destination_height, offset_x, offset_y,
                   m_info.pitch, bytes_per_pixel);
    }
    HAL::IO::Barrier();
    return lib::Ok<void>{};
}

GfxResult<void> Framebuffer::PresentScaledRegion(
    const void* pixels, std::uint32_t width, std::uint32_t height,
    std::uint32_t stride_bytes, std::int32_t x, std::int32_t y,
    std::int32_t region_width, std::int32_t region_height) {
    if (!m_info.ready || m_base == 0) {
        return lib::Err(GfxError::NotInitialised);
    }
    if (pixels == nullptr || width == 0 || height == 0) {
        return lib::Err(GfxError::InvalidSize);
    }
    if (stride_bytes < static_cast<std::uint64_t>(width) * sizeof(std::uint32_t)) {
        return lib::Err(GfxError::InvalidSize);
    }
    if (x < 0 || y < 0 || region_width <= 0 || region_height <= 0) {
        return lib::Err(GfxError::InvalidSize);
    }
    const std::uint64_t x_end =
        static_cast<std::uint64_t>(x) + static_cast<std::uint64_t>(region_width);
    const std::uint64_t y_end =
        static_cast<std::uint64_t>(y) + static_cast<std::uint64_t>(region_height);
    if (x_end > width || y_end > height) {
        return lib::Err(GfxError::InvalidSize);
    }

    const ScaledDestination destination =
        ComputeScaledDestination(m_info.width, m_info.height, width, height);

    // Le rectangle source est elargi aux pixels de destination qu'il touche :
    // une colonne logique peut couvrir plusieurs colonnes physiques.
    std::uint32_t destination_x0 = destination.offset_x +
        static_cast<std::uint32_t>(
            (static_cast<std::uint64_t>(x) * destination.width) / width);
    std::uint32_t destination_x1 = destination.offset_x +
        static_cast<std::uint32_t>(
            (static_cast<std::uint64_t>(x_end) * destination.width + width - 1) /
            width);
    std::uint32_t destination_y0 = destination.offset_y +
        static_cast<std::uint32_t>(
            (static_cast<std::uint64_t>(y) * destination.height) / height);
    std::uint32_t destination_y1 = destination.offset_y +
        static_cast<std::uint32_t>(
            (static_cast<std::uint64_t>(y_end) * destination.height + height - 1) /
            height);

    const std::uint32_t destination_right =
        destination.offset_x + destination.width;
    const std::uint32_t destination_bottom =
        destination.offset_y + destination.height;
    if (destination_x0 < destination.offset_x) destination_x0 = destination.offset_x;
    if (destination_y0 < destination.offset_y) destination_y0 = destination.offset_y;
    if (destination_x1 > destination_right) destination_x1 = destination_right;
    if (destination_y1 > destination_bottom) destination_y1 = destination_bottom;
    if (destination_x0 >= destination_x1 || destination_y0 >= destination_y1) {
        return lib::Ok<void>{};
    }

    auto* base = reinterpret_cast<volatile std::uint8_t*>(m_base);
    const std::uint32_t bytes_per_pixel =
        static_cast<std::uint32_t>(m_info.bpp / 8u);
    const auto* source = static_cast<const std::uint8_t*>(pixels);

    // Cas 1:1 exact, typique du 1080p : copier uniquement le rectangle.
    if (destination.width == width && destination.height == height &&
        destination.offset_x == 0 && destination.offset_y == 0) {
        if (m_info.bpp == 32) {
            for (std::int32_t row = 0; row < region_height; ++row) {
                const auto* input = source +
                    static_cast<std::uint64_t>(y + row) * stride_bytes;
                auto* output = reinterpret_cast<volatile std::uint32_t*>(
                    base + static_cast<std::uint64_t>(y + row) * m_info.pitch +
                    static_cast<std::uint64_t>(x) * 4u);
                for (std::int32_t column = 0; column < region_width; ++column) {
                    output[column] = LoadXrgb(input, static_cast<std::uint32_t>(x + column));
                }
            }
        } else if (m_info.bpp == 16) {
            const auto* input = source;
            for (std::int32_t row = 0; row < region_height; ++row) {
                const auto* line = input + static_cast<std::uint64_t>(y + row) * stride_bytes;
                auto* output = reinterpret_cast<volatile std::uint16_t*>(
                    base + static_cast<std::uint64_t>(y + row) * m_info.pitch +
                    static_cast<std::uint64_t>(x) * 2u);
                for (std::int32_t column = 0; column < region_width; ++column) {
                    output[column] = ToRgb565Word(
                        LoadXrgb(line, static_cast<std::uint32_t>(x + column)));
                }
            }
        } else {
            for (std::int32_t row = 0; row < region_height; ++row) {
                const auto* line = source +
                    static_cast<std::uint64_t>(y + row) * stride_bytes;
                auto* output = base + static_cast<std::uint64_t>(y + row) * m_info.pitch +
                    static_cast<std::uint64_t>(x) * 3u;
                for (std::int32_t column = 0; column < region_width; ++column) {
                    const std::uint32_t word = LoadXrgb(
                        line, static_cast<std::uint32_t>(x + column));
                    output[0] = static_cast<std::uint8_t>(word);
                    output[1] = static_cast<std::uint8_t>(word >> 8);
                    output[2] = static_cast<std::uint8_t>(word >> 16);
                    output += 3;
                }
            }
        }
        HAL::IO::Barrier();
        return lib::Ok<void>{};
    }

    // Cas 4K : le rectangle logique est agrandi exactement deux fois.
    if (destination.width == width * 2 && destination.height == height * 2) {
        if (m_info.bpp == 32 && (m_info.pitch % 8u) == 0 &&
            (destination.offset_x % 2u) == 0 && (destination.offset_y % 2u) == 0) {
            for (std::int32_t row = 0; row < region_height; ++row) {
                const auto* line = source +
                    static_cast<std::uint64_t>(y + row) * stride_bytes;
                const std::uint64_t first =
                    (static_cast<std::uint64_t>(destination.offset_y) +
                     static_cast<std::uint64_t>(y + row) * 2u) *
                        m_info.pitch +
                    static_cast<std::uint64_t>(destination.offset_x) * 4u +
                    static_cast<std::uint64_t>(x) * 8u;
                auto* output0 = reinterpret_cast<volatile std::uint64_t*>(base + first);
                auto* output1 = reinterpret_cast<volatile std::uint64_t*>(
                    base + first + m_info.pitch);
                for (std::int32_t column = 0; column < region_width; ++column) {
                    const std::uint64_t word = LoadXrgb(
                        line, static_cast<std::uint32_t>(x + column));
                    const std::uint64_t pair = word | (word << 32);
                    output0[column] = pair;
                    output1[column] = pair;
                }
            }
            HAL::IO::Barrier();
            return lib::Ok<void>{};
        }
        if (m_info.bpp == 16 && (m_info.pitch % 4u) == 0 &&
            (destination.offset_x % 2u) == 0 && (destination.offset_y % 2u) == 0) {
            for (std::int32_t row = 0; row < region_height; ++row) {
                const auto* line = source +
                    static_cast<std::uint64_t>(y + row) * stride_bytes;
                const std::uint64_t first =
                    (static_cast<std::uint64_t>(destination.offset_y) +
                     static_cast<std::uint64_t>(y + row) * 2u) *
                        m_info.pitch +
                    static_cast<std::uint64_t>(destination.offset_x) * 2u +
                    static_cast<std::uint64_t>(x) * 4u;
                auto* output0 = reinterpret_cast<volatile std::uint32_t*>(base + first);
                auto* output1 = reinterpret_cast<volatile std::uint32_t*>(
                    base + first + m_info.pitch);
                for (std::int32_t column = 0; column < region_width; ++column) {
                    const std::uint32_t value = ToRgb565Word(
                        LoadXrgb(line, static_cast<std::uint32_t>(x + column)));
                    const std::uint32_t pair = value | (value << 16);
                    output0[column] = pair;
                    output1[column] = pair;
                }
            }
            HAL::IO::Barrier();
            return lib::Ok<void>{};
        }
    }

    const std::uint32_t destination_x = destination_x0 - destination.offset_x;
    const std::uint32_t destination_y = destination_y0 - destination.offset_y;
    const std::uint32_t destination_width = destination_x1 - destination_x0;
    const std::uint32_t destination_height = destination_y1 - destination_y0;
    if (m_info.bpp == 32) {
        ScaleImageRegion(Xrgb32Span{base}, source, stride_bytes, width, height,
                         destination.width, destination.height,
                         destination.offset_x, destination.offset_y,
                         destination_x, destination_y, destination_width,
                         destination_height, m_info.pitch, bytes_per_pixel);
    } else if (m_info.bpp == 16) {
        ScaleImageRegion(Rgb565Span{base}, source, stride_bytes, width, height,
                         destination.width, destination.height,
                         destination.offset_x, destination.offset_y,
                         destination_x, destination_y, destination_width,
                         destination_height, m_info.pitch, bytes_per_pixel);
    } else {
        ScaleImageRegion(Bgr24Span{base}, source, stride_bytes, width, height,
                         destination.width, destination.height,
                         destination.offset_x, destination.offset_y,
                         destination_x, destination_y, destination_width,
                         destination_height, m_info.pitch, bytes_per_pixel);
    }
    HAL::IO::Barrier();
    return lib::Ok<void>{};
}

GfxResult<void> Framebuffer::Fill(Pixel colour) {
    if (!m_info.ready || m_base == 0) {
        return lib::Err(GfxError::NotInitialised);
    }

    auto* base = reinterpret_cast<volatile std::uint8_t*>(m_base);
    const std::uint32_t word = colour.ToXrgb();

    if (m_info.bpp == 32) {
        for (std::uint32_t y = 0; y < m_info.height; ++y) {
            auto* out = reinterpret_cast<volatile std::uint32_t*>(
                base + static_cast<std::uint64_t>(y) * m_info.pitch);
            for (std::uint32_t x = 0; x < m_info.width; ++x) {
                out[x] = word;
            }
        }
    } else if (m_info.bpp == 16) {
        const std::uint16_t value = ToRgb565(colour);
        for (std::uint32_t y = 0; y < m_info.height; ++y) {
            auto* out = reinterpret_cast<volatile std::uint16_t*>(
                base + static_cast<std::uint64_t>(y) * m_info.pitch);
            for (std::uint32_t x = 0; x < m_info.width; ++x) {
                out[x] = value;
            }
        }
    } else {
        for (std::uint32_t y = 0; y < m_info.height; ++y) {
            auto* out = base + static_cast<std::uint64_t>(y) * m_info.pitch;
            for (std::uint32_t x = 0; x < m_info.width; ++x) {
                out[0] = colour.blue;
                out[1] = colour.green;
                out[2] = colour.red;
                out += 3;
            }
        }
    }

    HAL::IO::Barrier();
    return lib::Ok<void>{};
}

GfxResult<void> Framebuffer::FillRect(std::uint32_t x, std::uint32_t y,
                                         std::uint32_t width, std::uint32_t height,
                                         Pixel colour) {
    if (!m_info.ready || m_base == 0) {
        return lib::Err(GfxError::NotInitialised);
    }
    if (width == 0 || height == 0) {
        return lib::Err(GfxError::InvalidSize);
    }

    const std::uint32_t start_x = x < m_info.width ? x : m_info.width;
    const std::uint32_t start_y = y < m_info.height ? y : m_info.height;
    const std::uint64_t end_x = static_cast<std::uint64_t>(x) + width;
    const std::uint64_t end_y = static_cast<std::uint64_t>(y) + height;
    const std::uint32_t last_x =
        end_x < m_info.width ? static_cast<std::uint32_t>(end_x) : m_info.width;
    const std::uint32_t last_y =
        end_y < m_info.height ? static_cast<std::uint32_t>(end_y) : m_info.height;
    if (start_x >= last_x || start_y >= last_y) {
        return lib::Ok<void>{};
    }

    const std::uint64_t bytes_per_pixel = m_info.bpp / 8u;
    for (std::uint32_t row = start_y; row < last_y; ++row) {
        const std::uint64_t row_offset = static_cast<std::uint64_t>(row) * m_info.pitch;
        for (std::uint32_t column = start_x; column < last_x; ++column) {
            WritePixel(row_offset + static_cast<std::uint64_t>(column) * bytes_per_pixel,
                       colour);
        }
    }
    HAL::IO::Barrier();
    return lib::Ok<void>{};
}

GfxResult<void> Framebuffer::DrawText(std::uint32_t x, std::uint32_t y,
                                       const char* text, Pixel colour,
                                       std::uint32_t scale) {
    if (!m_info.ready || m_base == 0) {
        return lib::Err(GfxError::NotInitialised);
    }
    if (text == nullptr) {
        return lib::Err(GfxError::InvalidSize);
    }
    if (scale == 0) {
        scale = 1;
    }

    const std::uint32_t cell_width = FONT_WIDTH * scale;
    const std::uint32_t cell_height = FONT_HEIGHT * scale;
    const std::uint64_t bytes_per_pixel = m_info.bpp / 8u;
    std::uint32_t cursor = x;

    for (const char* character = text; *character != '\0'; ++character) {
        const auto codepoint = static_cast<std::uint8_t>(*character);
        if (codepoint == '\n') {
            cursor = x;
            y += cell_height;
            continue;
        }
        if (codepoint == '\r') {
            continue;
        }
        const std::uint8_t glyph =
            codepoint < 0x80 ? codepoint : static_cast<std::uint8_t>('?');
        for (std::uint32_t row = 0; row < FONT_HEIGHT; ++row) {
            const std::uint8_t bits = FONT_DATA[glyph][row];
            for (std::uint32_t column = 0; column < FONT_WIDTH; ++column) {
                if ((bits & (0x80u >> column)) == 0) {
                    continue;
                }
                for (std::uint32_t sy = 0; sy < scale; ++sy) {
                    for (std::uint32_t sx = 0; sx < scale; ++sx) {
                        const std::uint32_t px = cursor + column * scale + sx;
                        const std::uint32_t py = y + row * scale + sy;
                        if (px >= m_info.width || py >= m_info.height) {
                            continue;
                        }
                        WritePixel(static_cast<std::uint64_t>(py) * m_info.pitch +
                                       static_cast<std::uint64_t>(px) * bytes_per_pixel,
                                   colour);
                    }
                }
            }
        }
        cursor += cell_width;
    }
    HAL::IO::Barrier();
    return lib::Ok<void>{};
}

GfxResult<void> Framebuffer::SetPixel(std::uint32_t x, std::uint32_t y, Pixel colour) {
    if (!m_info.ready || m_base == 0) {
        return lib::Err(GfxError::NotInitialised);
    }
    if (x >= m_info.width || y >= m_info.height) {
        return lib::Err(GfxError::OutOfRange);
    }

    const std::uint64_t offset = static_cast<std::uint64_t>(y) * m_info.pitch +
                                 static_cast<std::uint64_t>(x) * (m_info.bpp / 8u);
    WritePixel(offset, colour);
    HAL::IO::Barrier();
    return lib::Ok<void>{};
}

Framebuffer& Screen() {
    return g_screen;
}

GfxResult<void> InitialiseFramebuffer(const HAL::BootInfo& info) {
    const auto result = Screen().Initialise(info);
    if (result.IsError()) {
        kernel::Console::Printf("[GFX] affichage indisponible : %s\n",
                                Describe(result.Error()));
        return result;
    }

    const DisplayInfo& display = Screen().Info();
    kernel::Console::Printf("[GFX] framebuffer %lux%lu, %u bpp, pas %lu\n",
                            static_cast<unsigned long>(display.width),
                            static_cast<unsigned long>(display.height),
                            static_cast<unsigned>(display.bpp),
                            static_cast<unsigned long>(display.pitch));

    // La surface est aussi un support mémoire fixe : le registre la décrit,
    // et `AttributesForMedium` sait qu'elle se projette en write-combining.
    if (!g_fb_medium_registered) {
        const HAL::Framebuffer& firmware = info.framebuffer;
        const std::uint64_t bytes =
            static_cast<std::uint64_t>(firmware.pitch) *
            static_cast<std::uint64_t>(firmware.height);

        memory::MemoryMediumTraits traits{};
        traits.access            = memory::MediumAccess::ReadWrite;
        traits.byte_addressable  = true;
        traits.executable        = false;
        traits.dma_capable       = false;
        traits.cache_coherent    = false;
        traits.persistent        = false;
        traits.allocatable       = false;
        traits.shareable         = true;
        traits.write_granularity = 1;

        auto* medium = new (static_cast<void*>(g_fb_medium_storage))
            memory::DirectMappedMedium();

        const auto configured = medium->Configure(
            "fb0",
            memory::PhysicalRange::FromLength(
                memory::PhysicalAddress{firmware.address}, bytes),
            memory::MemoryMediumKind::Framebuffer, traits);
        if (configured.IsOk() && memory::MemoryMedia().Register(*medium).IsOk()) {
            g_fb_medium_registered = true;
        }
    }

    return lib::Ok<void>{};
}

} /* namespace kernel::gfx */
