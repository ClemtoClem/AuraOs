#include "gfx/font.hpp"

#include "gfx/font_cp437.hpp"
#include "gfx/font_outline.hpp"
#include "gfx/inflate.hpp"
#include "kernel/memory.hpp"
#include "sys/abi.hpp"

namespace aura::gfx {

namespace kgfx = aura::kernel::gfx;

namespace detail {

    /// Cache à correspondance directe des glyphes vectoriels rendus.
    struct GlyphCache {
        static constexpr std::uint32_t SLOTS = 512;

        struct Entry {
            char32_t codepoint = 0;
            std::int32_t size = 0;
            std::uint8_t* coverage = nullptr;
            std::int32_t width = 0;
            std::int32_t height = 0;
            std::int32_t left = 0;
            std::int32_t top = 0;
            bool used = false;
        };

        Entry entries[SLOTS]{};
        Rasterizer rasterizer{};

        [[nodiscard]] static std::uint32_t Slot(char32_t codepoint, std::int32_t size) {
            const std::uint32_t hash = static_cast<std::uint32_t>(codepoint) * 2654435761u ^
                                       static_cast<std::uint32_t>(size) * 40503u;
            return (hash >> 7) & (SLOTS - 1u);
        }

        void Release() {
            for (Entry& entry : entries) {
                if (entry.coverage != nullptr) free(entry.coverage);
                entry = Entry{};
            }
            rasterizer.Release();
        }
    };

} /* namespace detail */

namespace {

    constexpr std::uint32_t MISSING = 0xFFFFFFFFu;

    [[nodiscard]] std::uint32_t Le32(const std::uint8_t* bytes) {
        return static_cast<std::uint32_t>(bytes[0]) | (static_cast<std::uint32_t>(bytes[1]) << 8) |
               (static_cast<std::uint32_t>(bytes[2]) << 16) |
               (static_cast<std::uint32_t>(bytes[3]) << 24);
    }

    [[nodiscard]] std::int32_t Clamp(std::int32_t size) {
        if (size < FONT_MIN_SIZE) return FONT_MIN_SIZE;
        if (size > FONT_MAX_SIZE) return FONT_MAX_SIZE;
        return size;
    }

    /// Facteur entier d'une police bitmap de hauteur `height` pour `size`.
    [[nodiscard]] std::int32_t ScaleFor(std::int32_t height, std::int32_t size) {
        const std::int32_t scale = height > 0 ? size / height : 1;
        return scale < 1 ? 1 : scale;
    }

    /// Tri par tas (pas d'allocation, O(n log n)) de la table Unicode PSF.
    template <typename T>
    void HeapSort(T* items, std::uint32_t count) {
        const auto sift = [items](std::uint32_t root, std::uint32_t end) {
            while (2 * root + 1 < end) {
                std::uint32_t child = 2 * root + 1;
                if (child + 1 < end && items[child].codepoint < items[child + 1].codepoint) ++child;
                if (!(items[root].codepoint < items[child].codepoint)) return;
                const T swap = items[root];
                items[root] = items[child];
                items[child] = swap;
                root = child;
            }
        };
        for (std::uint32_t start = count / 2; start-- > 0;) sift(start, count);
        for (std::uint32_t end = count; end-- > 1;) {
            const T swap = items[0];
            items[0] = items[end];
            items[end] = swap;
            sift(0, end);
        }
    }

