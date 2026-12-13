/**
 * @file font_sfnt.cpp
 * @brief Lecture des polices sfnt : tables communes, contours TrueType (glyf)
 *        et OpenType (CFF, Type 2 charstrings).
 *
 * Chaque lecture est bornée par la taille du fichier : une police tronquée ou
 * malveillante produit au pire un glyphe vide, jamais une lecture hors tampon.
 * Références : OpenType 1.9 (Microsoft), Adobe TN #5176 (CFF) et #5177 (Type 2).
 */

#include "gfx/font_outline.hpp"

#include "kernel/memory.hpp"

namespace aura::gfx::detail {

namespace {

    [[nodiscard]] std::uint32_t Tag(const char (&text)[5]) {
        return (static_cast<std::uint32_t>(static_cast<std::uint8_t>(text[0])) << 24) |
               (static_cast<std::uint32_t>(static_cast<std::uint8_t>(text[1])) << 16) |
               (static_cast<std::uint32_t>(static_cast<std::uint8_t>(text[2])) << 8) |
               static_cast<std::uint32_t>(static_cast<std::uint8_t>(text[3]));
    }

    /// Lecteur big-endian borné : hors limites, il renvoie 0.
    struct Reader {
        const std::uint8_t* data;
        std::size_t size;

        [[nodiscard]] bool Has(std::size_t offset, std::size_t length) const {
            return offset <= size && length <= size - offset;
        }
        [[nodiscard]] std::uint8_t U8(std::size_t offset) const {
            return offset < size ? data[offset] : 0;
        }
        [[nodiscard]] std::uint16_t U16(std::size_t offset) const {
            if (!Has(offset, 2)) return 0;
            return static_cast<std::uint16_t>((data[offset] << 8) | data[offset + 1]);
        }
        [[nodiscard]] std::int16_t S16(std::size_t offset) const {
            return static_cast<std::int16_t>(U16(offset));
        }
        [[nodiscard]] std::uint32_t U32(std::size_t offset) const {
            if (!Has(offset, 4)) return 0;
            return (static_cast<std::uint32_t>(data[offset]) << 24) |
                   (static_cast<std::uint32_t>(data[offset + 1]) << 16) |
                   (static_cast<std::uint32_t>(data[offset + 2]) << 8) |
                   static_cast<std::uint32_t>(data[offset + 3]);
        }
        /// Entier non signé de `bytes` octets (1 à 4), pour les INDEX CFF.
        [[nodiscard]] std::uint32_t UN(std::size_t offset, std::uint32_t bytes) const {
            std::uint32_t value = 0;
            for (std::uint32_t index = 0; index < bytes; ++index) {
                value = (value << 8) | U8(offset + index);
            }
            return value;
        }
    };

    // ------------------------------------------------------------------
    // CFF : INDEX et DICT
    // ------------------------------------------------------------------

    /// Structure INDEX d'un CFF : `count` objets de taille variable.
    struct CffIndex {
        std::size_t start = 0;  ///< position du champ count
        std::uint32_t count = 0;
        std::uint32_t offset_size = 0;
        std::size_t offsets = 0;
        std::size_t data = 0;  ///< octet précédant le premier objet (offsets 1-based)
        std::size_t end = 0;
        bool valid = false;

        static CffIndex At(const Reader& reader, std::size_t position, std::size_t limit) {
            CffIndex index;
            index.start = position;
            if (position == 0 || position + 2 > limit) return index;
            index.count = reader.U16(position);
            if (index.count == 0) {
                index.end = position + 2;
                index.valid = true;
                return index;
            }
            index.offset_size = reader.U8(position + 2);
            if (index.offset_size < 1 || index.offset_size > 4) return index;
            index.offsets = position + 3;
            const std::size_t table = static_cast<std::size_t>(index.count + 1) * index.offset_size;
            if (index.offsets + table > limit) return index;
            index.data = index.offsets + table - 1;
            const std::uint32_t last =
                reader.UN(index.offsets + index.count * index.offset_size, index.offset_size);
            index.end = index.data + last;
            if (last == 0 || index.end > limit) return index;
            index.valid = true;
            return index;
        }

        [[nodiscard]] bool Get(const Reader& reader, std::uint32_t item, std::size_t& begin,
                               std::size_t& finish) const {
            if (!valid || item >= count) return false;
            const std::uint32_t first = reader.UN(offsets + item * offset_size, offset_size);
            const std::uint32_t next = reader.UN(offsets + (item + 1) * offset_size, offset_size);
            if (first == 0 || next < first) return false;
            begin = data + first;
            finish = data + next;
            return finish <= end;
        }
    };

    /// Valeurs utiles d'un DICT CFF (Top, Font ou Private).
    struct CffDict {
        std::int32_t charstrings = 0;
        std::int32_t private_size = 0;
        std::int32_t private_offset = 0;
        std::int32_t subrs = 0;
        std::int32_t charstring_type = 2;
        std::int32_t fd_array = 0;
        std::int32_t fd_select = 0;
        bool cid = false;
    };

