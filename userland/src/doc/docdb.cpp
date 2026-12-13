#include "doc/docdb.hpp"

#include "doc/codec.hpp"
#include "gfx/inflate.hpp"
#include "kernel/memory.hpp"

namespace aura::doc {

namespace {

    using aura::kernel::lib::Text;

    constexpr std::uint32_t SNAPSHOT_MAGIC = 0x42445156u;  // « VQDB »
    constexpr std::uint32_t SNAPSHOT_VERSION = 1;
    constexpr const char* FORMAT_NAME = "apps-lib.docdb";
    constexpr int SCHEMA_VERSION = 2;

    enum : std::uint8_t { TYPE_NULL = 0, TYPE_INT = 1, TYPE_REAL = 2, TYPE_TEXT = 3, TYPE_BLOB = 4 };
    enum : std::uint8_t { FLAG_KEY = 1, FLAG_INDEX = 2 };
    enum : std::int64_t { KIND_BOOL = 0, KIND_INT = 1, KIND_REAL = 2, KIND_RGBA = 3, KIND_TEXT = 4 };

    // ========================================================================
    // ECRITURE
    // ========================================================================

    class Bytes {
    public:
        explicit Bytes(String& out) : m_out(out) {}
        void U8(std::uint8_t value) { m_out.PushBack(static_cast<char>(value)); }
        void U32(std::uint32_t value) {
            for (int shift = 0; shift < 32; shift += 8) U8(static_cast<std::uint8_t>(value >> shift));
        }
        void U64(std::uint64_t value) {
            for (int shift = 0; shift < 64; shift += 8) U8(static_cast<std::uint8_t>(value >> shift));
        }
        void VarUint(std::uint64_t value) {
            while (value >= 0x80) {
                U8(static_cast<std::uint8_t>(value | 0x80u));
                value >>= 7;
            }
            U8(static_cast<std::uint8_t>(value));
        }
        void VarInt(std::int64_t value) {
            VarUint((static_cast<std::uint64_t>(value) << 1) ^ static_cast<std::uint64_t>(value >> 63));
        }
        void Str(StringView text) {
            VarUint(text.Size());
            m_out.Append(text);
        }
        // Valeurs typees d'une ligne.
        void Null() { U8(TYPE_NULL); }
        void Int(std::int64_t value) {
            U8(TYPE_INT);
            VarInt(value);
        }
        void Real(std::uint64_t bits) {
            U8(TYPE_REAL);
            U64(bits);
        }
        void TextValue(StringView text) {
            U8(TYPE_TEXT);
            Str(text);
        }
        void Blob(StringView data) {
            U8(TYPE_BLOB);
            Str(data);
        }

    private:
        String& m_out;
    };

    struct ColumnSpec {
        const char* name;
        std::uint8_t type;
        std::uint8_t flags;
    };

    constexpr ColumnSpec ASSETS[] = {{"id", TYPE_INT, FLAG_KEY}, {"path", TYPE_TEXT, 0}, {"kind", TYPE_TEXT, 0},
                                     {"mime", TYPE_TEXT, 0},     {"width", TYPE_INT, 0},  {"height", TYPE_INT, 0},
                                     {"data", TYPE_BLOB, 0}};
    constexpr ColumnSpec MEMBERSHIPS[] = {{"id", TYPE_INT, FLAG_KEY},     {"node", TYPE_INT, FLAG_INDEX},
                                          {"grp", TYPE_INT, FLAG_INDEX},  {"position", TYPE_INT, 0},
                                          {"member_position", TYPE_INT, 0}, {"automatic", TYPE_INT, 0}};
    constexpr ColumnSpec META[] = {{"key", TYPE_TEXT, FLAG_KEY}, {"value", TYPE_TEXT, 0}};
    constexpr ColumnSpec NODES[] = {{"id", TYPE_INT, FLAG_KEY}, {"type", TYPE_TEXT, 0}, {"parent", TYPE_INT, FLAG_INDEX},
                                    {"position", TYPE_INT, 0}, {"generated", TYPE_INT, 0}};
    constexpr ColumnSpec PACKAGES[] = {{"id", TYPE_INT, FLAG_KEY}, {"name", TYPE_TEXT, 0}, {"path", TYPE_TEXT, 0},
                                       {"mode", TYPE_INT, 0}};
    constexpr ColumnSpec PROPERTIES[] = {{"id", TYPE_INT, FLAG_KEY}, {"node", TYPE_INT, FLAG_INDEX}, {"name", TYPE_TEXT, 0},
                                         {"kind", TYPE_INT, 0},      {"ival", TYPE_INT, 0},          {"rval", TYPE_REAL, 0},
                                         {"tval", TYPE_TEXT, 0}};
    constexpr ColumnSpec RESOURCES[] = {{"id", TYPE_INT, FLAG_KEY}, {"kind", TYPE_TEXT, 0}, {"width", TYPE_INT, 0},
                                        {"height", TYPE_INT, 0},    {"data", TYPE_BLOB, 0}};

    void AppendDecimal(String& out, std::uint64_t value) {
        char digits[24];
        std::size_t count = 0;
        do {
            digits[count++] = static_cast<char>('0' + value % 10);
            value /= 10;
        } while (value != 0);
        while (count > 0) out.PushBack(digits[--count]);
    }

    [[nodiscard]] const char* FamilyName(FontFamily family) {
        switch (family) {
        case FontFamily::Serif: return "Times";
        case FontFamily::Mono: return "Courier";
        default: return "Helvetica";
        }
    }

    class Emitter {
    public:
        Emitter() : m_node_bytes(m_nodes), m_property_bytes(m_properties) {}

        std::int64_t Node(const char* type, std::int64_t parent, std::int64_t position) {
            const std::int64_t id = m_next_id++;
            m_node_bytes.Int(id);
            m_node_bytes.TextValue(StringView{type});
            m_node_bytes.Int(parent);
            m_node_bytes.Int(position);
            m_node_bytes.Int(0);
            ++m_node_count;
            return id;
        }

