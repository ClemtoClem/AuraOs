#include "doc/pdf.hpp"

#include "doc/codec.hpp"
#include "doc/metrics.hpp"
#include "kernel/memory.hpp"

namespace aura::doc {

namespace {

    void AppendUnsigned(String& out, std::uint64_t value) {
        char digits[24];
        std::size_t count = 0;
        do {
            digits[count++] = static_cast<char>('0' + value % 10);
            value /= 10;
        } while (value != 0);
        while (count > 0) out.PushBack(digits[--count]);
    }

    void AppendInt(String& out, std::int64_t value) {
        if (value < 0) {
            out.PushBack('-');
            AppendUnsigned(out, static_cast<std::uint64_t>(-value));
        } else {
            AppendUnsigned(out, static_cast<std::uint64_t>(value));
        }
    }

    /// Nombre a deux decimales (centiemes de point -> points).
    void AppendCp(String& out, Cp value) {
        std::int64_t v = value;
        if (v < 0) {
            out.PushBack('-');
            v = -v;
        }
        AppendUnsigned(out, static_cast<std::uint64_t>(v / 100));
        const auto fraction = static_cast<std::uint32_t>(v % 100);
        if (fraction != 0) {
            out.PushBack('.');
            out.PushBack(static_cast<char>('0' + fraction / 10));
            if (fraction % 10 != 0) out.PushBack(static_cast<char>('0' + fraction % 10));
        }
    }

    /// Composante de couleur 0..255 en 0..1 a trois decimales.
    void AppendComponent(String& out, std::uint32_t component) {
        const std::uint32_t thousandths = (component * 1000 + 127) / 255;
        if (thousandths >= 1000) {
            out.PushBack('1');
            return;
        }
        out.Append("0.");
        out.PushBack(static_cast<char>('0' + thousandths / 100));
        out.PushBack(static_cast<char>('0' + thousandths / 10 % 10));
        out.PushBack(static_cast<char>('0' + thousandths % 10));
    }

    void AppendColor(String& out, std::uint32_t rgba, const char* op) {
        AppendComponent(out, rgba >> 24);
        out.PushBack(' ');
        AppendComponent(out, (rgba >> 16) & 0xFFu);
        out.PushBack(' ');
        AppendComponent(out, (rgba >> 8) & 0xFFu);
        out.PushBack(' ');
        out.Append(op);
        out.PushBack('\n');
    }

    /// Chaine PDF litterale en WinAnsi, caracteres speciaux echappes.
    void AppendLiteral(String& out, StringView utf8) {
        out.PushBack('(');
        for (std::size_t index = 0; index < utf8.Size();) {
            std::uint8_t byte = ToWinAnsi(DecodeUtf8(utf8, index));
            if (byte == 0) byte = '?';
            if (byte == '(' || byte == ')' || byte == '\\') {
                out.PushBack('\\');
                out.PushBack(static_cast<char>(byte));
            } else if (byte < 32 || byte >= 127) {
                out.PushBack('\\');
                out.PushBack(static_cast<char>('0' + (byte >> 6)));
                out.PushBack(static_cast<char>('0' + ((byte >> 3) & 7)));
                out.PushBack(static_cast<char>('0' + (byte & 7)));
            } else {
                out.PushBack(static_cast<char>(byte));
            }
        }
        out.PushBack(')');
    }

    void AppendReference(String& out, std::uint32_t object) {
        AppendUnsigned(out, object);
        out.Append(" 0 R");
    }

    class Writer {
    public:
        explicit Writer(String& out) : m_out(out) {}

        void Begin(std::uint32_t object) {
            if (object < m_offsets.GetSize()) m_offsets[object] = m_out.GetLength();
            AppendUnsigned(m_out, object);
            m_out.Append(" 0 obj\n");
        }
        void End() { m_out.Append("\nendobj\n"); }

        void Stream(std::uint32_t object, StringView dictionary_extra, StringView data) {
            Begin(object);
            m_out.Append("<< /Length ");
            AppendUnsigned(m_out, data.Size());
            m_out.Append(dictionary_extra);
            m_out.Append(" >>\nstream\n");
            m_out.Append(data);
            m_out.Append("\nendstream");
            End();
        }