    /// Un point de code UTF-8 dans une table PSF2 ; `MISSING` si invalide.
    [[nodiscard]] char32_t Utf8At(const std::uint8_t* bytes, std::size_t end, std::size_t& position) {
        const std::uint8_t lead = bytes[position++];
        std::uint32_t extra = 0;
        char32_t value = 0;
        if (lead < 0x80) return lead;
        if ((lead & 0xE0) == 0xC0) {
            extra = 1;
            value = lead & 0x1Fu;
        } else if ((lead & 0xF0) == 0xE0) {
            extra = 2;
            value = lead & 0x0Fu;
        } else if ((lead & 0xF8) == 0xF0) {
            extra = 3;
            value = lead & 0x07u;
        } else {
            return MISSING;
        }
        while (extra-- > 0) {
            if (position >= end || (bytes[position] & 0xC0) != 0x80) return MISSING;
            value = (value << 6) | (bytes[position++] & 0x3Fu);
        }
        return value;
    }

} /* namespace */

const char* Describe(FontError error) {
    switch (error) {
        case FontError::None: return "aucune erreur";
        case FontError::NotFound: return "fichier introuvable";
        case FontError::TooLarge: return "fichier trop volumineux";
        case FontError::OutOfMemory: return "memoire insuffisante";
        case FontError::UnknownFormat: return "format de police inconnu";
        case FontError::Corrupt: return "police corrompue";
        case FontError::Unsupported: return "variante de police non geree";
    }
    return "erreur inconnue";
}

const char* Describe(FontFormat format) {
    switch (format) {
        case FontFormat::Builtin: return "integree";
        case FontFormat::Psf: return "PSF";
        case FontFormat::TrueType: return "TrueType";
        case FontFormat::OpenType: return "OpenType";
    }
    return "?";
}

std::uint32_t BitmapGlyph::Row(std::int32_t row) const {
    if (row < 0 || row >= height) return 0;
    if (words != nullptr) return static_cast<std::uint32_t>(words[row]) << 16;
    if (rows == nullptr) return 0;
    const std::uint8_t* bytes = rows + static_cast<std::size_t>(row) * row_bytes;
    std::uint32_t value = 0;
    for (std::uint32_t index = 0; index < 4; ++index) {
        value <<= 8;
        if (index < row_bytes) value |= bytes[index];
    }
    return value;
}

Font& Font::Builtin() {
    // Initialisation constante, destructeur trivial : ni garde ni atexit.
    static constinit Font builtin{BuiltinTag{}, kgfx::FONT_GLYPHS};
    return builtin;
}

FontError Font::Load(const std::uint8_t* data, std::size_t size, bool owned) {
    Release();
    const auto discard = [&]() {
        if (owned && data != nullptr) free(const_cast<std::uint8_t*>(data));
    };
    if (data == nullptr || size < 4) {
        discard();
        return FontError::UnknownFormat;
    }
    if (size > FONT_MAX_FILE) {
        discard();
        return FontError::TooLarge;
    }
    if (IsGzip(data, size)) {
        std::uint8_t* inflated = nullptr;
        std::size_t inflated_size = 0;
        const bool ok = Gunzip(data, size, inflated, inflated_size);
        discard();
        if (!ok) return FontError::Corrupt;
        return Load(inflated, inflated_size, true);
    }

    m_data = data;
    m_size = size;
    m_owned = owned;
    FontError error = FontError::UnknownFormat;
    const bool psf1 = data[0] == 0x36 && data[1] == 0x04;
    const bool psf2 = Le32(data) == 0x864AB572u;
    if (psf1 || psf2) {
        error = LoadPsf(data, size);
    } else if (data[0] == 0x00 && data[1] == 0x01 && data[2] == 0x00 && data[3] == 0x00) {
        error = LoadSfnt(data, size);
    } else if ((data[0] == 't' && data[1] == 'r' && data[2] == 'u' && data[3] == 'e') ||
               (data[0] == 'O' && data[1] == 'T' && data[2] == 'T' && data[3] == 'O') ||
               (data[0] == 't' && data[1] == 't' && data[2] == 'c' && data[3] == 'f')) {
        error = LoadSfnt(data, size);
    } else if ((data[0] == 'w' && data[1] == 'O' && data[2] == 'F' && data[3] == 'F') ||
               (data[0] == 'w' && data[1] == 'O' && data[2] == 'F' && data[3] == '2')) {
        error = FontError::Unsupported;
    }
    if (error != FontError::None) {
        Release();
        return error;
    }
    m_valid = true;
    return FontError::None;
}

FontError Font::LoadFile(aura::kernel::lib::StringView path) {
    namespace sys = aura::kernel::sys;
    Release();
    sys::FileStat stat;
    const auto status = sys::Invoke(
        sys::Number::FileStat,
        sys::Args::Of(reinterpret_cast<std::uintptr_t>(path.Data()), path.Size(),
                      reinterpret_cast<std::uintptr_t>(&stat)));
    if (!status.IsOk()) return FontError::NotFound;
    if (stat.size > FONT_MAX_FILE) return FontError::TooLarge;
    if (stat.size < 4) return FontError::UnknownFormat;
    const auto size = static_cast<std::size_t>(stat.size);
    auto* buffer = static_cast<std::uint8_t*>(malloc(size));
    if (buffer == nullptr) return FontError::OutOfMemory;
    std::size_t done = 0;
    while (done < size) {
        std::size_t chunk = size - done;
        if (chunk > sys::MAX_IO) chunk = static_cast<std::size_t>(sys::MAX_IO);
        const auto read = sys::Invoke(
            sys::Number::FileRead,
            sys::Args::Of(reinterpret_cast<std::uintptr_t>(path.Data()), path.Size(), done,
                          reinterpret_cast<std::uintptr_t>(buffer + done), chunk));
        if (!read.IsOk() || read.value <= 0) {
            free(buffer);
            return FontError::NotFound;
        }
        done += static_cast<std::size_t>(read.value);
    }
    return Load(buffer, size, true);
}

void Font::Release() {
    if (this == &Builtin()) return;
    if (m_cache != nullptr) {
        m_cache->Release();
        free(m_cache);
    }
    if (m_face != nullptr) {
        m_face->Release();
        free(m_face);
    }
    if (m_map != nullptr) free(m_map);
    if (m_owned && m_data != nullptr) free(const_cast<std::uint8_t*>(m_data));
    m_format = FontFormat::Builtin;
    m_valid = false;
    m_owned = false;
    m_monospace = false;
    m_data = nullptr;
    m_size = 0;
    m_glyph_count = 0;
    m_glyphs = nullptr;
    m_width = m_height = 0;
    m_row_bytes = m_glyph_bytes = 0;
    m_map = nullptr;
    m_map_count = 0;
    m_face = nullptr;
    m_cache = nullptr;
}

// ----------------------------------------------------------------------
// PSF
// ----------------------------------------------------------------------

FontError Font::LoadPsf(const std::uint8_t* data, std::size_t size) {
    std::size_t header = 0;
    std::size_t table = 0;
    bool has_table = false;
    bool wide_table = false;  // PSF1 : entrées UCS-2 ; PSF2 : UTF-8
    if (data[0] == 0x36 && data[1] == 0x04) {
        const std::uint8_t mode = data[2];
        m_glyph_count = (mode & 0x01) != 0 ? 512u : 256u;
        m_height = data[3];
        m_width = 8;
        header = 4;
        has_table = (mode & 0x06) != 0;
        wide_table = true;
    } else {
        if (size < 32) return FontError::Corrupt;
        header = Le32(data + 8);
        const std::uint32_t flags = Le32(data + 12);
        m_glyph_count = Le32(data + 16);
        m_glyph_bytes = Le32(data + 20);
        m_height = static_cast<std::int32_t>(Le32(data + 24));
        m_width = static_cast<std::int32_t>(Le32(data + 28));
        has_table = (flags & 0x01) != 0;
        if (header < 32 || header > size) return FontError::Corrupt;
    }
    if (m_width < 1 || m_height < 1 || m_height > 128 || m_glyph_count == 0 ||
        m_glyph_count > 65536) {
        return FontError::Corrupt;
    }
    if (m_width > 32) return FontError::Unsupported;
    m_row_bytes = (static_cast<std::uint32_t>(m_width) + 7u) / 8u;
    const std::uint32_t expected = m_row_bytes * static_cast<std::uint32_t>(m_height);
    if (m_glyph_bytes == 0) m_glyph_bytes = expected;
    if (m_glyph_bytes != expected) return FontError::Corrupt;
    const std::size_t glyph_area = static_cast<std::size_t>(m_glyph_count) * m_glyph_bytes;
    if (glyph_area > size - header) return FontError::Corrupt;
    m_glyphs = data + header;
    table = header + glyph_area;
    m_format = FontFormat::Psf;
    m_monospace = true;
    if (!has_table) return FontError::None;  // sans table : indice = point de code

    // Deux passes sur la table Unicode : compter, puis remplir. Les séquences
    // (caractère + diacritiques combinants) ne correspondent pas à un seul
    // point de code et sont ignorées.
    for (int pass = 0; pass < 2; ++pass) {
        std::uint32_t count = 0;
        std::size_t position = table;
        for (std::uint32_t glyph = 0; glyph < m_glyph_count && position < size; ++glyph) {
            bool sequence = false;
            for (;;) {
                char32_t codepoint = 0;
                if (wide_table) {
                    if (position + 2 > size) break;
                    codepoint = static_cast<char32_t>(data[position] | (data[position + 1] << 8));
                    position += 2;
                    if (codepoint == 0xFFFF) break;
                    if (codepoint == 0xFFFE) {
                        sequence = true;
                        continue;
                    }
                } else {
                    if (position >= size) break;
                    if (data[position] == 0xFF) {
                        ++position;
                        break;
                    }
                    if (data[position] == 0xFE) {
                        ++position;
                        sequence = true;
                        continue;
                    }
                    codepoint = Utf8At(data, size, position);
                    if (codepoint == MISSING) continue;
                }
                if (sequence) continue;
                if (pass == 1 && count < m_map_count) {
                    m_map[count] = CodepointGlyph{codepoint, glyph};
                }
                ++count;
            }
        }
        if (pass == 0) {
            if (count == 0) return FontError::None;
            m_map = static_cast<CodepointGlyph*>(malloc(sizeof(CodepointGlyph) * count));
            if (m_map == nullptr) return FontError::OutOfMemory;
            m_map_count = count;
        }
    }
    HeapSort(m_map, m_map_count);
    return FontError::None;
}

std::uint32_t Font::PsfGlyph(char32_t codepoint) const {
    if (m_map == nullptr) {
        return codepoint < m_glyph_count ? static_cast<std::uint32_t>(codepoint) : MISSING;
    }
    std::uint32_t low = 0;
    std::uint32_t high = m_map_count;
    while (low < high) {
        const std::uint32_t middle = low + (high - low) / 2;
        if (m_map[middle].codepoint == codepoint) return m_map[middle].glyph;
        if (m_map[middle].codepoint < codepoint) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return MISSING;
}

// ----------------------------------------------------------------------
// TrueType / OpenType
// ----------------------------------------------------------------------

FontError Font::LoadSfnt(const std::uint8_t* data, std::size_t size) {
    auto* face = static_cast<detail::SfntFace*>(malloc(sizeof(detail::SfntFace)));
    if (face == nullptr) return FontError::OutOfMemory;
    new (static_cast<void*>(face)) detail::SfntFace();
    m_face = face;
    if (!face->Parse(data, size)) {
        // Un CFF2 ou un CFF CID mal formé est « non géré » plutôt que corrompu.
        return face->cff ? FontError::Unsupported : FontError::Corrupt;
    }
    auto* cache = static_cast<detail::GlyphCache*>(malloc(sizeof(detail::GlyphCache)));
    if (cache == nullptr) return FontError::OutOfMemory;
    new (static_cast<void*>(cache)) detail::GlyphCache();
    m_cache = cache;
    m_format = face->cff ? FontFormat::OpenType : FontFormat::TrueType;
    m_glyph_count = face->glyph_count;
    m_monospace = face->fixed_pitch ||
                  face->AdvanceUnits(face->GlyphIndex('i')) == face->AdvanceUnits(face->GlyphIndex('M'));
    return FontError::None;
}

// ----------------------------------------------------------------------
// Métriques et glyphes
// ----------------------------------------------------------------------

std::int32_t Font::BuiltinHeight(std::int32_t size) const {
    // La plus grande hauteur native qui divise la taille (rendu net), sinon
    // la plus grande qui y tient.
    constexpr std::int32_t HEIGHTS[3] = {static_cast<std::int32_t>(kgfx::FONT_32_HEIGHT),
                                         static_cast<std::int32_t>(kgfx::FONT_24_HEIGHT),
                                         static_cast<std::int32_t>(kgfx::FONT_HEIGHT)};
    for (const std::int32_t height : HEIGHTS) {
        if (size % height == 0) return height;
    }
    for (const std::int32_t height : HEIGHTS) {
        if (height <= size) return height;
    }
    return static_cast<std::int32_t>(kgfx::FONT_HEIGHT);
}

std::int32_t Font::NativeHeight() const {
    if (m_format == FontFormat::Psf) return m_height;
    return static_cast<std::int32_t>(kgfx::FONT_HEIGHT);
}

bool Font::HasGlyph(char32_t codepoint) const {
    if (!m_valid) return false;
    switch (m_format) {
        case FontFormat::Builtin: return kgfx::FindGlyph(codepoint) != kgfx::GLYPH_MISSING;
        case FontFormat::Psf: return PsfGlyph(codepoint) != MISSING;
        default: return m_face != nullptr && m_face->GlyphIndex(codepoint) != 0;
    }
}

std::int32_t Font::LineHeight(std::int32_t size) const {
    size = Clamp(size);
    switch (m_format) {
        case FontFormat::Builtin: {
            const std::int32_t height = BuiltinHeight(size);
            return height * ScaleFor(height, size);
        }
        case FontFormat::Psf: return m_height * ScaleFor(m_height, size);
        default: return size;
    }
}

std::int32_t Font::Baseline(std::int32_t size) const {
    size = Clamp(size);
    if (IsBitmap() || m_face == nullptr) return LineHeight(size) * 3 / 4;
    const std::int32_t extent = m_face->ascender - m_face->descender;
    return (m_face->ascender * size + extent / 2) / extent;
}

std::int32_t Font::Advance(char32_t codepoint, std::int32_t size) const {
    size = Clamp(size);
    switch (m_format) {
        case FontFormat::Builtin: {
            const std::int32_t height = BuiltinHeight(size);
            const std::int32_t width = height == static_cast<std::int32_t>(kgfx::FONT_32_HEIGHT)
                                           ? static_cast<std::int32_t>(kgfx::FONT_32_WIDTH)
                                       : height == static_cast<std::int32_t>(kgfx::FONT_24_HEIGHT)
                                           ? static_cast<std::int32_t>(kgfx::FONT_24_WIDTH)
                                           : static_cast<std::int32_t>(kgfx::FONT_WIDTH);
            return width * ScaleFor(height, size);
        }
        case FontFormat::Psf: return m_width * ScaleFor(m_height, size);
        default: {
            if (m_face == nullptr) return 0;
            std::uint32_t glyph = m_face->GlyphIndex(codepoint);
            if (glyph == 0) glyph = m_face->GlyphIndex('?');
            const std::int32_t extent = m_face->ascender - m_face->descender;
            return (m_face->AdvanceUnits(glyph) * size + extent / 2) / extent;
        }
    }
}

bool Font::Bitmap(char32_t codepoint, std::int32_t size, BitmapGlyph& glyph) const {
    glyph = BitmapGlyph{};
    if (!m_valid) return false;
    size = Clamp(size);
    if (m_format == FontFormat::Builtin) {
        const std::uint16_t index = kgfx::GlyphIndex(codepoint);
        const std::int32_t height = BuiltinHeight(size);
        glyph.height = height;
        glyph.scale = ScaleFor(height, size);
        if (height == static_cast<std::int32_t>(kgfx::FONT_32_HEIGHT)) {
            glyph.words = kgfx::FONT_DATA_32[index];
            glyph.width = static_cast<std::int32_t>(kgfx::FONT_32_WIDTH);
        } else if (height == static_cast<std::int32_t>(kgfx::FONT_24_HEIGHT)) {
            glyph.words = kgfx::FONT_DATA_24[index];
            glyph.width = static_cast<std::int32_t>(kgfx::FONT_24_WIDTH);
        } else {
            glyph.rows = kgfx::FONT_DATA[index];
            glyph.row_bytes = 1;
            glyph.width = static_cast<std::int32_t>(kgfx::FONT_WIDTH);
        }
        return true;
    }
    if (m_format != FontFormat::Psf) return false;
    std::uint32_t index = PsfGlyph(codepoint);
    if (index == MISSING) index = PsfGlyph(0xFFFD);
    if (index == MISSING) index = PsfGlyph('?');
    if (index == MISSING || index >= m_glyph_count) index = 0;
    glyph.rows = m_glyphs + static_cast<std::size_t>(index) * m_glyph_bytes;
    glyph.row_bytes = m_row_bytes;
    glyph.width = m_width;
    glyph.height = m_height;
    glyph.scale = ScaleFor(m_height, size);
    return true;
}

bool Font::Render(char32_t codepoint, std::int32_t size, GlyphImage& image) {
    image = GlyphImage{};
    if (!m_valid || m_face == nullptr || m_cache == nullptr) return false;
    size = Clamp(size);

    detail::GlyphCache::Entry& entry = m_cache->entries[detail::GlyphCache::Slot(codepoint, size)];
    if (!entry.used || entry.codepoint != codepoint || entry.size != size) {
        if (entry.coverage != nullptr) free(entry.coverage);
        entry = detail::GlyphCache::Entry{};

        std::uint32_t glyph = m_face->GlyphIndex(codepoint);
        if (glyph == 0) glyph = m_face->GlyphIndex(0xFFFD);
        if (glyph == 0) glyph = m_face->GlyphIndex('?');
        const std::int32_t extent = m_face->ascender - m_face->descender;
        detail::Rasterizer& rasterizer = m_cache->rasterizer;
        // Unités x 64 vers pixels 24.8 : x * size * 256 / (extent * 64).
        rasterizer.Begin(static_cast<std::int64_t>(size) * 4, extent, Baseline(size) * 256);
        if (!m_face->Outline(glyph, rasterizer)) {
            // Contour illisible : on le traite comme vide plutôt que d'échouer
            // à chaque tracé ; le cache retient le résultat.
            rasterizer.Begin(1, 1, 0);
        }
        if (!rasterizer.Finish(entry.coverage, entry.width, entry.height, entry.left, entry.top)) {
            return false;
        }
        entry.codepoint = codepoint;
        entry.size = size;
        entry.used = true;
    }
    image.coverage = entry.coverage;
    image.width = entry.width;
    image.height = entry.height;
    image.left = entry.left;
    image.top = entry.top;
    return true;
}

} /* namespace aura::gfx */