        void Bool(std::int64_t node, const char* name, bool value) {
            Begin(node, name, KIND_BOOL);
            m_property_bytes.Int(value ? 1 : 0);
            m_property_bytes.Null();
            m_property_bytes.Null();
        }
        void Int(std::int64_t node, const char* name, std::int64_t value) {
            Begin(node, name, KIND_INT);
            m_property_bytes.Int(value);
            m_property_bytes.Null();
            m_property_bytes.Null();
        }
        void Length(std::int64_t node, const char* name, Cp value) {
            Begin(node, name, KIND_REAL);
            m_property_bytes.Null();
            m_property_bytes.Real(EncodeReal(value, POINT));
            m_property_bytes.Null();
        }
        void Color(std::int64_t node, const char* name, std::uint32_t rgba) {
            Begin(node, name, KIND_RGBA);
            m_property_bytes.Int(static_cast<std::int64_t>(rgba));
            m_property_bytes.Null();
            m_property_bytes.Null();
        }
        void TextProperty(std::int64_t node, const char* name, StringView value) {
            Begin(node, name, KIND_TEXT);
            m_property_bytes.Null();
            m_property_bytes.Null();
            m_property_bytes.TextValue(value);
        }

        String m_nodes{};
        String m_properties{};
        std::uint64_t m_node_count = 0;
        std::uint64_t m_property_count = 0;
        std::int64_t m_next_id = 1;

    private:
        void Begin(std::int64_t node, const char* name, std::int64_t kind) {
            m_property_bytes.Int(static_cast<std::int64_t>(++m_property_count));
            m_property_bytes.Int(node);
            m_property_bytes.TextValue(StringView{name});
            m_property_bytes.Int(kind);
        }

        Bytes m_node_bytes;
        Bytes m_property_bytes;
    };

    void EmitRunStyle(Emitter& out, std::int64_t node, const CharStyle& style) {
        if ((style.flags & style::BOLD) != 0) out.Bool(node, "Bold", true);
        if ((style.flags & style::ITALIC) != 0) out.Bool(node, "Italic", true);
        if ((style.flags & style::UNDERLINE) != 0) out.Bool(node, "Underline", true);
        if ((style.flags & style::STRIKE) != 0) out.Bool(node, "Strike", true);
        if (style.size > 0) out.Length(node, "FontSize", style.size);
        if (style.font != FontFamily::Default) out.TextProperty(node, "FontFamily", StringView{FamilyName(style.font)});
        if (style.color != 0) out.Color(node, "TextColor", style.color);
        if (style.highlight != 0) out.Color(node, "BackgroundColor", style.highlight);
    }

    void EmitParagraph(const Document& document, Emitter& out, const Paragraph& paragraph, std::int64_t parent,
                       std::int64_t position) {
        const std::int64_t node = out.Node("Paragraph", parent, position);
        const ParagraphLook look = LookOf(paragraph.kind);
        switch (paragraph.kind) {
        case ParagraphKind::Title: out.TextProperty(node, "Name", StringView{"aura:title"}); break;
        case ParagraphKind::Quote: out.TextProperty(node, "Name", StringView{"aura:quote"}); break;
        case ParagraphKind::Code: out.TextProperty(node, "Name", StringView{"aura:code"}); break;
        default: break;
        }
        if (OutlineLevel(paragraph.kind) != 0) out.Int(node, "OutlineLevel", OutlineLevel(paragraph.kind));
        if (paragraph.kind != ParagraphKind::Normal) {
            // Apparence explicite : Scribe l'affiche telle quelle.
            if (look.size != 11 * POINT) out.Length(node, "FontSize", look.size);
            if ((look.flags & style::BOLD) != 0) out.Bool(node, "Bold", true);
            if ((look.flags & style::ITALIC) != 0) out.Bool(node, "Italic", true);
            if (look.font != FontFamily::Sans) out.TextProperty(node, "FontFamily", StringView{FamilyName(look.font)});
            if (look.color != 0x000000FFu) out.Color(node, "TextColor", look.color);
            if (look.background != 0) out.Color(node, "BackgroundColor", look.background);
            if (look.indent != 0) out.Length(node, "IndentLeft", look.indent);
            if (look.space_before != 0) out.Length(node, "SpaceBefore", look.space_before);
            if (look.space_after != 6 * POINT) out.Length(node, "SpaceAfter", look.space_after);
            if (paragraph.kind == ParagraphKind::Code) out.Bool(node, "PreserveSpaces", true);
        }
        if (paragraph.align != Align::Left) out.Int(node, "HorizontalAlign", static_cast<std::int64_t>(paragraph.align));
        if (paragraph.list == ListKind::Bullet) out.Int(node, "ListStyle", 1);
        if (paragraph.list == ListKind::Numbered) out.Int(node, "ListStyle", 5);
        // Un noeud Text par suite de caracteres de meme style.
        std::int64_t child = 0;
        std::size_t start = 0;
        while (start < paragraph.Size()) {
            const std::uint8_t index = paragraph.StyleAt(start);
            std::size_t end = start;
            while (end < paragraph.Size() && paragraph.StyleAt(end) == index) ++end;
            while (end < paragraph.Size() && IsContinuation(paragraph.text[end])) ++end;
            const std::int64_t text = out.Node("Text", node, child++);
            out.TextProperty(text, "Text", paragraph.text.View().Sub(start, end - start));
            EmitRunStyle(out, text, document.Style(index));
            start = end;
        }
    }

