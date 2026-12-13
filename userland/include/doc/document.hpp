#pragma once

/**
 * @file document.hpp
 * @brief Document de texte mis en forme : paragraphes stylises, tableaux,
 *        images, table des matieres, sauts de page, format de page.
 *
 * ## Modele
 * Un document est une suite de blocs (`Block`) : paragraphe, tableau, image,
 * saut de page ou table des matieres. Un paragraphe porte son texte UTF-8 et,
 * octet pour octet, l'indice de son style de caractere (`CharStyle`) dans la
 * table du document : la mise en forme suit le texte sans structure de
 * « segments » a fusionner ou couper. Un tableau est une grille de cellules,
 * chacune un paragraphe.
 *
 * ## Unites
 * Toutes les longueurs sont en centiemes de point (`Cp`, 1 pt = 1/72 pouce),
 * en entiers : le noyau x86_64 est compile sans virgule flottante.
 *
 * ## Positions
 * `Position` designe un octet d'un paragraphe : bloc, cellule (0 hors
 * tableau), decalage. Sur un bloc sans texte (image, saut, table des
 * matieres), le decalage vaut 0 et la position designe l'objet entier.
 *
 * ## Bornes
 * Toutes les tailles sont plafonnees (`MAX_*`) : un `lib::String` ou un
 * `lib::Vector` qui manque de memoire arrete le noyau.
 */

#include <cstddef>
#include <cstdint>

#include "lib/string.hpp"
#include "lib/text.hpp"
#include "lib/vector.hpp"

namespace aura::doc {

    using aura::kernel::lib::String;
    using aura::kernel::lib::StringView;
    using aura::kernel::lib::Vector;

    /// Centiemes de point.
    using Cp = std::int32_t;
    inline constexpr Cp POINT = 100;

    inline constexpr std::size_t MAX_BLOCKS = 8192;
    inline constexpr std::size_t MAX_PARAGRAPH = 32 * 1024;
    inline constexpr std::size_t MAX_TEXT = 2 * 1024 * 1024;
    inline constexpr std::size_t MAX_STYLES = 255;
    inline constexpr std::uint16_t MAX_TABLE_ROWS = 200;
    inline constexpr std::uint16_t MAX_TABLE_COLUMNS = 16;
    inline constexpr std::size_t MAX_PICTURES = 64;
    inline constexpr std::uint32_t MAX_PICTURE_SIDE = 2048;
    inline constexpr std::uint32_t MAX_PICTURE_PIXELS = 1024u * 1024u;

    // ------------------------------------------------------------------
    // Page
    // ------------------------------------------------------------------

    /// Meme numerotation que `doc::PageFormat` d'apps-lib (fichiers .docdb).
    enum class PageFormat : std::uint8_t { A4, A3, A5, Letter, Legal, Custom };
    inline constexpr std::size_t PAGE_FORMAT_COUNT = 6;

    struct PageSetup {
        PageFormat format = PageFormat::A4;
        bool landscape = false;
        Cp custom_width = 0;   ///< format Custom seulement
        Cp custom_height = 0;
        Cp margin_top = 72 * POINT;
        Cp margin_bottom = 72 * POINT;
        Cp margin_left = 72 * POINT;
        Cp margin_right = 72 * POINT;
    };

    [[nodiscard]] const char* PageFormatName(PageFormat format);
    /// Dimensions en portrait du format (A4 : 595,28 x 841,89 pt).
    void StandardPageSize(PageFormat format, Cp& width, Cp& height);
    /// Largeur et hauteur effectives (orientation comprise), bornees.
    [[nodiscard]] Cp PageWidth(const PageSetup& setup);
    [[nodiscard]] Cp PageHeight(const PageSetup& setup);

    // ------------------------------------------------------------------
    // Styles
    // ------------------------------------------------------------------

    enum class FontFamily : std::uint8_t { Default, Sans, Serif, Mono };

