#include "vga_font.hpp"

#include "hal/cpu.hpp"
#include "hal/io.hpp"

namespace x86_64::VgaFont {

// ============================================================================
// Les formes
// ============================================================================
// Dessinées sur la grille 8×16 de la police VGA d'origine, et alignées sur ses
// lettres voisines : les minuscules occupent les lignes 5 à 11, comme le « o »
// de la ROM ; les majuscules les lignes 2 à 11, comme son « O ». Un glyphe qui
// ne respecterait pas ces hauteurs se verrait aussitôt au milieu d'un mot.
//
// Huit points de large pour deux lettres, c'est étroit : la panse du « o » et
// celle du « e » partagent leur trait vertical central, exactement comme dans
// une ligature typographique.
/*
 *   œ                 Œ
 *   ........  00      ........  00
 *   ........  00      ........  00
 *   ........  00      .#######  7F
 *   ........  00      #..#....  90
 *   ........  00      #..#....  90
 *   .##.##..  6C      #..#....  90
 *   #..#..#.  92      #..####.  9E
 *   #..#..#.  92      #..#....  90
 *   #..####.  9E      #..#....  90
 *   #..#....  90      #..#....  90
 *   #..#..#.  92      #..#....  90
 *   .##.##..  6C      .#######  7F
 *   ........  00      ........  00
 *   ........  00      ........  00
 *   ........  00      ........  00
 *   ........  00      ........  00
 */
const Glyph OE_LOWER = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x6C, 0x92, 0x92,
    0x9E, 0x90, 0x92, 0x6C, 0x00, 0x00, 0x00, 0x00,
};

const Glyph OE_UPPER = {
    0x00, 0x00, 0x7F, 0x90, 0x90, 0x90, 0x9E, 0x90,
    0x90, 0x90, 0x90, 0x7F, 0x00, 0x00, 0x00, 0x00,
};

namespace {

    // --- Ports du séquenceur et du contrôleur graphique ---
    constexpr std::uint16_t SEQUENCER_INDEX = 0x3C4;
    constexpr std::uint16_t SEQUENCER_DATA  = 0x3C5;
    constexpr std::uint16_t GRAPHICS_INDEX  = 0x3CE;
    constexpr std::uint16_t GRAPHICS_DATA   = 0x3CF;

    // --- Registres touchés ---
    constexpr std::uint8_t SEQ_MAP_MASK     = 0x02; ///< Plans accessibles en écriture
    constexpr std::uint8_t SEQ_MEMORY_MODE  = 0x04; ///< Adressage pair/impair ou séquentiel
    constexpr std::uint8_t GC_READ_MAP      = 0x04; ///< Plan lu
    constexpr std::uint8_t GC_GRAPHICS_MODE = 0x05; ///< Pair/impair en lecture
    constexpr std::uint8_t GC_MISCELLANEOUS = 0x06; ///< Fenêtre projetée dans la mémoire

    /**
     * @brief Fenêtre du plan 2 une fois le basculement fait.
     *
     * Chaque caractère y occupe **trente-deux** octets, dont seuls les seize
     * premiers servent en 80×25 : la table est prévue pour des glyphes de
     * trente-deux lignes, et les caractères se succèdent à ce pas-là quelle que
     * soit la hauteur réellement affichée.
     */
    constexpr std::uintptr_t PLANE2_WINDOW = 0x000A'0000;
    constexpr std::size_t    GLYPH_STRIDE  = 32;

    bool g_installed = false;

    [[nodiscard]] std::uint8_t ReadRegister(std::uint16_t index_port,
                                            std::uint16_t data_port,
                                            std::uint8_t index) {
        HAL::IO::PortOut8(index_port, index);
        return HAL::IO::PortIn8(data_port);
    }

    void WriteRegister(std::uint16_t index_port, std::uint16_t data_port,
                       std::uint8_t index, std::uint8_t value) {
        HAL::IO::PortOut8(index_port, index);
        HAL::IO::PortOut8(data_port, value);
    }