        void Reserve(std::uint32_t count) {
            m_offsets.Clear();
            for (std::uint32_t index = 0; index <= count; ++index) m_offsets.PushBack(0);
        }

        void Finish(std::uint32_t root, std::uint32_t info) {
            const std::size_t xref = m_out.GetLength();
            m_out.Append("xref\n0 ");
            AppendUnsigned(m_out, m_offsets.GetSize());
            m_out.Append("\n0000000000 65535 f \n");
            for (std::size_t index = 1; index < m_offsets.GetSize(); ++index) {
                char entry[21];
                std::size_t value = m_offsets[index];
                for (int digit = 9; digit >= 0; --digit) {
                    entry[digit] = static_cast<char>('0' + value % 10);
                    value /= 10;
                }
                const char tail[] = " 00000 n \n";
                for (std::size_t at = 0; at < 10; ++at) entry[10 + at] = tail[at];
                m_out.Append(StringView{entry, 20});
            }
            m_out.Append("trailer\n<< /Size ");
            AppendUnsigned(m_out, m_offsets.GetSize());
            m_out.Append(" /Root ");
            AppendReference(m_out, root);
            m_out.Append(" /Info ");
            AppendReference(m_out, info);
            m_out.Append(" >>\nstartxref\n");
            AppendUnsigned(m_out, xref);
            m_out.Append("\n%%EOF\n");
        }

    private:
        String& m_out;
        Vector<std::size_t> m_offsets{};
    };

    struct Outline {
        std::uint32_t object = 0;
        std::uint32_t parent = 0;  ///< indice + 1 du parent ; 0 : racine
        std::uint32_t first = 0;   ///< indices + 1
        std::uint32_t last = 0;
        std::uint32_t previous = 0;
        std::uint32_t next = 0;
        std::uint32_t count = 0;   ///< descendants
    };