    namespace style {
        inline constexpr std::uint8_t BOLD = 1;
        inline constexpr std::uint8_t ITALIC = 2;
        inline constexpr std::uint8_t UNDERLINE = 4;
        inline constexpr std::uint8_t STRIKE = 8;
    } /* namespace style */

    /// Style de caractere. Les valeurs nulles reprennent celles du paragraphe.
    struct CharStyle {
        std::uint8_t flags = 0;
        FontFamily font = FontFamily::Default;
        Cp size = 0;                 ///< 0 : taille du paragraphe
        std::uint32_t color = 0;     ///< RGBA (0xRRGGBBAA) ; 0 : couleur du paragraphe
        std::uint32_t highlight = 0; ///< surlignage RGBA ; 0 : aucun

        friend bool operator==(const CharStyle&, const CharStyle&) = default;
    };

    enum class ParagraphKind : std::uint8_t { Normal, Title, Heading1, Heading2, Heading3, Quote, Code };
    inline constexpr std::size_t PARAGRAPH_KIND_COUNT = 7;
    enum class Align : std::uint8_t { Left, Center, Right, Justify };
    enum class ListKind : std::uint8_t { None, Bullet, Numbered };

    [[nodiscard]] const char* ParagraphKindName(ParagraphKind kind);
    /// Niveau de plan : 1 a 3 pour les titres, 0 sinon.
    [[nodiscard]] std::uint8_t OutlineLevel(ParagraphKind kind);

    /// Apparence par defaut d'un type de paragraphe.
    struct ParagraphLook {
        FontFamily font = FontFamily::Sans;
        Cp size = 11 * POINT;
        std::uint8_t flags = 0;
        std::uint32_t color = 0x000000FFu;
        std::uint32_t background = 0;
        Cp space_before = 0;
        Cp space_after = 6 * POINT;
        Cp indent = 0;
        bool bar = false;  ///< filet vertical a gauche (citation)
    };
    [[nodiscard]] ParagraphLook LookOf(ParagraphKind kind);

    struct Paragraph {
        String text{};
        String styles{};  ///< un indice de style par octet de `text`
        ParagraphKind kind = ParagraphKind::Normal;
        Align align = Align::Left;
        ListKind list = ListKind::None;

        [[nodiscard]] std::size_t Size() const { return text.GetLength(); }
        [[nodiscard]] std::uint8_t StyleAt(std::size_t offset) const;
    };

    // ------------------------------------------------------------------
    // Blocs
    // ------------------------------------------------------------------

    struct Table {
        std::uint16_t rows = 0;
        std::uint16_t columns = 0;
        bool header = true;  ///< premiere ligne en en-tete (fond, gras)
        Vector<Paragraph> cells{};  ///< ligne par ligne

        [[nodiscard]] std::size_t CellCount() const { return static_cast<std::size_t>(rows) * columns; }
    };

    enum class BlockKind : std::uint8_t { Paragraph, Table, Image, PageBreak, Contents };

    struct Block {
        BlockKind kind = BlockKind::Paragraph;
        Paragraph paragraph{};
        Table table{};
        std::uint32_t picture = 0;  ///< image : identifiant de la ressource
        Cp width = 0;               ///< image : taille affichee (0 : naturelle)
        Cp height = 0;
        Align align = Align::Center;  ///< image
        std::uint8_t depth = 3;       ///< table des matieres : niveaux

        [[nodiscard]] bool HasText() const { return kind == BlockKind::Paragraph || kind == BlockKind::Table; }
    };

    /// Image RGBA 8 bits (pixels non premultiplies), possedee par le document.
    class Picture {
    public:
        Picture() = default;
        Picture(std::uint32_t id, std::uint32_t width, std::uint32_t height, std::uint8_t* rgba)
            : m_id(id), m_width(width), m_height(height), m_rgba(rgba) {}
        Picture(const Picture&) = delete;
        Picture& operator=(const Picture&) = delete;
        Picture(Picture&& other) noexcept { *this = static_cast<Picture&&>(other); }
        Picture& operator=(Picture&& other) noexcept;
        ~Picture();