    void EmitBlock(const Document& document, Emitter& out, const Block& block, std::int64_t body, std::int64_t position) {
        switch (block.kind) {
        case BlockKind::Paragraph: EmitParagraph(document, out, block.paragraph, body, position); break;
        case BlockKind::Table: {
            const Table& table = block.table;
            if (table.columns == 0 || table.cells.GetSize() < table.CellCount()) break;
            const std::int64_t node = out.Node("Table", body, position);
            for (std::uint16_t row = 0; row < table.rows; ++row) {
                const std::int64_t row_node = out.Node("TableRow", node, row);
                const bool header = table.header && row == 0;
                if (header) out.Bool(row_node, "RepeatHeader", true);
                for (std::uint16_t column = 0; column < table.columns; ++column) {
                    const std::int64_t cell = out.Node("TableCell", row_node, column);
                    out.Length(cell, "BorderWidth", 75);
                    out.Color(cell, "BorderColor", 0x7F7F7FFFu);
                    out.Length(cell, "PaddingLeft", 4 * POINT);
                    out.Length(cell, "PaddingRight", 4 * POINT);
                    out.Length(cell, "PaddingTop", 3 * POINT);
                    out.Length(cell, "PaddingBottom", 3 * POINT);
                    if (header) {
                        out.Color(cell, "BackgroundColor", 0xD9E2F3FFu);
                        out.Bool(cell, "Bold", true);
                    }
                    EmitParagraph(document, out, table.cells[static_cast<std::size_t>(row) * table.columns + column], cell, 0);
                }
            }
            break;
        }
        case BlockKind::Image: {
            const std::int64_t node = out.Node("Image", body, position);
            const Picture* picture = document.FindPicture(block.picture);
            if (picture != nullptr) out.Int(node, "Resource", block.picture);
            Cp width = block.width;
            Cp height = block.height;
            if (picture != nullptr && width <= 0 && height <= 0) {
                width = static_cast<Cp>(picture->Width()) * 75;
                height = static_cast<Cp>(picture->Height()) * 75;
            }
            if (width > 0) out.Length(node, "Width", width);
            if (height > 0) out.Length(node, "Height", height);
            out.Int(node, "HorizontalAlign", static_cast<std::int64_t>(block.align));
            break;
        }
        case BlockKind::PageBreak: (void)out.Node("PageBreak", body, position); break;
        case BlockKind::Contents: {
            const std::int64_t node = out.Node("TableOfContents", body, position);
            out.Int(node, "TocDepth", block.depth < 1 ? 1 : (block.depth > 9 ? 9 : block.depth));
            break;
        }
        }
    }

    void EncodeTable(String& out, const char* name, const ColumnSpec* columns, std::size_t count, std::uint64_t rows,
                     StringView data) {
        Bytes bytes(out);
        bytes.Str(StringView{name});
        bytes.VarUint(count);
        for (std::size_t index = 0; index < count; ++index) {
            bytes.Str(StringView{columns[index].name});
            bytes.U8(columns[index].type);
            bytes.U8(columns[index].flags);
        }
        bytes.VarUint(rows);
        out.Append(data);
    }

    // ========================================================================
    // LECTURE
    // ========================================================================

    struct Value {
        std::uint8_t type = TYPE_NULL;
        std::int64_t integer = 0;
        std::uint64_t bits = 0;
        std::uint32_t offset = 0;
        std::uint32_t length = 0;
    };

    struct TableIn {
        StringView name{};
        std::size_t columns = 0;
        StringView column_names[32]{};
        std::size_t rows = 0;
        std::size_t first = 0;  ///< premiere valeur dans `values`

        [[nodiscard]] int Column(const char* wanted) const {
            for (std::size_t index = 0; index < columns; ++index) {
                if (column_names[index] == StringView{wanted}) return static_cast<int>(index);
            }
            return -1;
        }
    };

    class Reader {
    public:
        Reader(const std::uint8_t* data, std::size_t size) : m_data(data), m_size(size) {}
        [[nodiscard]] bool Ok() const { return m_ok; }
        [[nodiscard]] std::size_t Remaining() const { return m_size - m_offset; }
        [[nodiscard]] std::size_t Offset() const { return m_offset; }

        std::uint8_t U8() {
            if (m_offset >= m_size) {
                m_ok = false;
                return 0;
            }
            return m_data[m_offset++];
        }
        std::uint32_t U32() {
            std::uint32_t value = 0;
            for (int shift = 0; shift < 32; shift += 8) value |= static_cast<std::uint32_t>(U8()) << shift;
            return value;
        }
        std::uint64_t U64() {
            std::uint64_t value = 0;
            for (int shift = 0; shift < 64; shift += 8) value |= static_cast<std::uint64_t>(U8()) << shift;
            return value;
        }
        std::uint64_t VarUint() {
            std::uint64_t value = 0;
            for (int shift = 0; shift < 64; shift += 7) {
                const std::uint8_t byte = U8();
                value |= static_cast<std::uint64_t>(byte & 0x7Fu) << shift;
                if ((byte & 0x80u) == 0) return value;
            }
            m_ok = false;
            return 0;
        }
        std::int64_t VarInt() {
            const std::uint64_t raw = VarUint();
            return static_cast<std::int64_t>(raw >> 1) ^ -static_cast<std::int64_t>(raw & 1u);
        }
        /// Chaine : decalage et longueur dans les octets source.
        bool Span(std::uint32_t& offset, std::uint32_t& length) {
            const std::uint64_t size = VarUint();
            if (!m_ok || size > Remaining()) {
                m_ok = false;
                return false;
            }
            offset = static_cast<std::uint32_t>(m_offset);
            length = static_cast<std::uint32_t>(size);
            m_offset += static_cast<std::size_t>(size);
            return true;
        }
        StringView Str() {
            std::uint32_t offset = 0;
            std::uint32_t length = 0;
            if (!Span(offset, length)) return StringView{};
            return StringView{reinterpret_cast<const char*>(m_data + offset), length};
        }

    private:
        const std::uint8_t* m_data;
        std::size_t m_size;
        std::size_t m_offset = 0;
        bool m_ok = true;
    };

    enum class NodeType : std::uint8_t {
        Document, Groups, Group, Section, Header, Footer, Body, Page, Paragraph, TextRun, Table, TableRow, TableCell,
        Image, PageBreak, TableOfContents, Shape, Drawing, Unknown,
    };

    [[nodiscard]] NodeType ParseType(StringView name) {
        constexpr const char* NAMES[] = {"Document", "Groups",   "Group",     "Section",  "Header",   "Footer",
                                         "Body",     "Page",     "Paragraph", "Text",     "Table",    "TableRow",
                                         "TableCell", "Image",   "PageBreak", "TableOfContents", "Shape", "Drawing"};
        for (std::size_t index = 0; index < sizeof(NAMES) / sizeof(NAMES[0]); ++index) {
            if (name == StringView{NAMES[index]}) return static_cast<NodeType>(index);
        }
        return NodeType::Unknown;
    }

    struct NodeIn {
        std::int64_t id = 0;
        std::int64_t parent = 0;
        std::int64_t position = 0;
        NodeType type = NodeType::Unknown;
    };