    CffDict ParseDict(const Reader& reader, std::size_t position, std::size_t end) {
        CffDict dict;
        std::int32_t operands[48]{};
        std::uint32_t count = 0;
        while (position < end) {
            const std::uint8_t byte = reader.U8(position++);
            if (byte <= 21) {
                std::uint32_t op = byte;
                if (byte == 12) op = 1200u + reader.U8(position++);
                const std::int32_t first = count > 0 ? operands[0] : 0;
                const std::int32_t second = count > 1 ? operands[1] : 0;
                switch (op) {
                    case 17: dict.charstrings = first; break;
                    case 18:
                        dict.private_size = first;
                        dict.private_offset = second;
                        break;
                    case 19: dict.subrs = first; break;
                    case 1206: dict.charstring_type = first; break;
                    case 1230: dict.cid = true; break;
                    case 1236: dict.fd_array = first; break;
                    case 1237: dict.fd_select = first; break;
                    default: break;
                }
                count = 0;
                continue;
            }
            std::int32_t value = 0;
            if (byte >= 32 && byte <= 246) {
                value = byte - 139;
            } else if (byte >= 247 && byte <= 250) {
                value = (byte - 247) * 256 + reader.U8(position++) + 108;
            } else if (byte >= 251 && byte <= 254) {
                value = -(byte - 251) * 256 - reader.U8(position++) - 108;
            } else if (byte == 28) {
                value = reader.S16(position);
                position += 2;
            } else if (byte == 29) {
                value = static_cast<std::int32_t>(reader.U32(position));
                position += 4;
            } else if (byte == 30) {
                // Réel (BCD) : seuls des entiers nous servent, on le saute.
                while (position < end) {
                    const std::uint8_t nibbles = reader.U8(position++);
                    if ((nibbles & 0x0F) == 0x0F || (nibbles & 0xF0) == 0xF0) break;
                }
            } else {
                break;  // octet réservé : DICT corrompu
            }
            if (count < 48) operands[count++] = value;
        }
        return dict;
    }

    [[nodiscard]] std::int32_t SubrBias(std::uint32_t count) {
        if (count < 1240) return 107;
        if (count < 33900) return 1131;
        return 32768;
    }

    // ------------------------------------------------------------------
    // Interprète Type 2
    // ------------------------------------------------------------------

    /// Les nombres Type 2 sont en 16.16 ; le contour attend des unités x 64.
    [[nodiscard]] constexpr std::int32_t ToOutline(std::int32_t fixed) { return fixed >> 10; }

    class Type2 {
    public:
        Type2(const Reader& reader, OutlineSink& sink, CffIndex global, CffIndex local)
            : m_reader(reader), m_sink(sink), m_global(global), m_local(local),
              m_global_bias(SubrBias(global.count)), m_local_bias(SubrBias(local.count)) {}

        bool Run(std::size_t begin, std::size_t end) {
            const bool ok = Execute(begin, end, 0) && !m_failed;
            if (m_open) m_sink.Close();
            return ok;
        }

    private:
        static constexpr std::uint32_t STACK = 48;
        static constexpr std::uint32_t MAX_DEPTH = 10;

        void Push(std::int32_t value) {
            if (m_count >= STACK) {
                m_failed = true;
                return;
            }
            m_stack[m_count++] = value;
        }

        void MoveTo(std::int32_t dx, std::int32_t dy) {
            if (m_open) m_sink.Close();
            m_x += dx;
            m_y += dy;
            m_sink.MoveTo(ToOutline(m_x), ToOutline(m_y));
            m_open = true;
        }
        void LineTo(std::int32_t dx, std::int32_t dy) {
            if (!m_open) MoveTo(0, 0);
            m_x += dx;
            m_y += dy;
            m_sink.LineTo(ToOutline(m_x), ToOutline(m_y));
        }
        void CurveTo(std::int32_t dx1, std::int32_t dy1, std::int32_t dx2, std::int32_t dy2,
                     std::int32_t dx3, std::int32_t dy3) {
            if (!m_open) MoveTo(0, 0);
            const std::int32_t x1 = m_x + dx1;
            const std::int32_t y1 = m_y + dy1;
            const std::int32_t x2 = x1 + dx2;
            const std::int32_t y2 = y1 + dy2;
            m_x = x2 + dx3;
            m_y = y2 + dy3;
            m_sink.CubicTo(ToOutline(x1), ToOutline(y1), ToOutline(x2), ToOutline(y2),
                           ToOutline(m_x), ToOutline(m_y));
        }

        /// Largeur optionnelle en tête de pile au premier opérateur qui la vide.
        void TakeWidth(bool odd_means_width) {
            if (!m_width_seen) {
                m_width_seen = true;
                if (odd_means_width && m_count > 0) m_base = 1;
            }
        }

        void Stems() {
            TakeWidth((m_count & 1u) != 0);
            m_stems += (m_count - m_base) / 2;
            Clear();
        }

        void Clear() {
            m_count = 0;
            m_base = 0;
        }

        [[nodiscard]] std::int32_t Arg(std::uint32_t index) const {
            return m_base + index < m_count ? m_stack[m_base + index] : 0;
        }
        [[nodiscard]] std::uint32_t Args() const { return m_count - m_base; }