        [[nodiscard]] std::uint32_t Id() const { return m_id; }
        [[nodiscard]] std::uint32_t Width() const { return m_width; }
        [[nodiscard]] std::uint32_t Height() const { return m_height; }
        [[nodiscard]] const std::uint8_t* Rgba() const { return m_rgba; }
        [[nodiscard]] bool HasAlpha() const;

    private:
        std::uint32_t m_id = 0;
        std::uint32_t m_width = 0;
        std::uint32_t m_height = 0;
        std::uint8_t* m_rgba = nullptr;
    };

    struct Position {
        std::uint32_t block = 0;
        std::uint32_t cell = 0;
        std::uint32_t offset = 0;

        friend bool operator==(const Position&, const Position&) = default;
    };
    [[nodiscard]] bool Before(const Position& left, const Position& right);

    // ------------------------------------------------------------------
    // Document
    // ------------------------------------------------------------------

    class Document {
    public:
        Document();
        Document(const Document&) = delete;
        Document& operator=(const Document&) = delete;

        /// Document vide : un paragraphe Normal, page A4.
        void Reset();

        PageSetup page{};
        Vector<Block> blocks{};
        Vector<CharStyle> styles{};  ///< indice 0 : style neutre
        Vector<Picture> pictures{};
        String title{};

        // --- Styles ---
        /// Indice du style (ajoute s'il est nouveau ; 0 si la table est pleine).
        [[nodiscard]] std::uint8_t Intern(const CharStyle& style);
        [[nodiscard]] const CharStyle& Style(std::uint8_t index) const;
        /// Style effectif d'un caractere : celui du paragraphe complete.
        void Resolve(const Paragraph& paragraph, std::uint8_t index, FontFamily& font, Cp& size,
                     std::uint8_t& flags, std::uint32_t& color, std::uint32_t& highlight) const;

        // --- Images ---
        /// Prend possession de `rgba` (malloc). @returns l'identifiant, 0 si refus.
        std::uint32_t AddPicture(std::uint32_t width, std::uint32_t height, std::uint8_t* rgba, std::uint32_t id = 0);
        [[nodiscard]] const Picture* FindPicture(std::uint32_t id) const;

        // --- Acces ---
        [[nodiscard]] Paragraph* ParagraphAt(const Position& position);
        [[nodiscard]] const Paragraph* ParagraphAt(const Position& position) const;
        /// Ramene une position dans les bornes (bloc, cellule, frontiere UTF-8).
        [[nodiscard]] Position Clamp(Position position) const;
        [[nodiscard]] Position Start() const { return Position{}; }
        [[nodiscard]] Position End() const;
        [[nodiscard]] std::size_t TextSize() const;
        [[nodiscard]] std::size_t WordCount() const;

        // --- Deplacements logiques ---
        [[nodiscard]] Position Next(const Position& position) const;
        [[nodiscard]] Position Previous(const Position& position) const;
        [[nodiscard]] Position NextWord(const Position& position) const;
        [[nodiscard]] Position PreviousWord(const Position& position) const;

        // --- Edition (positions mises a jour ; faux si rien n'a change) ---
        /// Insere du texte ; `\n` coupe le paragraphe (espace dans une cellule).
        bool InsertText(Position& at, StringView text, std::uint8_t style);
        /// Coupe le paragraphe (Entree). Apres un objet : nouveau paragraphe.
        bool Split(Position& at);
        /// Supprime [from, to). `from` recoit la position resultante.
        bool Erase(Position& from, Position to);
        bool Backspace(Position& at);
        bool Delete(Position& at);

        /// Applique une modification de style a [from, to).
        template <typename Change>
        void ChangeStyle(const Position& from, const Position& to, Change&& change);
        /// Style du caractere avant `at` (pour la frappe).
        [[nodiscard]] std::uint8_t StyleBefore(const Position& at) const;
        /// Vrai si tout [from, to) a le drapeau (le caractere courant sinon).
        [[nodiscard]] bool RangeHasFlag(const Position& from, const Position& to, std::uint8_t flag) const;