    struct PropertyIn {
        std::int64_t node = 0;
        StringView name{};
        std::int64_t kind = 0;
        std::int64_t integer = 0;
        std::uint64_t real = 0;
        StringView text{};
    };

    /// Tri par tas, sans recursion ni allocation.
    template <typename T, typename Less>
    void HeapSort(T* items, std::size_t count, Less less) {
        const auto sift = [&](std::size_t root, std::size_t end) {
            while (true) {
                std::size_t child = root * 2 + 1;
                if (child >= end) return;
                if (child + 1 < end && less(items[child], items[child + 1])) ++child;
                if (!less(items[root], items[child])) return;
                T swap = items[root];
                items[root] = items[child];
                items[child] = swap;
                root = child;
            }
        };
        if (count < 2) return;
        for (std::size_t start = count / 2; start > 0; --start) sift(start - 1, count);
        for (std::size_t end = count - 1; end > 0; --end) {
            T swap = items[0];
            items[0] = items[end];
            items[end] = swap;
            sift(0, end);
        }
    }

    [[nodiscard]] FontFamily ParseFamily(StringView name) {
        const auto contains = [&](const char* needle) {
            const StringView wanted{needle};
            for (std::size_t index = 0; index + wanted.Size() <= name.Size(); ++index) {
                bool match = true;
                for (std::size_t at = 0; at < wanted.Size() && match; ++at) {
                    char character = name[index + at];
                    if (character >= 'A' && character <= 'Z') character = static_cast<char>(character - 'A' + 'a');
                    match = character == wanted[at];
                }
                if (match) return true;
            }
            return false;
        };
        if (contains("courier") || contains("mono") || contains("code") || contains("consolas")) return FontFamily::Mono;
        if (!contains("sans") && (contains("times") || contains("serif") || contains("roman") || contains("georgia") ||
                                  contains("garamond") || contains("cambria"))) {
            return FontFamily::Serif;
        }
        return FontFamily::Sans;
    }

    class Loader {
    public:
        explicit Loader(Document& document) : m_document(document) {}

        Vector<NodeIn> nodes{};        ///< tries par identifiant
        Vector<NodeIn> children{};     ///< tries par (parent, position)
        Vector<PropertyIn> properties{};  ///< tries par noeud

        [[nodiscard]] const NodeIn* Find(std::int64_t id) const {
            std::size_t low = 0;
            std::size_t high = nodes.GetSize();
            while (low < high) {
                const std::size_t middle = (low + high) / 2;
                if (nodes[middle].id < id) {
                    low = middle + 1;
                } else {
                    high = middle;
                }
            }
            return low < nodes.GetSize() && nodes[low].id == id ? &nodes[low] : nullptr;
        }

        /// Enfants de `parent` : [first, first + count) dans `children`.
        void Children(std::int64_t parent, std::size_t& first, std::size_t& count) const {
            std::size_t low = 0;
            std::size_t high = children.GetSize();
            while (low < high) {
                const std::size_t middle = (low + high) / 2;
                if (children[middle].parent < parent) {
                    low = middle + 1;
                } else {
                    high = middle;
                }
            }
            first = low;
            count = 0;
            while (low + count < children.GetSize() && children[low + count].parent == parent) ++count;
        }

        [[nodiscard]] const PropertyIn* Property(std::int64_t node, const char* name) const {
            std::size_t low = 0;
            std::size_t high = properties.GetSize();
            while (low < high) {
                const std::size_t middle = (low + high) / 2;
                if (properties[middle].node < node) {
                    low = middle + 1;
                } else {
                    high = middle;
                }
            }
            const StringView wanted{name};
            for (std::size_t index = low; index < properties.GetSize() && properties[index].node == node; ++index) {
                if (properties[index].name == wanted) return &properties[index];
            }
            return nullptr;
        }

        bool Flag(std::int64_t node, const char* name, bool& value) const {
            const PropertyIn* property = Property(node, name);
            if (property == nullptr || (property->kind != KIND_BOOL && property->kind != KIND_INT)) return false;
            value = property->integer != 0;
            return true;
        }
        bool Integer(std::int64_t node, const char* name, std::int64_t& value) const {
            const PropertyIn* property = Property(node, name);
            if (property == nullptr || (property->kind != KIND_INT && property->kind != KIND_BOOL)) return false;
            value = property->integer;
            return true;
        }
        bool Length(std::int64_t node, const char* name, Cp& value) const {
            const PropertyIn* property = Property(node, name);
            if (property == nullptr || property->kind != KIND_REAL) return false;
            const std::int64_t decoded = DecodeReal(property->real, POINT);
            value = static_cast<Cp>(decoded > 100000000 ? 100000000 : (decoded < -100000000 ? -100000000 : decoded));
            return true;
        }
        bool Color(std::int64_t node, const char* name, std::uint32_t& value) const {
            const PropertyIn* property = Property(node, name);
            if (property == nullptr || property->kind != KIND_RGBA) return false;
            value = static_cast<std::uint32_t>(property->integer);
            return true;
        }
        bool TextProperty(std::int64_t node, const char* name, StringView& value) const {
            const PropertyIn* property = Property(node, name);
            if (property == nullptr || property->kind != KIND_TEXT) return false;
            value = property->text;
            return true;
        }

        /// Style de caractere porte par un noeud (paragraphe ou texte).
        void ReadStyle(std::int64_t node, CharStyle& style) const {
            bool flag = false;
            const auto set = [&](const char* name, std::uint8_t bit) {
                if (Flag(node, name, flag)) {
                    style.flags = flag ? static_cast<std::uint8_t>(style.flags | bit) : static_cast<std::uint8_t>(style.flags & ~bit);
                }
            };
            set("Bold", style::BOLD);
            set("Italic", style::ITALIC);
            set("Underline", style::UNDERLINE);
            set("Strike", style::STRIKE);
            Cp size = 0;
            if (Length(node, "FontSize", size) && size >= POINT && size <= 1638 * POINT) style.size = size;
            StringView family;
            if (TextProperty(node, "FontFamily", family)) style.font = ParseFamily(family);
            std::uint32_t color = 0;
            if (Color(node, "TextColor", color) && color != 0) style.color = color;
        }