        bool CallSubr(const CffIndex& index, std::int32_t bias, std::uint32_t depth) {
            if (m_count == 0) return false;
            const std::int32_t number = (m_stack[--m_count] >> 16) + bias;
            std::size_t begin = 0;
            std::size_t end = 0;
            if (number < 0 || !index.Get(m_reader, static_cast<std::uint32_t>(number), begin, end)) {
                return false;
            }
            return Execute(begin, end, depth + 1);
        }

        bool Execute(std::size_t position, std::size_t end, std::uint32_t depth) {
            if (depth > MAX_DEPTH) return false;
            while (position < end && !m_failed && !m_done) {
                const std::uint8_t byte = m_reader.U8(position++);
                if (byte >= 32) {
                    if (byte <= 246) {
                        Push((byte - 139) * 65536);
                    } else if (byte <= 250) {
                        Push(((byte - 247) * 256 + m_reader.U8(position++) + 108) * 65536);
                    } else if (byte <= 254) {
                        Push((-(byte - 251) * 256 - m_reader.U8(position++) - 108) * 65536);
                    } else {
                        Push(static_cast<std::int32_t>(m_reader.U32(position)));
                        position += 4;
                    }
                    continue;
                }
                if (byte == 28) {
                    Push(m_reader.S16(position) * 65536);
                    position += 2;
                    continue;
                }
                switch (byte) {
                    case 1:   // hstem
                    case 3:   // vstem
                    case 18:  // hstemhm
                    case 23:  // vstemhm
                        Stems();
                        break;
                    case 19:  // hintmask
                    case 20:  // cntrmask
                        Stems();
                        position += (m_stems + 7) / 8;
                        break;
                    case 21:  // rmoveto
                        TakeWidth(m_count > 2);
                        MoveTo(Arg(0), Arg(1));
                        Clear();
                        break;
                    case 22:  // hmoveto
                        TakeWidth(m_count > 1);
                        MoveTo(Arg(0), 0);
                        Clear();
                        break;
                    case 4:  // vmoveto
                        TakeWidth(m_count > 1);
                        MoveTo(0, Arg(0));
                        Clear();
                        break;
                    case 5:  // rlineto
                        for (std::uint32_t index = 0; index + 1 < Args(); index += 2) {
                            LineTo(Arg(index), Arg(index + 1));
                        }
                        Clear();
                        break;
                    case 6:  // hlineto
                    case 7:  // vlineto
                    {
                        bool horizontal = byte == 6;
                        for (std::uint32_t index = 0; index < Args(); ++index) {
                            if (horizontal) {
                                LineTo(Arg(index), 0);
                            } else {
                                LineTo(0, Arg(index));
                            }
                            horizontal = !horizontal;
                        }
                        Clear();
                        break;
                    }
                    case 8:  // rrcurveto
                        for (std::uint32_t index = 0; index + 5 < Args(); index += 6) {
                            CurveTo(Arg(index), Arg(index + 1), Arg(index + 2), Arg(index + 3),
                                    Arg(index + 4), Arg(index + 5));
                        }
                        Clear();
                        break;
                    case 24:  // rcurveline
                    {
                        std::uint32_t index = 0;
                        for (; index + 7 < Args(); index += 6) {
                            CurveTo(Arg(index), Arg(index + 1), Arg(index + 2), Arg(index + 3),
                                    Arg(index + 4), Arg(index + 5));
                        }
                        LineTo(Arg(index), Arg(index + 1));
                        Clear();
                        break;
                    }
                    case 25:  // rlinecurve
                    {
                        std::uint32_t index = 0;
                        for (; index + 7 < Args(); index += 2) {
                            LineTo(Arg(index), Arg(index + 1));
                        }
                        CurveTo(Arg(index), Arg(index + 1), Arg(index + 2), Arg(index + 3),
                                Arg(index + 4), Arg(index + 5));
                        Clear();
                        break;
                    }
                    case 26:  // vvcurveto
                    {
                        std::uint32_t index = 0;
                        std::int32_t dx1 = 0;
                        if ((Args() & 1u) != 0) dx1 = Arg(index++);
                        for (; index + 3 < Args(); index += 4) {
                            CurveTo(dx1, Arg(index), Arg(index + 1), Arg(index + 2), 0, Arg(index + 3));
                            dx1 = 0;
                        }
                        Clear();
                        break;
                    }
                    case 27:  // hhcurveto
                    {
                        std::uint32_t index = 0;
                        std::int32_t dy1 = 0;
                        if ((Args() & 1u) != 0) dy1 = Arg(index++);
                        for (; index + 3 < Args(); index += 4) {
                            CurveTo(Arg(index), dy1, Arg(index + 1), Arg(index + 2), Arg(index + 3), 0);
                            dy1 = 0;
                        }
                        Clear();
                        break;
                    }
                    case 30:  // vhcurveto
                    case 31:  // hvcurveto
                    {
                        bool horizontal = byte == 31;
                        std::uint32_t index = 0;
                        while (index + 3 < Args()) {
                            const bool last = Args() - index < 8;
                            const std::int32_t extra =
                                last && Args() - index == 5 ? Arg(index + 4) : 0;
                            if (horizontal) {
                                CurveTo(Arg(index), 0, Arg(index + 1), Arg(index + 2), extra,
                                        Arg(index + 3));
                            } else {
                                CurveTo(0, Arg(index), Arg(index + 1), Arg(index + 2), Arg(index + 3),
                                        extra);
                            }
                            index += 4;
                            horizontal = !horizontal;
                        }
                        Clear();
                        break;
                    }
                    case 10:  // callsubr
                        if (!CallSubr(m_local, m_local_bias, depth)) return false;
                        break;
                    case 29:  // callgsubr
                        if (!CallSubr(m_global, m_global_bias, depth)) return false;
                        break;
                    case 11:  // return
                        return true;
                    case 14:  // endchar
                        TakeWidth(m_count == 1 || m_count == 5);
                        m_done = true;
                        Clear();
                        return true;
                    case 12:
                        if (!Escape(m_reader.U8(position++))) return false;
                        break;
                    default:
                        return false;  // opérateur réservé
                }
            }
            return !m_failed;
        }