        /// Applique a chaque paragraphe touche par [from, to].
        template <typename Change>
        void ChangeParagraphs(const Position& from, const Position& to, Change&& change);

        // --- Insertion d'objets (au curseur, en coupant le paragraphe) ---
        bool InsertTable(Position& at, std::uint16_t rows, std::uint16_t columns);
        bool InsertPicture(Position& at, std::uint32_t picture, Cp width, Cp height);
        bool InsertPageBreak(Position& at);
        bool InsertContents(Position& at);

        // --- Tableaux ---
        bool AddRow(Position& at, bool below);
        bool AddColumn(Position& at, bool right);
        bool RemoveRow(Position& at);
        bool RemoveColumn(Position& at);

        /// Texte brut de [from, to) : paragraphes separes par `\n`, cellules par tabulation.
        void PlainText(const Position& from, const Position& to, String& out) const;

    private:
        bool InsertBlockAt(Position& at, Block&& block);
        void NormalizeParagraph(Paragraph& paragraph) const;
    };

    // ------------------------------------------------------------------
    // Utilitaires
    // ------------------------------------------------------------------

    [[nodiscard]] bool IsContinuation(char character);
    /// Decode un point de code ; avance `index`.
    [[nodiscard]] std::uint32_t DecodeUtf8(StringView text, std::size_t& index);

    template <typename Change>
    void Document::ChangeStyle(const Position& from, const Position& to, Change&& change) {
        if (!Before(from, to)) return;
        for (std::uint32_t block = from.block; block <= to.block && block < blocks.GetSize(); ++block) {
            Block& current = blocks[block];
            const auto apply = [&](Paragraph& paragraph, std::size_t start, std::size_t end) {
                for (std::size_t index = start; index < end && index < paragraph.styles.GetLength(); ++index) {
                    CharStyle style = Style(static_cast<std::uint8_t>(paragraph.styles[index]));
                    change(style);
                    paragraph.styles[index] = static_cast<char>(Intern(style));
                }
            };
            if (current.kind == BlockKind::Paragraph) {
                const std::size_t start = block == from.block ? from.offset : 0;
                const std::size_t end = block == to.block ? to.offset : current.paragraph.Size();
                apply(current.paragraph, start, end);
            } else if (current.kind == BlockKind::Table) {
                const std::size_t first = block == from.block ? from.cell : 0;
                const std::size_t last = block == to.block ? to.cell : current.table.CellCount() - 1;
                for (std::size_t cell = first; cell <= last && cell < current.table.cells.GetSize(); ++cell) {
                    Paragraph& paragraph = current.table.cells[cell];
                    const std::size_t start = block == from.block && cell == from.cell ? from.offset : 0;
                    const std::size_t end = block == to.block && cell == to.cell ? to.offset : paragraph.Size();
                    apply(paragraph, start, end);
                }
            }
        }
    }

    template <typename Change>
    void Document::ChangeParagraphs(const Position& from, const Position& to, Change&& change) {
        const Position first = Before(to, from) ? to : from;
        const Position last = Before(to, from) ? from : to;
        for (std::uint32_t block = first.block; block <= last.block && block < blocks.GetSize(); ++block) {
            Block& current = blocks[block];
            if (current.kind == BlockKind::Paragraph) {
                change(current.paragraph);
            } else if (current.kind == BlockKind::Table) {
                const std::size_t start = block == first.block ? first.cell : 0;
                const std::size_t end = block == last.block ? last.cell : current.table.CellCount() - 1;
                for (std::size_t cell = start; cell <= end && cell < current.table.cells.GetSize(); ++cell) {
                    change(current.table.cells[cell]);
                }
            }
        }
    }

} /* namespace aura::doc */