        void AppendText(Paragraph& paragraph, StringView text, std::uint8_t style) {
            for (std::size_t index = 0; index < text.Size() && paragraph.Size() < MAX_PARAGRAPH; ++index) {
                char character = text[index];
                if (character == '\n' || character == '\t') character = ' ';
                if (static_cast<unsigned char>(character) < 0x20 || character == 0x7F) continue;
                paragraph.text.PushBack(character);
                paragraph.styles.PushBack(static_cast<char>(style));
            }
            // Ne jamais couper un caractere UTF-8 a la limite.
            while (paragraph.Size() > 0 && paragraph.Size() >= MAX_PARAGRAPH &&
                   IsContinuation(paragraph.text[paragraph.Size() - 1])) {
                paragraph.text.Truncate(paragraph.Size() - 1);
                paragraph.styles.Truncate(paragraph.Size());
            }
        }

        /// Paragraphe : type, alignement, liste, puis ses segments de texte.
        void ReadParagraph(std::int64_t node, Paragraph& paragraph, const CharStyle& inherited, bool append) {
            if (!append) {
                StringView name;
                if (TextProperty(node, "Name", name)) {
                    if (name == StringView{"aura:title"}) paragraph.kind = ParagraphKind::Title;
                    if (name == StringView{"aura:quote"}) paragraph.kind = ParagraphKind::Quote;
                    if (name == StringView{"aura:code"}) paragraph.kind = ParagraphKind::Code;
                }
                std::int64_t value = 0;
                if (paragraph.kind == ParagraphKind::Normal && Integer(node, "OutlineLevel", value) && value > 0) {
                    paragraph.kind = value == 1 ? ParagraphKind::Heading1
                                                : (value == 2 ? ParagraphKind::Heading2 : ParagraphKind::Heading3);
                }
                if (Integer(node, "HorizontalAlign", value) && value >= 0 && value <= 3) {
                    paragraph.align = static_cast<Align>(value);
                }
                if (Integer(node, "ListStyle", value)) {
                    if (value >= 1 && value <= 4) paragraph.list = ListKind::Bullet;
                    if (value >= 5) paragraph.list = ListKind::Numbered;
                }
            }
            // Apparence du paragraphe : seulement ce qui differe de son type.
            CharStyle base = inherited;
            ReadStyle(node, base);
            const ParagraphLook look = LookOf(paragraph.kind);
            if (base.size == look.size) base.size = 0;
            if (base.font == look.font) base.font = FontFamily::Default;
            if (base.color == look.color) base.color = 0;
            base.flags = static_cast<std::uint8_t>(base.flags & ~look.flags);

            std::size_t first = 0;
            std::size_t count = 0;
            Children(node, first, count);
            for (std::size_t index = 0; index < count; ++index) {
                const NodeIn& child = children[first + index];
                if (child.type != NodeType::TextRun) continue;
                StringView text;
                if (!TextProperty(child.id, "Text", text) || text.Empty()) continue;
                CharStyle style = base;
                ReadStyle(child.id, style);
                std::uint32_t highlight = 0;
                if (Color(child.id, "BackgroundColor", highlight)) style.highlight = highlight;
                if (style.size == look.size) style.size = 0;
                if (style.font == look.font) style.font = FontFamily::Default;
                if (style.color == look.color) style.color = 0;
                style.flags = static_cast<std::uint8_t>(style.flags & ~look.flags);
                AppendText(paragraph, text, m_document.Intern(style));
            }
        }

        void ReadBlock(const NodeIn& node, Vector<Block>& blocks) {
            if (blocks.GetSize() >= MAX_BLOCKS - 1) return;
            switch (node.type) {
            case NodeType::Paragraph: {
                Block block;
                ReadParagraph(node.id, block.paragraph, CharStyle{}, false);
                blocks.PushBack(static_cast<Block&&>(block));
                break;
            }
            case NodeType::Table: ReadTable(node, blocks); break;
            case NodeType::Image: {
                Block block;
                block.kind = BlockKind::Image;
                std::int64_t value = 0;
                if (Integer(node.id, "Resource", value) && value > 0) block.picture = static_cast<std::uint32_t>(value);
                (void)Length(node.id, "Width", block.width);
                (void)Length(node.id, "Height", block.height);
                if (block.width < 0) block.width = 0;
                if (block.height < 0) block.height = 0;
                block.align = Align::Left;
                if (Integer(node.id, "HorizontalAlign", value) && value >= 0 && value <= 3) block.align = static_cast<Align>(value);
                blocks.PushBack(static_cast<Block&&>(block));
                break;
            }
            case NodeType::PageBreak: {
                Block block;
                block.kind = BlockKind::PageBreak;
                blocks.PushBack(static_cast<Block&&>(block));
                break;
            }
            case NodeType::TableOfContents: {
                Block block;
                block.kind = BlockKind::Contents;
                std::int64_t depth = 3;
                if (Integer(node.id, "TocDepth", depth)) block.depth = static_cast<std::uint8_t>(depth < 1 ? 1 : (depth > 9 ? 9 : depth));
                blocks.PushBack(static_cast<Block&&>(block));
                break;
            }
            case NodeType::Shape:
            case NodeType::Drawing: {
                // Le texte des formes est garde, en paragraphes ordinaires.
                std::size_t first = 0;
                std::size_t count = 0;
                Children(node.id, first, count);
                for (std::size_t index = 0; index < count; ++index) {
                    const NodeIn child = children[first + index];
                    if (child.type == NodeType::Paragraph || child.type == NodeType::Shape) ReadBlock(child, blocks);
                }
                break;
            }
            default: break;
            }
        }