        bool Escape(std::uint8_t op) {
            switch (op) {
                case 35:  // flex
                    CurveTo(Arg(0), Arg(1), Arg(2), Arg(3), Arg(4), Arg(5));
                    CurveTo(Arg(6), Arg(7), Arg(8), Arg(9), Arg(10), Arg(11));
                    break;
                case 34:  // hflex : la seconde courbe redescend de dy2
                    CurveTo(Arg(0), 0, Arg(1), Arg(2), Arg(3), 0);
                    CurveTo(Arg(4), 0, Arg(5), -Arg(2), Arg(6), 0);
                    break;
                case 36:  // hflex1
                {
                    const std::int32_t y = m_y;
                    CurveTo(Arg(0), Arg(1), Arg(2), Arg(3), Arg(4), 0);
                    const std::int32_t y_after = m_y;
                    CurveTo(Arg(5), 0, Arg(6), Arg(7), Arg(8), y - (y_after + Arg(7)));
                    break;
                }
                case 37:  // flex1
                {
                    const std::int32_t x = m_x;
                    const std::int32_t y = m_y;
                    std::int32_t dx = 0;
                    std::int32_t dy = 0;
                    for (std::uint32_t index = 0; index < 10; index += 2) {
                        dx += Arg(index);
                        dy += Arg(index + 1);
                    }
                    CurveTo(Arg(0), Arg(1), Arg(2), Arg(3), Arg(4), Arg(5));
                    const bool horizontal = (dx < 0 ? -dx : dx) > (dy < 0 ? -dy : dy);
                    const std::int32_t last_x = horizontal ? Arg(10) : x - (m_x + Arg(6) + Arg(8));
                    const std::int32_t last_y = horizontal ? y - (m_y + Arg(7) + Arg(9)) : Arg(10);
                    CurveTo(Arg(6), Arg(7), Arg(8), Arg(9), last_x, last_y);
                    break;
                }
                default:
                    // Opérateurs arithmétiques et de stockage : réservés aux
                    // polices Type 1 converties, quasi absents en pratique.
                    return false;
            }
            Clear();
            return true;
        }