    void PageContent(const Document& document, const Layout& layout, std::uint32_t page_index,
                     const Vector<std::uint32_t>& picture_ids, String& content) {
        const LaidPage& page = layout.pages[page_index];
        const Cp height = layout.PageHeight();
        content.Append("q\n");
        for (const LaidBox& box : page.boxes) {
            const Cp bottom = height - (box.y + box.height);
            if (box.fill != 0) {
                AppendColor(content, box.fill, "rg");
                AppendCp(content, box.x);
                content.PushBack(' ');
                AppendCp(content, bottom);
                content.PushBack(' ');
                AppendCp(content, box.width);
                content.PushBack(' ');
                AppendCp(content, box.height);
                content.Append(" re f\n");
            }
            if (box.stroke != 0 && box.stroke_width > 0) {
                AppendColor(content, box.stroke, "RG");
                AppendCp(content, box.stroke_width);
                content.Append(" w ");
                AppendCp(content, box.x);
                content.PushBack(' ');
                AppendCp(content, bottom);
                content.PushBack(' ');
                AppendCp(content, box.width);
                content.PushBack(' ');
                AppendCp(content, box.height);
                content.Append(" re S\n");
            }
        }
        for (const LaidImage& image : page.images) {
            std::size_t slot = picture_ids.GetSize();
            for (std::size_t index = 0; index < picture_ids.GetSize(); ++index) {
                if (picture_ids[index] == image.picture) slot = index;
            }
            if (slot == picture_ids.GetSize()) continue;
            content.Append("q ");
            AppendCp(content, image.width);
            content.Append(" 0 0 ");
            AppendCp(content, image.height);
            content.PushBack(' ');
            AppendCp(content, image.x);
            content.PushBack(' ');
            AppendCp(content, height - (image.y + image.height));
            content.Append(" cm /Im");
            AppendUnsigned(content, slot);
            content.Append(" Do Q\n");
        }
        for (const LaidRun& run : page.runs) {
            const StringView text = layout.RunText(document, page_index, run);
            if (text.Empty()) continue;
            content.Append("BT /F");
            AppendUnsigned(content, run.font);
            content.PushBack(' ');
            AppendCp(content, run.size);
            content.Append(" Tf ");
            AppendColor(content, run.color, "rg");
            if (run.word_spacing != 0) {
                AppendCp(content, run.word_spacing);
                content.Append(" Tw ");
            }
            AppendCp(content, run.x);
            content.PushBack(' ');
            AppendCp(content, height - run.baseline);
            content.Append(" Td ");
            AppendLiteral(content, text);
            content.Append(" Tj");
            if (run.word_spacing != 0) content.Append(" 0 Tw");
            content.Append(" ET\n");
        }
        content.Append("Q\n");
    }

} /* namespace */

bool ExportPdf(const Document& document, const Layout& layout, String& out, aura::kernel::lib::Text& error) {
    out.Clear();
    error.Clear();
    if (layout.pages.IsEmpty()) {
        error.Assign("document vide");
        return false;
    }
    // Images reellement affichees, une seule fois chacune.
    Vector<std::uint32_t> pictures;
    std::size_t estimate = 4096;
    for (const LaidPage& page : layout.pages) {
        estimate += page.runs.GetSize() * 96 + page.boxes.GetSize() * 80;
        for (const LaidImage& image : page.images) {
            bool known = false;
            for (const std::uint32_t id : pictures) known = known || id == image.picture;
            const Picture* picture = document.FindPicture(image.picture);
            if (!known && picture != nullptr) {
                pictures.PushBack(image.picture);
                estimate += static_cast<std::size_t>(picture->Width()) * picture->Height() * 4 + 1024;
            }
        }
    }
    if (estimate > MAX_PDF) {
        error.Assign("document trop volumineux pour l'export PDF");
        return false;
    }
    bool used_fonts[STANDARD_FONT_COUNT]{};
    for (const LaidPage& page : layout.pages) {
        for (const LaidRun& run : page.runs) used_fonts[run.font < STANDARD_FONT_COUNT ? run.font : 0] = true;
    }

    // Numeros d'objets.
    const std::uint32_t catalog = 1;
    const std::uint32_t pages_object = 2;
    const std::uint32_t info = 3;
    std::uint32_t next = 4;
    const bool outlines = !layout.headings.IsEmpty();
    const std::uint32_t outline_root = outlines ? next++ : 0;
    std::uint32_t font_objects[STANDARD_FONT_COUNT]{};
    for (std::size_t font = 0; font < STANDARD_FONT_COUNT; ++font) {
        if (used_fonts[font]) font_objects[font] = next++;
    }
    Vector<std::uint32_t> image_objects;
    Vector<std::uint32_t> mask_objects;
    for (const std::uint32_t id : pictures) {
        image_objects.PushBack(next++);
        mask_objects.PushBack(document.FindPicture(id)->HasAlpha() ? next++ : 0);
    }
    const std::uint32_t first_page = next;
    next += static_cast<std::uint32_t>(layout.pages.GetSize()) * 2;
    Vector<Outline> items;
    for (std::size_t index = 0; index < layout.headings.GetSize(); ++index) {
        Outline item;
        item.object = next++;
        items.PushBack(item);
    }
    // Arborescence des signets : le parent est le titre precedent de niveau inferieur.
    for (std::size_t index = 0; index < items.GetSize(); ++index) {
        const std::uint8_t level = layout.headings[index].level;
        std::uint32_t parent = 0;
        for (std::size_t back = index; back > 0; --back) {
            if (layout.headings[back - 1].level < level) {
                parent = static_cast<std::uint32_t>(back);
                break;
            }
        }
        items[index].parent = parent;
        const auto self = static_cast<std::uint32_t>(index + 1);
        if (parent == 0) continue;
        Outline& owner = items[parent - 1];
        if (owner.first == 0) owner.first = self;
        if (owner.last != 0) {
            items[owner.last - 1].next = self;
            items[index].previous = owner.last;
        }
        owner.last = self;
    }
    std::uint32_t root_first = 0;
    std::uint32_t root_last = 0;
    for (std::size_t index = 0; index < items.GetSize(); ++index) {
        if (items[index].parent != 0) continue;
        const auto self = static_cast<std::uint32_t>(index + 1);
        if (root_first == 0) root_first = self;
        if (root_last != 0) {
            items[root_last - 1].next = self;
            items[index].previous = root_last;
        }
        root_last = self;
    }
    for (std::size_t index = items.GetSize(); index > 0; --index) {
        const Outline& item = items[index - 1];
        if (item.parent != 0) items[item.parent - 1].count += item.count + 1;
    }

    Writer writer(out);
    writer.Reserve(next - 1);
    out.Reserve(estimate);
    out.Append("%PDF-1.4\n%\xE2\xE3\xCF\xD3\n");

    String dictionary;
    writer.Begin(catalog);
    out.Append("<< /Type /Catalog /Pages ");
    AppendReference(out, pages_object);
    if (outlines) {
        out.Append(" /Outlines ");
        AppendReference(out, outline_root);
        out.Append(" /PageMode /UseOutlines");
    }
    out.Append(" >>");
    writer.End();

    writer.Begin(pages_object);
    out.Append("<< /Type /Pages /Count ");
    AppendUnsigned(out, layout.pages.GetSize());
    out.Append(" /Kids [");
    for (std::size_t index = 0; index < layout.pages.GetSize(); ++index) {
        out.PushBack(' ');
        AppendReference(out, first_page + static_cast<std::uint32_t>(index) * 2);
    }
    out.Append(" ] >>");
    writer.End();

    writer.Begin(info);
    out.Append("<< /Producer (AuraOS Editeur) /Creator (AuraOS Editeur)");
    if (!document.title.IsEmpty()) {
        out.Append(" /Title ");
        AppendLiteral(out, document.title.View());
    }
    out.Append(" >>");
    writer.End();

    for (std::size_t font = 0; font < STANDARD_FONT_COUNT; ++font) {
        if (font_objects[font] == 0) continue;
        writer.Begin(font_objects[font]);
        out.Append("<< /Type /Font /Subtype /Type1 /BaseFont /");
        out.Append(FontName(static_cast<FontId>(font)));
        out.Append(" /Encoding /WinAnsiEncoding >>");
        writer.End();
    }

    for (std::size_t index = 0; index < pictures.GetSize(); ++index) {
        const Picture& picture = *document.FindPicture(pictures[index]);
        const std::size_t pixels = static_cast<std::size_t>(picture.Width()) * picture.Height();
        auto* buffer = static_cast<std::uint8_t*>(malloc(pixels * 3 + 1));
        if (buffer == nullptr) {
            error.Assign("memoire insuffisante pour les images");
            out.Clear();
            return false;
        }
        for (std::size_t pixel = 0; pixel < pixels; ++pixel) {
            buffer[pixel * 3] = picture.Rgba()[pixel * 4];
            buffer[pixel * 3 + 1] = picture.Rgba()[pixel * 4 + 1];
            buffer[pixel * 3 + 2] = picture.Rgba()[pixel * 4 + 2];
        }
        String data;
        ZlibStore(buffer, pixels * 3, data);
        dictionary.Clear();
        dictionary.Append(" /Type /XObject /Subtype /Image /Width ");
        AppendUnsigned(dictionary, picture.Width());
        dictionary.Append(" /Height ");
        AppendUnsigned(dictionary, picture.Height());
        dictionary.Append(" /ColorSpace /DeviceRGB /BitsPerComponent 8 /Filter /FlateDecode");
        if (mask_objects[index] != 0) {
            dictionary.Append(" /SMask ");
            AppendReference(dictionary, mask_objects[index]);
        }
        writer.Stream(image_objects[index], dictionary.View(), data.View());
        if (mask_objects[index] != 0) {
            for (std::size_t pixel = 0; pixel < pixels; ++pixel) buffer[pixel] = picture.Rgba()[pixel * 4 + 3];
            data.Clear();
            ZlibStore(buffer, pixels, data);
            dictionary.Clear();
            dictionary.Append(" /Type /XObject /Subtype /Image /Width ");
            AppendUnsigned(dictionary, picture.Width());
            dictionary.Append(" /Height ");
            AppendUnsigned(dictionary, picture.Height());
            dictionary.Append(" /ColorSpace /DeviceGray /BitsPerComponent 8 /Filter /FlateDecode");
            writer.Stream(mask_objects[index], dictionary.View(), data.View());
        }
        free(buffer);
    }

    // Ressources communes a toutes les pages.
    String resources;
    resources.Append("/Resources << /Font <<");
    for (std::size_t font = 0; font < STANDARD_FONT_COUNT; ++font) {
        if (font_objects[font] == 0) continue;
        resources.Append(" /F");
        AppendUnsigned(resources, font);
        resources.PushBack(' ');
        AppendReference(resources, font_objects[font]);
    }
    resources.Append(" >>");
    if (!pictures.IsEmpty()) {
        resources.Append(" /XObject <<");
        for (std::size_t index = 0; index < pictures.GetSize(); ++index) {
            resources.Append(" /Im");
            AppendUnsigned(resources, index);
            resources.PushBack(' ');
            AppendReference(resources, image_objects[index]);
        }
        resources.Append(" >>");
    }
    resources.Append(" >>");

    String content;
    for (std::size_t index = 0; index < layout.pages.GetSize(); ++index) {
        const std::uint32_t page_object = first_page + static_cast<std::uint32_t>(index) * 2;
        writer.Begin(page_object);
        out.Append("<< /Type /Page /Parent ");
        AppendReference(out, pages_object);
        out.Append(" /MediaBox [0 0 ");
        AppendCp(out, layout.PageWidth());
        out.PushBack(' ');
        AppendCp(out, layout.PageHeight());
        out.Append("] ");
        out.Append(resources.View());
        out.Append(" /Contents ");
        AppendReference(out, page_object + 1);
        out.Append(" >>");
        writer.End();
        content.Clear();
        PageContent(document, layout, static_cast<std::uint32_t>(index), pictures, content);
        writer.Stream(page_object + 1, StringView{}, content.View());
        if (out.GetLength() > MAX_PDF) {
            out.Clear();
            error.Assign("document trop volumineux pour l'export PDF");
            return false;
        }
    }

    if (outlines) {
        writer.Begin(outline_root);
        out.Append("<< /Type /Outlines /First ");
        AppendReference(out, items[root_first - 1].object);
        out.Append(" /Last ");
        AppendReference(out, items[root_last - 1].object);
        out.Append(" /Count ");
        AppendUnsigned(out, items.GetSize());
        out.Append(" >>");
        writer.End();
        for (std::size_t index = 0; index < items.GetSize(); ++index) {
            const Outline& item = items[index];
            const LaidHeading& heading = layout.headings[index];
            writer.Begin(item.object);
            out.Append("<< /Title ");
            AppendLiteral(out, heading.text.View());
            out.Append(" /Parent ");
            AppendReference(out, item.parent == 0 ? outline_root : items[item.parent - 1].object);
            if (item.previous != 0) {
                out.Append(" /Prev ");
                AppendReference(out, items[item.previous - 1].object);
            }
            if (item.next != 0) {
                out.Append(" /Next ");
                AppendReference(out, items[item.next - 1].object);
            }
            if (item.first != 0) {
                out.Append(" /First ");
                AppendReference(out, items[item.first - 1].object);
                out.Append(" /Last ");
                AppendReference(out, items[item.last - 1].object);
                out.Append(" /Count ");
                AppendInt(out, static_cast<std::int64_t>(item.count));
            }
            out.Append(" /Dest [");
            AppendReference(out, first_page + heading.page * 2);
            out.Append(" /XYZ 0 ");
            AppendCp(out, layout.PageHeight() - heading.y);
            out.Append(" null] >>");
            writer.End();
        }
    }
    writer.Finish(catalog, info);
    return true;
}

} /* namespace aura::doc */