        void ReadTable(const NodeIn& node, Vector<Block>& blocks) {
            std::size_t row_first = 0;
            std::size_t row_count = 0;
            Children(node.id, row_first, row_count);
            std::size_t columns = 0;
            std::size_t rows = 0;
            for (std::size_t index = 0; index < row_count; ++index) {
                const NodeIn& row = children[row_first + index];
                if (row.type != NodeType::TableRow) continue;
                std::size_t first = 0;
                std::size_t count = 0;
                Children(row.id, first, count);
                std::size_t cells = 0;
                for (std::size_t cell = 0; cell < count; ++cell) cells += children[first + cell].type == NodeType::TableCell ? 1u : 0u;
                if (cells > columns) columns = cells;
                ++rows;
            }
            if (rows == 0 || columns == 0) return;
            if (rows > MAX_TABLE_ROWS) rows = MAX_TABLE_ROWS;
            if (columns > MAX_TABLE_COLUMNS) columns = MAX_TABLE_COLUMNS;
            Block block;
            block.kind = BlockKind::Table;
            block.table.rows = static_cast<std::uint16_t>(rows);
            block.table.columns = static_cast<std::uint16_t>(columns);
            block.table.header = false;
            block.table.cells.Reserve(rows * columns);
            for (std::size_t cell = 0; cell < rows * columns; ++cell) block.table.cells.PushBack(Paragraph{});
            std::size_t row_index = 0;
            for (std::size_t index = 0; index < row_count && row_index < rows; ++index) {
                const NodeIn row = children[row_first + index];
                if (row.type != NodeType::TableRow) continue;
                bool header = false;
                if (row_index == 0 && Flag(row.id, "RepeatHeader", header) && header) block.table.header = true;
                std::size_t first = 0;
                std::size_t count = 0;
                Children(row.id, first, count);
                std::size_t column = 0;
                for (std::size_t at = 0; at < count && column < columns; ++at) {
                    const NodeIn cell = children[first + at];
                    if (cell.type != NodeType::TableCell) continue;
                    Paragraph& target = block.table.cells[row_index * columns + column];
                    CharStyle inherited;
                    ReadStyle(cell.id, inherited);
                    if (block.table.header && row_index == 0) inherited.flags = static_cast<std::uint8_t>(inherited.flags & ~style::BOLD);
                    std::size_t paragraph_first = 0;
                    std::size_t paragraph_count = 0;
                    Children(cell.id, paragraph_first, paragraph_count);
                    bool started = false;
                    for (std::size_t p = 0; p < paragraph_count; ++p) {
                        const NodeIn paragraph = children[paragraph_first + p];
                        if (paragraph.type != NodeType::Paragraph) continue;
                        if (started && target.Size() > 0) AppendText(target, StringView{" "}, 0);
                        ReadParagraph(paragraph.id, target, inherited, started);
                        started = true;
                    }
                    ++column;
                }
                ++row_index;
            }
            blocks.PushBack(static_cast<Block&&>(block));
        }

        void ReadPage(std::int64_t section) {
            PageSetup& page = m_document.page;
            std::int64_t value = 0;
            if (Integer(section, "PageFormat", value) && value >= 0 && value <= 5) page.format = static_cast<PageFormat>(value);
            if (Integer(section, "Orientation", value)) page.landscape = value == 1;
            Cp length = 0;
            if (Length(section, "PageWidth", length) && length > 0) page.custom_width = length;
            if (Length(section, "PageHeight", length) && length > 0) page.custom_height = length;
            if (page.format == PageFormat::Custom && (page.custom_width <= 0 || page.custom_height <= 0)) page.format = PageFormat::A4;
            if (Length(section, "MarginTop", length) && length >= 0) page.margin_top = length;
            if (Length(section, "MarginBottom", length) && length >= 0) page.margin_bottom = length;
            if (Length(section, "MarginLeft", length) && length >= 0) page.margin_left = length;
            if (Length(section, "MarginRight", length) && length >= 0) page.margin_right = length;
        }

    private:
        Document& m_document;
    };