        const Reader& m_reader;
        OutlineSink& m_sink;
        CffIndex m_global;
        CffIndex m_local;
        std::int32_t m_global_bias;
        std::int32_t m_local_bias;
        std::int32_t m_stack[STACK]{};
        std::uint32_t m_count = 0;
        std::uint32_t m_base = 0;
        std::uint32_t m_stems = 0;
        std::int32_t m_x = 0;
        std::int32_t m_y = 0;
        bool m_open = false;
        bool m_width_seen = false;
        bool m_done = false;
        bool m_failed = false;
    };

} /* namespace */

// ----------------------------------------------------------------------
// Tables communes
// ----------------------------------------------------------------------

bool SfntFace::Parse(const std::uint8_t* bytes, std::size_t length) {
    Release();
    data = bytes;
    size = length;
    const Reader reader{bytes, length};
    std::size_t font = 0;
    if (reader.U32(0) == Tag("ttcf")) {
        // Collection : la première police seulement.
        if (reader.U32(8) == 0) return false;
        font = reader.U32(12);
    }
    const std::uint32_t version = reader.U32(font);
    if (version != 0x00010000u && version != Tag("true") && version != Tag("OTTO")) {
        return false;
    }
    const std::uint16_t table_count = reader.U16(font + 4);
    if (!reader.Has(font + 12, static_cast<std::size_t>(table_count) * 16)) return false;

    std::size_t head = 0, hhea = 0, maxp = 0, cmap_table = 0, post = 0, cff_table = 0, os2 = 0;
    std::size_t cmap_length = 0, cff_length = 0;
    for (std::uint16_t index = 0; index < table_count; ++index) {
        const std::size_t record = font + 12 + static_cast<std::size_t>(index) * 16;
        const std::uint32_t tag = reader.U32(record);
        const std::size_t offset = reader.U32(record + 8);
        const std::size_t table_length = reader.U32(record + 12);
        if (!reader.Has(offset, table_length)) continue;  // table hors fichier : ignorée
        if (tag == Tag("head")) head = offset;
        else if (tag == Tag("hhea")) hhea = offset;
        else if (tag == Tag("maxp")) maxp = offset;
        else if (tag == Tag("post")) post = offset;
        else if (tag == Tag("OS/2")) os2 = offset;
        else if (tag == Tag("hmtx")) { hmtx = offset; hmtx_size = table_length; }
        else if (tag == Tag("loca")) { loca = offset; loca_size = table_length; }
        else if (tag == Tag("glyf")) { glyf = offset; glyf_size = table_length; }
        else if (tag == Tag("cmap")) { cmap_table = offset; cmap_length = table_length; }
        else if (tag == Tag("CFF ")) { cff_table = offset; cff_length = table_length; }
    }
    if (head == 0 || hhea == 0 || maxp == 0 || cmap_table == 0 || hmtx == 0) return false;

    units_per_em = reader.U16(head + 18);
    if (units_per_em < 16 || units_per_em > 16384) return false;
    long_loca = reader.S16(head + 50) != 0;
    ascender = reader.S16(hhea + 4);
    descender = reader.S16(hhea + 6);
    if (ascender - descender <= 0 && os2 != 0) {
        ascender = static_cast<std::int16_t>(reader.U16(os2 + 74));
        descender = static_cast<std::int16_t>(-static_cast<std::int32_t>(reader.U16(os2 + 76)));
    }
    if (ascender - descender <= 0) {
        ascender = static_cast<std::int16_t>(units_per_em * 4 / 5);
        descender = static_cast<std::int16_t>(-static_cast<std::int32_t>(units_per_em) / 5);
    }
    metric_count = reader.U16(hhea + 34);
    glyph_count = reader.U16(maxp + 4);
    fixed_pitch = post != 0 && reader.U32(post + 12) != 0;
    if (glyph_count == 0 || metric_count == 0 ||
        hmtx_size < static_cast<std::size_t>(metric_count) * 4) {
        return false;
    }

    // cmap : Unicode complet (format 12) de préférence, puis BMP (format 4).
    const std::uint16_t subtable_count = reader.U16(cmap_table + 2);
    std::size_t best = 0;
    std::uint32_t best_score = 0;
    for (std::uint16_t index = 0; index < subtable_count; ++index) {
        const std::size_t record = cmap_table + 4 + static_cast<std::size_t>(index) * 8;
        const std::uint16_t platform = reader.U16(record);
        const std::uint16_t encoding = reader.U16(record + 2);
        const std::size_t offset = cmap_table + reader.U32(record + 4);
        if (offset >= cmap_table + cmap_length) continue;
        const std::uint16_t format = reader.U16(offset);
        std::uint32_t score = 0;
        const bool unicode = platform == 0 || (platform == 3 && (encoding == 1 || encoding == 10));
        if (unicode && format == 12) score = 4;
        else if (unicode && format == 4) score = 3;
        else if (unicode && format == 6) score = 2;
        else if (platform == 3 && encoding == 0 && format == 4) score = 1;
        if (score > best_score) {
            best_score = score;
            best = offset;
            cmap_symbol = platform == 3 && encoding == 0;
        }
    }
    if (best == 0) return false;
    cmap = best;
    cmap_end = cmap_table + cmap_length;
    cmap_format = reader.U16(best);

    if (cff_table != 0) {
        cff = true;
        return ParseCff(cff_table, cff_length);
    }
    if (glyf == 0 || loca == 0) return false;
    const std::size_t entry = long_loca ? 4 : 2;
    return loca_size >= (static_cast<std::size_t>(glyph_count) + 1) * entry;
}

void SfntFace::Release() {
    if (points != nullptr) free(points);
    *this = SfntFace{};
}

std::uint32_t SfntFace::GlyphIndex(char32_t codepoint) const {
    const Reader reader{data, cmap_end};
    if (cmap_symbol && codepoint < 0x100) codepoint |= 0xF000;  // polices « symbole »
    if (cmap_format == 12) {
        std::uint32_t low = 0;
        std::uint32_t high = reader.U32(cmap + 12);
        if (!reader.Has(cmap + 16, static_cast<std::size_t>(high) * 12)) return 0;
        while (low < high) {
            const std::uint32_t middle = low + (high - low) / 2;
            const std::size_t group = cmap + 16 + static_cast<std::size_t>(middle) * 12;
            const std::uint32_t first = reader.U32(group);
            const std::uint32_t last = reader.U32(group + 4);
            if (codepoint < first) {
                high = middle;
            } else if (codepoint > last) {
                low = middle + 1;
            } else {
                const std::uint32_t glyph = reader.U32(group + 8) + (codepoint - first);
                return glyph < glyph_count ? glyph : 0;
            }
        }
        return 0;
    }
    if (codepoint > 0xFFFF) return 0;
    if (cmap_format == 6) {
        const std::uint32_t first = reader.U16(cmap + 6);
        const std::uint32_t count = reader.U16(cmap + 8);
        if (codepoint < first || codepoint >= first + count) return 0;
        const std::uint32_t glyph = reader.U16(cmap + 10 + (codepoint - first) * 2);
        return glyph < glyph_count ? glyph : 0;
    }
    if (cmap_format != 4) return 0;
    const std::size_t segments = reader.U16(cmap + 6) / 2;
    const std::size_t ends = cmap + 14;
    const std::size_t starts = ends + segments * 2 + 2;
    const std::size_t deltas = starts + segments * 2;
    const std::size_t ranges = deltas + segments * 2;
    if (!reader.Has(ranges, segments * 2)) return 0;
    std::size_t low = 0;
    std::size_t high = segments;
    while (low < high) {
        const std::size_t middle = low + (high - low) / 2;
        if (reader.U16(ends + middle * 2) < codepoint) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    if (low >= segments) return 0;
    const std::uint32_t start = reader.U16(starts + low * 2);
    if (codepoint < start) return 0;
    const std::uint16_t delta = reader.U16(deltas + low * 2);
    const std::uint16_t range = reader.U16(ranges + low * 2);
    std::uint32_t glyph = 0;
    if (range == 0) {
        glyph = (codepoint + delta) & 0xFFFFu;
    } else {
        const std::size_t address = ranges + low * 2 + range + (codepoint - start) * 2;
        glyph = reader.U16(address);
        if (glyph != 0) glyph = (glyph + delta) & 0xFFFFu;
    }
    return glyph < glyph_count ? glyph : 0;
}

std::int32_t SfntFace::AdvanceUnits(std::uint32_t glyph) const {
    const Reader reader{data, size};
    const std::uint32_t metric = glyph < metric_count ? glyph : metric_count - 1u;
    return reader.U16(hmtx + static_cast<std::size_t>(metric) * 4);
}

bool SfntFace::Outline(std::uint32_t glyph, OutlineSink& sink) {
    if (glyph >= glyph_count) return false;
    if (cff) return CffOutline(glyph, sink);
    return TrueTypeOutline(glyph, sink, Transform{}, 0);
}

// ----------------------------------------------------------------------
// TrueType
// ----------------------------------------------------------------------

bool SfntFace::TrueTypeOutline(std::uint32_t glyph, OutlineSink& sink,
                               const Transform& transform, std::uint32_t depth) {
    if (depth > 8 || glyph >= glyph_count) return false;
    const Reader reader{data, size};
    std::size_t begin = 0;
    std::size_t end = 0;
    if (long_loca) {
        begin = reader.U32(loca + glyph * 4);
        end = reader.U32(loca + glyph * 4 + 4);
    } else {
        begin = static_cast<std::size_t>(reader.U16(loca + glyph * 2)) * 2;
        end = static_cast<std::size_t>(reader.U16(loca + glyph * 2 + 2)) * 2;
    }
    if (begin == end) return true;  // glyphe sans contour (espace)
    if (end < begin || end > glyf_size || end - begin < 10) return false;
    const Reader glyph_data{data + glyf + begin, end - begin};

    const std::int16_t contours = glyph_data.S16(0);
    if (contours < 0) {
        // Glyphe composite : chaque composante est un autre glyphe transformé.
        std::size_t position = 10;
        std::uint16_t flags = 0;
        do {
            flags = glyph_data.U16(position);
            const std::uint16_t component = glyph_data.U16(position + 2);
            position += 4;
            std::int32_t arg1 = 0;
            std::int32_t arg2 = 0;
            if ((flags & 0x0001) != 0) {  // ARG_1_AND_2_ARE_WORDS
                arg1 = glyph_data.S16(position);
                arg2 = glyph_data.S16(position + 2);
                position += 4;
            } else {
                arg1 = static_cast<std::int8_t>(glyph_data.U8(position));
                arg2 = static_cast<std::int8_t>(glyph_data.U8(position + 1));
                position += 2;
            }
            Transform local;
            if ((flags & 0x0002) != 0) {  // ARGS_ARE_XY_VALUES ; sinon points appariés, ignorés
                local.dx = arg1 * 64;
                local.dy = arg2 * 64;
            }
            if ((flags & 0x0008) != 0) {  // WE_HAVE_A_SCALE
                local.xx = local.yy = glyph_data.S16(position);
                position += 2;
            } else if ((flags & 0x0040) != 0) {  // X_AND_Y_SCALE
                local.xx = glyph_data.S16(position);
                local.yy = glyph_data.S16(position + 2);
                position += 4;
            } else if ((flags & 0x0080) != 0) {  // TWO_BY_TWO
                local.xx = glyph_data.S16(position);
                local.yx = glyph_data.S16(position + 2);
                local.xy = glyph_data.S16(position + 4);
                local.yy = glyph_data.S16(position + 6);
                position += 8;
            }
            if (!glyph_data.Has(position, 0)) return false;
            // Composition : transform(local(p)).
            Transform combined;
            combined.xx = static_cast<std::int32_t>(
                (static_cast<std::int64_t>(transform.xx) * local.xx +
                 static_cast<std::int64_t>(transform.xy) * local.yx) >> 14);
            combined.yx = static_cast<std::int32_t>(
                (static_cast<std::int64_t>(transform.yx) * local.xx +
                 static_cast<std::int64_t>(transform.yy) * local.yx) >> 14);
            combined.xy = static_cast<std::int32_t>(
                (static_cast<std::int64_t>(transform.xx) * local.xy +
                 static_cast<std::int64_t>(transform.xy) * local.yy) >> 14);
            combined.yy = static_cast<std::int32_t>(
                (static_cast<std::int64_t>(transform.yx) * local.xy +
                 static_cast<std::int64_t>(transform.yy) * local.yy) >> 14);
            combined.dx = static_cast<std::int32_t>(
                ((static_cast<std::int64_t>(transform.xx) * local.dx +
                  static_cast<std::int64_t>(transform.xy) * local.dy) >> 14) + transform.dx);
            combined.dy = static_cast<std::int32_t>(
                ((static_cast<std::int64_t>(transform.yx) * local.dx +
                  static_cast<std::int64_t>(transform.yy) * local.dy) >> 14) + transform.dy);
            if (!TrueTypeOutline(component, sink, combined, depth + 1)) return false;
        } while ((flags & 0x0020) != 0);  // MORE_COMPONENTS
        return true;
    }

    // Glyphe simple.
    const auto contour_count = static_cast<std::size_t>(contours);
    const std::size_t ends = 10;
    if (contour_count == 0) return true;
    const std::uint32_t point_count =
        static_cast<std::uint32_t>(glyph_data.U16(ends + (contour_count - 1) * 2)) + 1u;
    std::size_t position = ends + contour_count * 2;
    const std::uint16_t instructions = glyph_data.U16(position);
    position += 2u + instructions;
    if (!glyph_data.Has(position, 0)) return false;

    if (point_count > point_capacity) {
        auto* grown = static_cast<Point*>(malloc(sizeof(Point) * point_count));
        if (grown == nullptr) return false;
        if (points != nullptr) free(points);
        points = grown;
        point_capacity = point_count;
    }

    // Drapeaux (avec répétition), puis x, puis y en deltas.
    for (std::uint32_t index = 0; index < point_count;) {
        if (position >= glyph_data.size) return false;
        const std::uint8_t flag = glyph_data.U8(position++);
        std::uint32_t repeat = 1;
        if ((flag & 0x08) != 0) repeat += glyph_data.U8(position++);
        while (repeat-- > 0 && index < point_count) {
            points[index].on_curve = (flag & 0x01) != 0;
            points[index].x = flag;  // drapeau gardé le temps de lire les coordonnées
            ++index;
        }
    }
    std::int32_t value = 0;
    for (std::uint32_t index = 0; index < point_count; ++index) {
        const auto flag = static_cast<std::uint8_t>(points[index].x);
        if ((flag & 0x02) != 0) {
            const std::int32_t delta = glyph_data.U8(position++);
            value += (flag & 0x10) != 0 ? delta : -delta;
        } else if ((flag & 0x10) == 0) {
            value += glyph_data.S16(position);
            position += 2;
        }
        points[index].y = flag;  // drapeau conservé pour la passe y
        points[index].x = value;
    }
    value = 0;
    for (std::uint32_t index = 0; index < point_count; ++index) {
        const auto flag = static_cast<std::uint8_t>(points[index].y);
        if ((flag & 0x04) != 0) {
            const std::int32_t delta = glyph_data.U8(position++);
            value += (flag & 0x20) != 0 ? delta : -delta;
        } else if ((flag & 0x20) == 0) {
            value += glyph_data.S16(position);
            position += 2;
        }
        points[index].y = value;
    }
    if (position > glyph_data.size) return false;

    // Unités x 64, transformation de la composante appliquée.
    for (std::uint32_t index = 0; index < point_count; ++index) {
        const std::int64_t x = static_cast<std::int64_t>(points[index].x) * 64;
        const std::int64_t y = static_cast<std::int64_t>(points[index].y) * 64;
        points[index].x = static_cast<std::int32_t>(((transform.xx * x + transform.xy * y) >> 14) +
                                                    transform.dx);
        points[index].y = static_cast<std::int32_t>(((transform.yx * x + transform.yy * y) >> 14) +
                                                    transform.dy);
    }

    std::uint32_t first = 0;
    for (std::size_t contour = 0; contour < contour_count; ++contour) {
        const std::uint32_t last = glyph_data.U16(ends + contour * 2);
        if (last < first || last >= point_count) return false;
        const std::uint32_t count = last - first + 1;
        const Point* contour_points = points + first;
        first = last + 1;
        if (count < 2) continue;

        // Point de départ sur la courbe : le premier, sinon le dernier, sinon
        // le milieu des deux (deux points hors courbe consécutifs sous-entendent
        // un point sur la courbe à mi-chemin).
        std::int32_t start_x = 0;
        std::int32_t start_y = 0;
        std::uint32_t from = 0;
        std::uint32_t to = count;
        if (contour_points[0].on_curve) {
            start_x = contour_points[0].x;
            start_y = contour_points[0].y;
            from = 1;
        } else if (contour_points[count - 1].on_curve) {
            start_x = contour_points[count - 1].x;
            start_y = contour_points[count - 1].y;
            to = count - 1;
        } else {
            start_x = (contour_points[0].x + contour_points[count - 1].x) / 2;
            start_y = (contour_points[0].y + contour_points[count - 1].y) / 2;
        }
        sink.MoveTo(start_x, start_y);
        bool pending = false;
        std::int32_t control_x = 0;
        std::int32_t control_y = 0;
        for (std::uint32_t index = from; index < to; ++index) {
            const Point& point = contour_points[index];
            if (point.on_curve) {
                if (pending) {
                    sink.QuadTo(control_x, control_y, point.x, point.y);
                } else {
                    sink.LineTo(point.x, point.y);
                }
                pending = false;
            } else {
                if (pending) {
                    sink.QuadTo(control_x, control_y, (control_x + point.x) / 2,
                                (control_y + point.y) / 2);
                }
                control_x = point.x;
                control_y = point.y;
                pending = true;
            }
        }
        if (pending) {
            sink.QuadTo(control_x, control_y, start_x, start_y);
        }
        sink.Close();
    }
    return true;
}

// ----------------------------------------------------------------------
// OpenType / CFF
// ----------------------------------------------------------------------

bool SfntFace::ParseCff(std::size_t offset, std::size_t length) {
    const Reader reader{data, size};
    cff_base = offset;
    cff_end = offset + length;
    if (reader.U8(offset) != 1) return false;  // CFF2 (polices variables) non géré
    const std::size_t header_size = reader.U8(offset + 2);
    const CffIndex names = CffIndex::At(reader, offset + header_size, cff_end);
    if (!names.valid) return false;
    const CffIndex top = CffIndex::At(reader, names.end, cff_end);
    if (!top.valid || top.count == 0) return false;
    const CffIndex strings = CffIndex::At(reader, top.end, cff_end);
    if (!strings.valid) return false;
    const CffIndex global = CffIndex::At(reader, strings.end, cff_end);
    if (!global.valid) return false;
    global_subrs = global.start;

    std::size_t begin = 0;
    std::size_t end = 0;
    if (!top.Get(reader, 0, begin, end)) return false;
    const CffDict dict = ParseDict(reader, begin, end);
    if (dict.charstring_type != 2 || dict.charstrings <= 0) return false;
    charstrings = offset + static_cast<std::size_t>(dict.charstrings);
    const CffIndex glyphs = CffIndex::At(reader, charstrings, cff_end);
    if (!glyphs.valid || glyphs.count == 0) return false;
    if (glyphs.count < glyph_count) glyph_count = static_cast<std::uint16_t>(glyphs.count);

    if (dict.cid) {
        if (dict.fd_array <= 0 || dict.fd_select <= 0) return false;
        fd_array = offset + static_cast<std::size_t>(dict.fd_array);
        fd_select = offset + static_cast<std::size_t>(dict.fd_select);
        return CffIndex::At(reader, fd_array, cff_end).valid;
    }
    if (dict.private_size > 0 && dict.private_offset > 0) {
        const std::size_t private_start = offset + static_cast<std::size_t>(dict.private_offset);
        const CffDict private_dict =
            ParseDict(reader, private_start, private_start + static_cast<std::size_t>(dict.private_size));
        if (private_dict.subrs > 0) local_subrs = private_start + static_cast<std::size_t>(private_dict.subrs);
    }
    return true;
}

std::size_t SfntFace::LocalSubrsFor(std::uint32_t glyph) const {
    if (fd_array == 0) return local_subrs;
    const Reader reader{data, cff_end};
    // FDSelect : à quelle sous-police appartient le glyphe.
    std::uint32_t fd = 0;
    const std::uint8_t format = reader.U8(fd_select);
    if (format == 0) {
        fd = reader.U8(fd_select + 1 + glyph);
    } else if (format == 3) {
        const std::uint16_t ranges = reader.U16(fd_select + 1);
        for (std::uint16_t index = 0; index < ranges; ++index) {
            const std::size_t range = fd_select + 3 + static_cast<std::size_t>(index) * 3;
            const std::uint16_t first = reader.U16(range);
            const std::uint16_t next = reader.U16(range + 3);  // sentinelle après le dernier
            if (glyph >= first && glyph < next) {
                fd = reader.U8(range + 2);
                break;
            }
        }
    } else {
        return 0;
    }
    const CffIndex fonts = CffIndex::At(reader, fd_array, cff_end);
    std::size_t begin = 0;
    std::size_t end = 0;
    if (!fonts.Get(reader, fd, begin, end)) return 0;
    const CffDict font = ParseDict(reader, begin, end);
    if (font.private_size <= 0 || font.private_offset <= 0) return 0;
    const std::size_t private_start = cff_base + static_cast<std::size_t>(font.private_offset);
    const CffDict private_dict =
        ParseDict(reader, private_start, private_start + static_cast<std::size_t>(font.private_size));
    return private_dict.subrs > 0 ? private_start + static_cast<std::size_t>(private_dict.subrs) : 0;
}

bool SfntFace::CffOutline(std::uint32_t glyph, OutlineSink& sink) {
    const Reader reader{data, cff_end};
    const CffIndex glyphs = CffIndex::At(reader, charstrings, cff_end);
    std::size_t begin = 0;
    std::size_t end = 0;
    if (!glyphs.Get(reader, glyph, begin, end)) return false;
    const CffIndex global = CffIndex::At(reader, global_subrs, cff_end);
    const std::size_t local_offset = LocalSubrsFor(glyph);
    const CffIndex local = local_offset != 0 ? CffIndex::At(reader, local_offset, cff_end) : CffIndex{};
    Type2 interpreter(reader, sink, global, local);
    return interpreter.Run(begin, end);
}

} /* namespace aura::gfx::detail */
