#include "gfx/framebuffer.hpp"

#include "hal/io.hpp"
#include "kernel/console.hpp"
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

    Framebuffer g_screen;

    constexpr std::uint32_t MAX_DIMENSION = 8192;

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
    if (!screen.valid || screen.address == 0 || screen.width == 0 || screen.height == 0 ||
        screen.pitch == 0) {
        return lib::Err(GfxError::InvalidFormat);
    }
    if (screen.bpp != 24 && screen.bpp != 32) {
        return lib::Err(GfxError::InvalidFormat);
    }
    if (screen.width > MAX_DIMENSION || screen.height > MAX_DIMENSION) {
        return lib::Err(GfxError::InvalidSize);
    }

    const std::uint64_t bytes =
        static_cast<std::uint64_t>(screen.pitch) * static_cast<std::uint64_t>(screen.height);

    // La mémoire vidéo est un périphérique : elle doit être projetée en
    // MemoryType::Device, sinon les écritures pourraient rester dans un cache
    // que le contrôleur graphique ne lit jamais.
    auto mapped = memory::MapDevice(memory::PhysicalAddress{screen.address}, bytes,
                                    "framebuffer");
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
    const std::uint64_t bytes_per_pixel = m_info.bpp / 8u;

    for (std::uint32_t y = 0; y < height; ++y) {
        const auto* row = source + static_cast<std::uint64_t>(y) * stride_bytes;
        const std::uint64_t destination =
            static_cast<std::uint64_t>(y) * m_info.pitch;

        for (std::uint32_t x = 0; x < width; ++x) {
            std::uint32_t word = 0;
            // L'image source est déclarée XRGB8888, donc les octets sont B,G,R,X
            // sur une machine little-endian. On les assemble sans supposer
            // l'alignement du pointeur d'appel.
            word = static_cast<std::uint32_t>(row[static_cast<std::size_t>(x) * 4 + 0]) |
                   (static_cast<std::uint32_t>(row[static_cast<std::size_t>(x) * 4 + 1]) << 8) |
                   (static_cast<std::uint32_t>(row[static_cast<std::size_t>(x) * 4 + 2]) << 16);

            WritePixel(destination + static_cast<std::uint64_t>(x) * bytes_per_pixel,
                       Pixel::FromXrgb(word));
        }
    }

    HAL::IO::Barrier();
    return lib::Ok<void>{};
}

GfxResult<void> Framebuffer::Fill(Pixel colour) {
    if (!m_info.ready || m_base == 0) {
        return lib::Err(GfxError::NotInitialised);
    }

    auto* base = reinterpret_cast<volatile std::uint8_t*>(m_base);
    const std::uint64_t bytes_per_pixel = m_info.bpp / 8u;
    const std::uint32_t word = colour.ToXrgb();

    for (std::uint32_t y = 0; y < m_info.height; ++y) {
        for (std::uint32_t x = 0; x < m_info.width; ++x) {
            const std::uint64_t offset = static_cast<std::uint64_t>(y) * m_info.pitch +
                                         static_cast<std::uint64_t>(x) * bytes_per_pixel;
            if (m_info.bpp == 32) {
                *reinterpret_cast<volatile std::uint32_t*>(base + offset) = word;
            } else {
                base[offset + 0] = colour.blue;
                base[offset + 1] = colour.green;
                base[offset + 2] = colour.red;
            }
        }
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
    return lib::Ok<void>{};
}

} /* namespace kernel::gfx */