    [[nodiscard]] bool Fail(Text& error, const char* message) {
        error.Assign(message);
        return false;
    }

} /* namespace */

bool IsDocDb(const std::uint8_t* data, std::size_t size) {
    return size >= 12 && data[0] == 0x56 && data[1] == 0x51 && data[2] == 0x44 && data[3] == 0x42;
}

bool SaveDocDb(const Document& document, String& out, Text& error) {
    out.Clear();
    error.Clear();
    Emitter emitter;
    const std::int64_t root = emitter.Node("Document", 0, 0);
    if (!document.title.IsEmpty()) emitter.TextProperty(root, "Name", document.title.View());
    (void)emitter.Node("Groups", root, 0);
    const std::int64_t section = emitter.Node("Section", root, 1);
    const PageSetup& page = document.page;
    emitter.Int(section, "PageFormat", static_cast<std::int64_t>(page.format));
    emitter.Int(section, "Orientation", page.landscape ? 1 : 0);
    if (page.format == PageFormat::Custom) {
        emitter.Length(section, "PageWidth", page.custom_width);
        emitter.Length(section, "PageHeight", page.custom_height);
    }
    emitter.Length(section, "MarginTop", page.margin_top);
    emitter.Length(section, "MarginBottom", page.margin_bottom);
    emitter.Length(section, "MarginLeft", page.margin_left);
    emitter.Length(section, "MarginRight", page.margin_right);
    const std::int64_t body = emitter.Node("Body", section, 0);
    for (std::size_t index = 0; index < document.blocks.GetSize(); ++index) {
        EmitBlock(document, emitter, document.blocks[index], body, static_cast<std::int64_t>(index));
        if (emitter.m_nodes.GetLength() + emitter.m_properties.GetLength() > MAX_DOCDB) {
            return Fail(error, "document trop volumineux");
        }
    }

    // Ressources : les images referencees, chacune une fois.
    String resources;
    Bytes resource_bytes(resources);
    std::uint64_t resource_count = 0;
    std::uint32_t largest = 0;
    for (const Picture& picture : document.pictures) {
        bool used = false;
        for (const Block& block : document.blocks) used = used || (block.kind == BlockKind::Image && block.picture == picture.Id());
        if (!used) continue;
        if (picture.Id() > largest) largest = picture.Id();
        String data;
        ZlibStore(picture.Rgba(), static_cast<std::size_t>(picture.Width()) * picture.Height() * 4, data);
        resource_bytes.Int(picture.Id());
        resource_bytes.TextValue(StringView{"rgba8"});
        resource_bytes.Int(picture.Width());
        resource_bytes.Int(picture.Height());
        resource_bytes.Blob(data.View());
        ++resource_count;
        if (resources.GetLength() > MAX_DOCDB) return Fail(error, "images trop volumineuses");
    }

    String meta;
    Bytes meta_bytes(meta);
    const auto put = [&](const char* key, StringView value) {
        meta_bytes.TextValue(StringView{key});
        meta_bytes.TextValue(value);
    };
    String number;
    // Ordre des cles indifferent : la table est indexee par sa cle.
    put("format", StringView{FORMAT_NAME});
    number.Clear();
    AppendDecimal(number, SCHEMA_VERSION);
    put("version", number.View());
    number.Clear();
    AppendDecimal(number, static_cast<std::uint64_t>(emitter.m_next_id));
    put("next_id", number.View());
    put("resolution", StringView{"priority"});
    number.Clear();
    AppendDecimal(number, largest + 1u);
    put("next_resource", number.View());
    put("next_asset", StringView{"1"});

    out.Reserve(emitter.m_nodes.GetLength() + emitter.m_properties.GetLength() + resources.GetLength() + 1024);
    Bytes bytes(out);
    bytes.U32(SNAPSHOT_MAGIC);
    bytes.U32(SNAPSHOT_VERSION);
    bytes.VarUint(7);
    // Tables dans l'ordre de leur nom (celui de std::map cote apps-lib).
    EncodeTable(out, "assets", ASSETS, sizeof(ASSETS) / sizeof(ASSETS[0]), 0, StringView{});
    EncodeTable(out, "memberships", MEMBERSHIPS, sizeof(MEMBERSHIPS) / sizeof(MEMBERSHIPS[0]), 0, StringView{});
    EncodeTable(out, "meta", META, sizeof(META) / sizeof(META[0]), 6, meta.View());
    EncodeTable(out, "nodes", NODES, sizeof(NODES) / sizeof(NODES[0]), emitter.m_node_count, emitter.m_nodes.View());
    EncodeTable(out, "packages", PACKAGES, sizeof(PACKAGES) / sizeof(PACKAGES[0]), 0, StringView{});
    EncodeTable(out, "properties", PROPERTIES, sizeof(PROPERTIES) / sizeof(PROPERTIES[0]), emitter.m_property_count,
                emitter.m_properties.View());
    EncodeTable(out, "resources", RESOURCES, sizeof(RESOURCES) / sizeof(RESOURCES[0]), resource_count, resources.View());
    const std::uint32_t crc = gfx::Crc32Ieee(reinterpret_cast<const std::uint8_t*>(out.View().GetData()), out.GetLength());
    bytes.U32(crc);
    return true;
}

bool LoadDocDb(const std::uint8_t* data, std::size_t size, Document& document, Text& error) {
    document.Reset();
    error.Clear();
    if (size < 12 || size > MAX_DOCDB) return Fail(error, "fichier .docdb tronque ou trop gros");
    const std::uint32_t stored = static_cast<std::uint32_t>(data[size - 4]) | (static_cast<std::uint32_t>(data[size - 3]) << 8) |
                                 (static_cast<std::uint32_t>(data[size - 2]) << 16) |
                                 (static_cast<std::uint32_t>(data[size - 1]) << 24);
    if (gfx::Crc32Ieee(data, size - 4) != stored) return Fail(error, "CRC invalide (fichier corrompu)");
    Reader reader(data, size - 4);
    if (reader.U32() != SNAPSHOT_MAGIC || reader.U32() != SNAPSHOT_VERSION) {
        return Fail(error, "ce fichier n'est pas une base foundation.sql");
    }

    // --- Instantane : toutes les valeurs, table par table ---
    const std::uint64_t table_count = reader.VarUint();
    if (!reader.Ok() || table_count > 64) return Fail(error, "instantane illisible");
    Vector<TableIn> tables;
    Vector<Value> values;
    for (std::uint64_t table = 0; table < table_count && reader.Ok(); ++table) {
        TableIn in;
        in.name = reader.Str();
        const std::uint64_t columns = reader.VarUint();
        if (!reader.Ok() || columns > 32 || columns == 0) return Fail(error, "schema de table invalide");
        in.columns = static_cast<std::size_t>(columns);
        for (std::size_t column = 0; column < in.columns; ++column) {
            in.column_names[column] = reader.Str();
            (void)reader.U8();
            (void)reader.U8();
        }
        const std::uint64_t rows = reader.VarUint();
        // Chaque valeur occupe au moins un octet : borne avant d'allouer.
        if (!reader.Ok() || rows > reader.Remaining() || rows * in.columns > reader.Remaining()) {
            return Fail(error, "nombre de lignes incoherent");
        }
        in.rows = static_cast<std::size_t>(rows);
        in.first = values.GetSize();
        values.Reserve(values.GetSize() + in.rows * in.columns);
        for (std::size_t cell = 0; cell < in.rows * in.columns && reader.Ok(); ++cell) {
            Value value;
            value.type = reader.U8();
            switch (value.type) {
            case TYPE_NULL: break;
            case TYPE_INT: value.integer = reader.VarInt(); break;
            case TYPE_REAL: value.bits = reader.U64(); break;
            case TYPE_TEXT:
            case TYPE_BLOB: (void)reader.Span(value.offset, value.length); break;
            default: return Fail(error, "valeur de type inconnu");
            }
            values.PushBack(value);
        }
        tables.PushBack(in);
    }
    if (!reader.Ok()) return Fail(error, "instantane tronque");

    const auto table_named = [&](const char* name) -> const TableIn* {
        for (const TableIn& table : tables) {
            if (table.name == StringView{name}) return &table;
        }
        return nullptr;
    };
    const auto text_of = [&](const Value& value) {
        if (value.type != TYPE_TEXT && value.type != TYPE_BLOB) return StringView{};
        return StringView{reinterpret_cast<const char*>(data + value.offset), value.length};
    };
    const auto at = [&](const TableIn& table, std::size_t row, int column) -> const Value& {
        static constexpr Value NONE{};
        if (column < 0) return NONE;
        return values[table.first + row * table.columns + static_cast<std::size_t>(column)];
    };

    // --- Meta ---
    const TableIn* meta = table_named("meta");
    if (meta == nullptr) return Fail(error, "table meta absente");
    bool format_ok = false;
    std::int64_t version = -1;
    for (std::size_t row = 0; row < meta->rows; ++row) {
        const StringView key = text_of(at(*meta, row, meta->Column("key")));
        const StringView value = text_of(at(*meta, row, meta->Column("value")));
        if (key == StringView{"format"}) format_ok = value == StringView{FORMAT_NAME};
        if (key == StringView{"version"}) {
            version = 0;
            for (std::size_t index = 0; index < value.Size() && version < 1000; ++index) {
                if (value[index] < '0' || value[index] > '9') {
                    version = -1;
                    break;
                }
                version = version * 10 + (value[index] - '0');
            }
        }
    }
    if (!format_ok) return Fail(error, "ce fichier n'est pas un document .docdb");
    if (version < 0 || version > SCHEMA_VERSION) return Fail(error, "version du format .docdb non prise en charge");

    // --- Noeuds et proprietes ---
    const TableIn* nodes = table_named("nodes");
    const TableIn* properties = table_named("properties");
    if (nodes == nullptr || properties == nullptr) return Fail(error, "tables nodes/properties absentes");
    Loader loader(document);
    loader.nodes.Reserve(nodes->rows);
    for (std::size_t row = 0; row < nodes->rows; ++row) {
        NodeIn node;
        node.id = at(*nodes, row, nodes->Column("id")).integer;
        node.parent = at(*nodes, row, nodes->Column("parent")).integer;
        node.position = at(*nodes, row, nodes->Column("position")).integer;
        node.type = ParseType(text_of(at(*nodes, row, nodes->Column("type"))));
        loader.nodes.PushBack(node);
        loader.children.PushBack(node);
    }
    HeapSort(loader.nodes.GetData(), loader.nodes.GetSize(), [](const NodeIn& a, const NodeIn& b) { return a.id < b.id; });
    HeapSort(loader.children.GetData(), loader.children.GetSize(), [](const NodeIn& a, const NodeIn& b) {
        if (a.parent != b.parent) return a.parent < b.parent;
        if (a.position != b.position) return a.position < b.position;
        return a.id < b.id;
    });
    loader.properties.Reserve(properties->rows);
    const int column_node = properties->Column("node");
    const int column_name = properties->Column("name");
    const int column_kind = properties->Column("kind");
    const int column_ival = properties->Column("ival");
    const int column_rval = properties->Column("rval");
    const int column_tval = properties->Column("tval");
    for (std::size_t row = 0; row < properties->rows; ++row) {
        PropertyIn property;
        property.node = at(*properties, row, column_node).integer;
        property.name = text_of(at(*properties, row, column_name));
        property.kind = at(*properties, row, column_kind).integer;
        property.integer = at(*properties, row, column_ival).integer;
        property.real = at(*properties, row, column_rval).bits;
        property.text = text_of(at(*properties, row, column_tval));
        loader.properties.PushBack(property);
    }
    HeapSort(loader.properties.GetData(), loader.properties.GetSize(),
             [](const PropertyIn& a, const PropertyIn& b) { return a.node < b.node; });

    // --- Images ---
    if (const TableIn* resources = table_named("resources")) {
        for (std::size_t row = 0; row < resources->rows && document.pictures.GetSize() < MAX_PICTURES; ++row) {
            const std::int64_t id = at(*resources, row, resources->Column("id")).integer;
            const std::int64_t width = at(*resources, row, resources->Column("width")).integer;
            const std::int64_t height = at(*resources, row, resources->Column("height")).integer;
            if (text_of(at(*resources, row, resources->Column("kind"))) != StringView{"rgba8"}) continue;
            if (id <= 0 || id > 0x7FFFFFFF || width <= 0 || height <= 0 || width > MAX_PICTURE_SIDE ||
                height > MAX_PICTURE_SIDE || width * height > MAX_PICTURE_PIXELS) {
                continue;  // image refusee : le bloc s'affichera vide
            }
            const StringView blob = text_of(at(*resources, row, resources->Column("data")));
            const auto bytes = static_cast<std::size_t>(width * height * 4);
            auto* pixels = static_cast<std::uint8_t*>(malloc(bytes));
            if (pixels == nullptr) continue;
            std::size_t written = 0;
            if (!ZlibInflate(reinterpret_cast<const std::uint8_t*>(blob.GetData()), blob.Size(), pixels, bytes, written) ||
                written != bytes) {
                free(pixels);
                continue;
            }
            (void)document.AddPicture(static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), pixels,
                                      static_cast<std::uint32_t>(id));
        }
    }