    /**
     * @brief Donne accès au plan 2 le temps d'une portée, puis restaure.
     *
     * Les valeurs d'origine sont **relues**, et non supposées. Les registres du
     * mode texte ont des valeurs canoniques que l'on pourrait réécrire de
     * mémoire, mais le BIOS ou le chargeur n'ont aucune obligation de s'y
     * être tenus — et restaurer autre chose que ce qu'on a trouvé laisserait
     * l'écran dans un état que personne n'a choisi.
     */
    class Plane2Access {
    public:
        Plane2Access() {
            m_map_mask    = ReadRegister(SEQUENCER_INDEX, SEQUENCER_DATA, SEQ_MAP_MASK);
            m_memory_mode = ReadRegister(SEQUENCER_INDEX, SEQUENCER_DATA, SEQ_MEMORY_MODE);
            m_read_map    = ReadRegister(GRAPHICS_INDEX, GRAPHICS_DATA, GC_READ_MAP);
            m_graphics    = ReadRegister(GRAPHICS_INDEX, GRAPHICS_DATA, GC_GRAPHICS_MODE);
            m_misc        = ReadRegister(GRAPHICS_INDEX, GRAPHICS_DATA, GC_MISCELLANEOUS);

            // Écriture dans le seul plan 2, adressage séquentiel : sans cela, le
            // mode pair/impair du texte répartirait les octets entre deux plans
            // et le glyphe serait écrit à moitié.
            WriteRegister(SEQUENCER_INDEX, SEQUENCER_DATA, SEQ_MAP_MASK, 0x04);
            WriteRegister(SEQUENCER_INDEX, SEQUENCER_DATA, SEQ_MEMORY_MODE, 0x07);

            // Lecture du plan 2, pair/impair coupé, fenêtre de 64 Kio à 0xA0000.
            WriteRegister(GRAPHICS_INDEX, GRAPHICS_DATA, GC_READ_MAP, 0x02);
            WriteRegister(GRAPHICS_INDEX, GRAPHICS_DATA, GC_GRAPHICS_MODE, 0x00);
            WriteRegister(GRAPHICS_INDEX, GRAPHICS_DATA, GC_MISCELLANEOUS, 0x04);
        }

        ~Plane2Access() {
            // Ordre inverse : la fenêtre d'abord, pour que 0xB8000 redevienne la
            // mémoire de texte avant qu'un octet ne puisse y être écrit.
            WriteRegister(GRAPHICS_INDEX, GRAPHICS_DATA, GC_MISCELLANEOUS, m_misc);
            WriteRegister(GRAPHICS_INDEX, GRAPHICS_DATA, GC_GRAPHICS_MODE, m_graphics);
            WriteRegister(GRAPHICS_INDEX, GRAPHICS_DATA, GC_READ_MAP, m_read_map);
            WriteRegister(SEQUENCER_INDEX, SEQUENCER_DATA, SEQ_MEMORY_MODE, m_memory_mode);
            WriteRegister(SEQUENCER_INDEX, SEQUENCER_DATA, SEQ_MAP_MASK, m_map_mask);
        }

        Plane2Access(const Plane2Access&)            = delete;
        Plane2Access& operator=(const Plane2Access&) = delete;

        [[nodiscard]] static volatile std::uint8_t* Slot(std::uint8_t slot) {
            return reinterpret_cast<volatile std::uint8_t*>(PLANE2_WINDOW) +
                   static_cast<std::size_t>(slot) * GLYPH_STRIDE;
        }

    private:
        // Le masquage des interruptions est posé **avant** le basculement et levé
        // **après** la restauration : l'ordre de déclaration le garantit, les
        // membres étant construits avant le corps et détruits après lui.
        HAL::CPU::InterruptGuard m_guard{};
        std::uint8_t m_map_mask    = 0;
        std::uint8_t m_memory_mode = 0;
        std::uint8_t m_read_map    = 0;
        std::uint8_t m_graphics    = 0;
        std::uint8_t m_misc        = 0;
    };

    [[nodiscard]] bool SameGlyph(const Glyph& left, const Glyph& right) {
        for (std::size_t line = 0; line < GLYPH_HEIGHT; ++line) {
            if (left[line] != right[line]) {
                return false;
            }
        }
        return true;
    }

} /* namespace */

void WriteGlyph(std::uint8_t slot, const Glyph& glyph) {
    const Plane2Access access;
    volatile std::uint8_t* target = Plane2Access::Slot(slot);

    for (std::size_t line = 0; line < GLYPH_HEIGHT; ++line) {
        target[line] = glyph[line];
    }
}

void ReadGlyph(std::uint8_t slot, Glyph& glyph) {
    const Plane2Access access;
    const volatile std::uint8_t* source = Plane2Access::Slot(slot);

    for (std::size_t line = 0; line < GLYPH_HEIGHT; ++line) {
        glyph[line] = source[line];
    }
}

bool InstallFrenchGlyphs(void) {
    WriteGlyph(SLOT_OE_LOWER, OE_LOWER);
    WriteGlyph(SLOT_OE_UPPER, OE_UPPER);

    // On ne se fie pas à l'écriture : on relit. Une carte qui ignorerait la
    // réécriture — ou un émulateur qui ne la modéliserait pas — afficherait
    // encore « ₧ » à la place de « œ », et le noyau croirait avoir réussi. La
    // relecture ferme cette porte : en cas d'écart, la console garde son repli
    // en deux lettres, moins joli mais toujours lisible.
    Glyph lower{};
    Glyph upper{};
    ReadGlyph(SLOT_OE_LOWER, lower);
    ReadGlyph(SLOT_OE_UPPER, upper);

    g_installed = SameGlyph(lower, OE_LOWER) && SameGlyph(upper, OE_UPPER);
    return g_installed;
}

bool HasFrenchGlyphs(void) {
    return g_installed;
}

} /* namespace x86_64::VgaFont */