    // --- Arbre ---
    const NodeIn* root = nullptr;
    for (const NodeIn& node : loader.nodes) {
        if (node.type == NodeType::Document) {
            root = &node;
            break;
        }
    }
    if (root == nullptr) return Fail(error, "racine Document absente");
    StringView title;
    if (loader.TextProperty(root->id, "Name", title)) document.title = String{title.Sub(0, title.Size() < 256 ? title.Size() : 256)};
    document.blocks.Clear();
    std::size_t section_first = 0;
    std::size_t section_count = 0;
    loader.Children(root->id, section_first, section_count);
    bool first_section = true;
    for (std::size_t index = 0; index < section_count; ++index) {
        const NodeIn section = loader.children[section_first + index];
        if (section.type != NodeType::Section) continue;
        if (first_section) {
            loader.ReadPage(section.id);
        } else if (!document.blocks.IsEmpty()) {
            Block page_break;
            page_break.kind = BlockKind::PageBreak;
            document.blocks.PushBack(static_cast<Block&&>(page_break));
        }
        first_section = false;
        std::size_t body_first = 0;
        std::size_t body_count = 0;
        loader.Children(section.id, body_first, body_count);
        for (std::size_t body = 0; body < body_count; ++body) {
            const NodeIn body_node = loader.children[body_first + body];
            if (body_node.type != NodeType::Body) continue;
            std::size_t block_first = 0;
            std::size_t block_count = 0;
            loader.Children(body_node.id, block_first, block_count);
            for (std::size_t block = 0; block < block_count; ++block) {
                loader.ReadBlock(loader.children[block_first + block], document.blocks);
            }
        }
    }
    if (document.blocks.IsEmpty() || document.blocks[document.blocks.GetSize() - 1].kind != BlockKind::Paragraph) {
        document.blocks.PushBack(Block{});
    }
    return true;
}

} /* namespace aura::doc */
