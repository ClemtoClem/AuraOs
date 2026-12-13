#include "kernel/terminal.hpp"

#include "lib/option.hpp"

namespace {

/**
 * @brief La dernière erreur d'un chemin qui ne la rend pas.
 *
 * Au niveau du fichier, et non dans l'un des deux espaces de noms : les deux y
 * touchent — le moteur la pose, la façade la lit — et la partager ainsi évite un
 * accesseur dont le seul rôle serait de traverser une frontière artificielle.
 *
 * Deux variables plutôt qu'un `Option` : celui-ci a un destructeur, et le noyau
 * n'exécute aucun constructeur statique — un objet global à destructeur ferait
 * réclamer `__cxa_atexit` à l'édition de liens.
 */
aura::kernel::Console::ConsoleError g_last_error{};
bool                          g_has_error = false;

} /* namespace */

namespace aura::kernel::Terminal {

namespace {

    using HAL::Console::PackAttribute;

    // ========================================================================
    // Décodeur UTF-8
    // ========================================================================
    /**
     * @brief Décodeur incrémental, un octet à la fois.
     *
     * Incrémental parce que `Printf` émet son résultat par morceaux : un « é »
     * peut parfaitement voir son premier octet partir dans un appel et le second
     * dans le suivant. Un décodeur qui exigerait la séquence entière d'un coup
     * couperait le caractère en deux.
     *
     * L'automate est délibérément strict — il refuse les surlongueurs et les
     * demi-substituts — parce qu'une séquence mal formée acceptée produit un
     * point de code arbitraire, donc un glyphe arbitraire, et que personne ne
     * remonterait de là jusqu'à l'octet fautif.
     */
    class Utf8Decoder {
    public:
        /// Ce qu'un octet a produit.
        enum class Outcome : std::uint8_t {
            Pending,  ///< Séquence en cours, rien à afficher encore
            Complete, ///< Un point de code est prêt
            Invalid,  ///< Octet inattendu ; la séquence est abandonnée
        };

        Outcome Feed(std::uint8_t byte) {
            if (m_remaining == 0) {
                return Begin(byte);
            }
            return Continue(byte);
        }

        [[nodiscard]] char32_t Codepoint() const { return m_codepoint; }

        void Reset() {
            m_remaining = 0;
            m_codepoint = 0;
        }

    private:
        Outcome Begin(std::uint8_t byte) {
            if (byte < 0x80) {
                m_codepoint = byte;
                return Outcome::Complete;
            }
            if ((byte & 0xE0) == 0xC0) {
                m_codepoint = byte & 0x1Fu;
                m_remaining = 1;
                m_minimum   = 0x80;
                return Outcome::Pending;
            }
            if ((byte & 0xF0) == 0xE0) {
                m_codepoint = byte & 0x0Fu;
                m_remaining = 2;
                m_minimum   = 0x800;
                return Outcome::Pending;
            }
            if ((byte & 0xF8) == 0xF0) {
                m_codepoint = byte & 0x07u;
                m_remaining = 3;
                m_minimum   = 0x1'0000;
                return Outcome::Pending;
            }

            // 0x80..0xBF en tête, ou 0xF8 et au-delà : aucun de ces octets ne
            // peut commencer une séquence.
            Reset();
            return Outcome::Invalid;
        }

        Outcome Continue(std::uint8_t byte) {
            if ((byte & 0xC0) != 0x80) {
                // Un octet de tête au milieu d'une séquence : la précédente est
                // tronquée. On l'abandonne — l'appelant reproposera cet octet.
                Reset();
                return Outcome::Invalid;
            }

            m_codepoint = (m_codepoint << 6) | (byte & 0x3Fu);
            if (--m_remaining != 0) {
                return Outcome::Pending;
            }

            // Surlongueur : la même valeur s'écrivait sur moins d'octets. C'est
            // la faille classique des décodeurs permissifs — deux écritures
            // pour un même caractère font échouer toute comparaison.
            const bool overlong  = m_codepoint < m_minimum;
            // Demi-substituts : réservés à l'UTF-16, jamais valides en UTF-8.
            const bool surrogate = m_codepoint >= 0xD800 && m_codepoint <= 0xDFFF;
            const bool too_high  = m_codepoint > 0x10'FFFF;

            if (overlong || surrogate || too_high) {
                Reset();
                return Outcome::Invalid;
            }

            return Outcome::Complete;
        }

        char32_t     m_codepoint = 0;
        std::uint8_t m_remaining = 0;
        char32_t     m_minimum   = 0;
    };

    // ========================================================================
    // Substituts ASCII
    // ========================================================================
    /**
     * @brief Ce qu'on affiche quand la matrice ne sait pas représenter un point
     *        de code.
     *
     * Le jeu de caractères d'un écran VGA — la page de code 437 — couvre
     * l'essentiel du français : é, è, à, ç, ù, â, ê, î, ô, û et leurs trémas y
     * sont tous. **Il lui manque l'e dans l'o**, qu'aucun PC n'a jamais eu, et
     * que le noyau emploie pourtant partout : « cœur ».
     *
     * Un substitut de deux lettres est la bonne réponse : « cœur » se lit,
     * « cur » ou « c?ur » non. C'est aussi pourquoi le moteur, et non la HAL,
     * choisit le substitut — lui seul peut dépenser deux cellules pour un point
     * de code.
     */
    [[nodiscard]] const char* AsciiFallback(char32_t codepoint) {
        switch (codepoint) {
        case U'œ': return "oe";
        case U'Œ': return "OE";
        case U'æ': return "ae"; // La page 437 l'a, mais pas toutes les matrices.
        case U'Æ': return "AE";
        // Ponctuation typographique : le noyau n'en produit pas, mais un texte
        // recopié d'ailleurs pourrait en contenir.
        case U'—': case U'–': return "-";
        case U'’': case U'‘': return "'";
        case U'“': case U'”': return "\"";
        case U'…': return "...";
        case U'·': return ".";
        case U' ': return " "; // Espace insécable
        default:   return nullptr;
        }
    }

    // ========================================================================
    // État du terminal
    // ========================================================================
    constexpr Color DEFAULT_FOREGROUND = Color::LightGray;
    constexpr Color DEFAULT_BACKGROUND = Color::Black;

    struct State {
        Utf8Decoder decoder{};

        std::uint16_t row    = 0;
        std::uint16_t column = 0;

        std::uint16_t saved_row    = 0;
        std::uint16_t saved_column = 0;

        Color foreground = DEFAULT_FOREGROUND;
        Color background = DEFAULT_BACKGROUND;
        bool  bright     = false; ///< SGR 1 : force la moitié claire de la palette
        bool  reverse    = false; ///< SGR 7 : échange caractère et fond
        bool  ready      = false;
        bool  matrix     = false;

        HAL::Console::Size size{};
    };

    State g_state;

    /// Attribut effectif, gras et inversion appliqués.
    [[nodiscard]] std::uint8_t Attribute() {
        Color foreground = g_state.foreground;

        // Le « gras » d'un terminal se rend, sur seize couleurs, par la moitié
        // claire de la palette — celle dont le bit 3 est posé.
        if (g_state.bright) {
            foreground = static_cast<Color>(static_cast<std::uint8_t>(foreground) | 0x8u);
        }

        return g_state.reverse ? PackAttribute(g_state.background, foreground)
                               : PackAttribute(foreground, g_state.background);
    }

    void SyncHardwareCursor() {
        if (g_state.matrix) {
            HAL::Console::MatrixSetCursor(g_state.row, g_state.column);
        }
    }

    void NewLine() {
        g_state.column = 0;

        if (++g_state.row >= g_state.size.rows) {
            HAL::Console::MatrixScrollUp(Attribute());
            g_state.row = static_cast<std::uint16_t>(g_state.size.rows - 1);
        }
    }

    /// Écrit une cellule et avance, en gérant le passage à la ligne.
    void PutCell(char32_t codepoint) {
        if (g_state.column >= g_state.size.columns) {
            NewLine();
        }

        if (!HAL::Console::MatrixWriteCell(g_state.row, g_state.column, codepoint,
                                           Attribute())) {
            // La matrice ne sait pas : on tente un substitut, une cellule par
            // caractère. `?` en tout dernier recours — une cellule vide ferait
            // croire à un espace, et disparaître un caractère est pire que
            // l'afficher de travers.
            const char* fallback = AsciiFallback(codepoint);
            if (fallback == nullptr) {
                (void)HAL::Console::MatrixWriteCell(g_state.row, g_state.column, U'?',
                                                    Attribute());
                NoteError(ConsoleError::UnsupportedGlyph);
            } else {
                for (const char* cursor = fallback; *cursor != '\0'; ++cursor) {
                    PutCell(static_cast<char32_t>(*cursor));
                }
                return;
            }
        }

        ++g_state.column;
    }

    void EraseCells(std::uint32_t first, std::uint32_t count) {
        const std::uint32_t total =
            static_cast<std::uint32_t>(g_state.size.rows) * g_state.size.columns;

        for (std::uint32_t index = first; index < first + count && index < total;
             ++index) {
            (void)HAL::Console::MatrixWriteCell(
                static_cast<std::uint16_t>(index / g_state.size.columns),
                static_cast<std::uint16_t>(index % g_state.size.columns), U' ',
                Attribute());
        }
    }

    // ========================================================================
    // Analyseur de séquences d'échappement
    // ========================================================================
    /// Nombre maximal de paramètres numériques retenus dans une séquence CSI.
    constexpr std::size_t MAX_PARAMETERS = 8;

    struct Parser {
        enum class Stage : std::uint8_t {
            Text,   ///< Hors séquence
            Escape, ///< `ESC` reçu, on attend l'introducteur
            Csi,    ///< `ESC [` reçu, on accumule paramètres et final
        };

        Stage         stage = Stage::Text;
        std::uint32_t parameters[MAX_PARAMETERS]{};
        std::size_t   count        = 0;
        bool          has_digit    = false;
        bool          private_mode = false; ///< `ESC [ ?` : modes privés DEC

        void Begin() {
            stage        = Stage::Csi;
            count        = 0;
            has_digit    = false;
            private_mode = false;
            for (auto& parameter : parameters) {
                parameter = 0;
            }
        }

        /// Paramètre @p index, ou @p fallback s'il est absent ou nul.
        [[nodiscard]] std::uint32_t At(std::size_t index,
                                       std::uint32_t fallback) const {
            if (index >= count || parameters[index] == 0) {
                return fallback;
            }
            return parameters[index];
        }
    };

    Parser g_parser;

    void ApplySgr(const Parser& parser) {
        // Sans paramètre, `ESC [ m` vaut `ESC [ 0 m` : remise à zéro.
        const std::size_t total = (parser.count == 0) ? 1 : parser.count;
        for (std::size_t index = 0; index < total; ++index) {
            const std::uint32_t code =
                (index < parser.count) ? parser.parameters[index] : 0;

            switch (code) {
            case 0:
                g_state.foreground = DEFAULT_FOREGROUND;
                g_state.background = DEFAULT_BACKGROUND;
                g_state.bright     = false;
                g_state.reverse    = false;
                break;

            case 1:  g_state.bright  = true;  break;
            case 2:  g_state.bright  = false; break; // « faible » : au mieux, non gras
            case 7:  g_state.reverse = true;  break;
            case 22: g_state.bright  = false; break;
            case 27: g_state.reverse = false; break;

            case 39: g_state.foreground = DEFAULT_FOREGROUND; break;
            case 49: g_state.background = DEFAULT_BACKGROUND; break;

            default:
                // Les codes ANSI 30..37 et 40..47 ne suivent pas l'ordre du VGA :
                // ANSI compte rouge, vert, jaune, bleu ; le VGA bleu, vert,
                // cyan, rouge. La table les remet dans l'ordre.
                static constexpr Color ANSI_TO_VGA[8] = {
                    Color::Black, Color::Red,     Color::Green, Color::Brown,
                    Color::Blue,  Color::Magenta, Color::Cyan,  Color::LightGray,
                };

                if (code >= 30 && code <= 37) {
                    g_state.foreground = ANSI_TO_VGA[code - 30];
                } else if (code >= 40 && code <= 47) {
                    g_state.background = ANSI_TO_VGA[code - 40];
                } else if (code >= 90 && code <= 97) {
                    g_state.foreground = static_cast<Color>(
                        static_cast<std::uint8_t>(ANSI_TO_VGA[code - 90]) | 0x8u);
                } else if (code >= 100 && code <= 107) {
                    g_state.background = static_cast<Color>(
                        static_cast<std::uint8_t>(ANSI_TO_VGA[code - 100]) | 0x8u);
                }
                // Tout autre code — soulignement, clignotement, couleurs 256 —
                // n'a pas de sens sur seize couleurs : consommé, ignoré.
                break;
            }
        }
    }

    void ApplyCsi(char final_byte) {
        const Parser& parser = g_parser;

        // Les modes privés DEC (`ESC [ ? 25 h`, masquer le curseur) sont
        // consommés sans effet : la matrice n'a pas de curseur à masquer que le
        // noyau souhaite piloter.
        if (parser.private_mode) {
            return;
        }

        const std::uint16_t rows    = g_state.size.rows;
        const std::uint16_t columns = g_state.size.columns;

        switch (final_byte) {
        case 'A': { // Curseur haut
            const std::uint32_t delta = parser.At(0, 1);
            g_state.row = (delta >= g_state.row)
                              ? 0
                              : static_cast<std::uint16_t>(g_state.row - delta);
            break;
        }
        case 'B': { // Curseur bas
            const std::uint32_t target = g_state.row + parser.At(0, 1);
            g_state.row = static_cast<std::uint16_t>(
                (target >= rows) ? rows - 1 : target);
            break;
        }
        case 'C': { // Curseur droite
            const std::uint32_t target = g_state.column + parser.At(0, 1);
            g_state.column = static_cast<std::uint16_t>(
                (target >= columns) ? columns - 1 : target);
            break;
        }
        case 'D': { // Curseur gauche
            const std::uint32_t delta = parser.At(0, 1);
            g_state.column = (delta >= g_state.column)
                                 ? 0
                                 : static_cast<std::uint16_t>(g_state.column - delta);
            break;
        }

        case 'G': { // Colonne absolue
            const std::uint32_t target = parser.At(0, 1) - 1;
            g_state.column = static_cast<std::uint16_t>(
                (target >= columns) ? columns - 1 : target);
            break;
        }

        case 'H':
        case 'f': {
            // Position absolue. Les coordonnées ANSI comptent à partir
            // de un, les nôtres à partir de zéro.
            const std::uint32_t row    = parser.At(0, 1) - 1;
            const std::uint32_t column = parser.At(1, 1) - 1;

            g_state.row    = static_cast<std::uint16_t>((row >= rows) ? rows - 1 : row);
            g_state.column = static_cast<std::uint16_t>((column >= columns) ? columns - 1 : column);
            break;
        }

        case 'J': { // Effacer l'écran
            const std::uint32_t here = static_cast<std::uint32_t>(g_state.row) * columns +
                                       g_state.column;
            const std::uint32_t total = static_cast<std::uint32_t>(rows) * columns;

            switch (parser.At(0, 0) == 0 && parser.count != 0 ? parser.parameters[0]
                                                              : parser.At(0, 0)) {
            case 1:  EraseCells(0, here + 1); break;
            case 2:
            case 3:
                EraseCells(0, total);
                g_state.row    = 0;
                g_state.column = 0;
                break;
            default: EraseCells(here, total - here); break;
            }
            break;
        }

        case 'K': { // Effacer la ligne
            const std::uint32_t line = static_cast<std::uint32_t>(g_state.row) * columns;
            switch (parser.At(0, 0) == 0 && parser.count != 0 ? parser.parameters[0]
                                                              : parser.At(0, 0)) {
            case 1:  EraseCells(line, g_state.column + 1u); break;
            case 2:  EraseCells(line, columns); break;
            default: EraseCells(line + g_state.column, columns - g_state.column); break;
            }
            break;
        }

        case 'm': ApplySgr(parser); break;

        case 's':
            g_state.saved_row    = g_state.row;
            g_state.saved_column = g_state.column;
            break;

        case 'u':
            g_state.row    = g_state.saved_row;
            g_state.column = g_state.saved_column;
            break;

        default:
            // Séquence reconnue dans sa forme mais pas dans son effet. Elle est
            // consommée — c'est tout ce qui compte : l'afficher laisserait des
            // caractères en travers de l'écran.
            break;
        }
    }

    /// @returns `true` si l'octet a été consommé par une séquence en cours.
    [[nodiscard]] bool FeedEscape(std::uint8_t byte) {
        switch (g_parser.stage) {
        case Parser::Stage::Text:
            if (byte == 0x1B) {
                g_parser.stage = Parser::Stage::Escape;
                return true;
            }
            return false;

        case Parser::Stage::Escape:
            if (byte == '[') {
                g_parser.Begin();
                return true;
            }
            if (byte == 'c') { // Remise à zéro complète
                g_state.foreground = DEFAULT_FOREGROUND;
                g_state.background = DEFAULT_BACKGROUND;
                g_state.bright     = false;
                g_state.reverse    = false;
                g_state.row        = 0;
                g_state.column     = 0;
                EraseCells(0, static_cast<std::uint32_t>(g_state.size.rows) *
                                  g_state.size.columns);
                g_parser.stage = Parser::Stage::Text;
                return true;
            }
            // Séquence à deux octets non reconnue : consommée.
            g_parser.stage = Parser::Stage::Text;
            return true;

        case Parser::Stage::Csi:
            if (byte == '?') {
                g_parser.private_mode = true;
                return true;
            }
            if (byte >= '0' && byte <= '9') {
                if (g_parser.count == 0) {
                    g_parser.count = 1;
                }
                if (g_parser.count <= MAX_PARAMETERS) {
                    std::uint32_t& parameter = g_parser.parameters[g_parser.count - 1];
                    parameter = parameter * 10u + static_cast<std::uint32_t>(byte - '0');
                }
                g_parser.has_digit = true;
                return true;
            }
            if (byte == ';') {
                if (g_parser.count < MAX_PARAMETERS) {
                    ++g_parser.count;
                }
                return true;
            }
            if (byte >= 0x40 && byte <= 0x7E) {
                // Octet final : la séquence se termine ici.
                if (g_parser.has_digit && g_parser.count == 0) {
                    g_parser.count = 1;
                }
                ApplyCsi(static_cast<char>(byte));
                g_parser.stage = Parser::Stage::Text;
                return true;
            }

            // Octet inattendu au milieu d'une séquence : on abandonne plutôt que
            // de rester coincé dans l'état CSI jusqu'à la fin des temps.
            g_parser.stage = Parser::Stage::Text;
            NoteError(ConsoleError::MalformedSequence);
            return true;
        }

        return false;
    }

    /// Traite un caractère de commande. @returns `true` s'il en était un.
    [[nodiscard]] bool FeedControl(char32_t codepoint) {
        switch (codepoint) {
        case U'\n': NewLine(); return true;
        case U'\r': g_state.column = 0; return true;

        case U'\b':
            if (g_state.column > 0) {
                --g_state.column;
                (void)HAL::Console::MatrixWriteCell(g_state.row, g_state.column, U' ',
                                                    Attribute());
            }
            return true;

        case U'\t': {
            // Tabulation alignée sur le multiple de huit suivant, comme tout
            // terminal. L'ancienne console s'alignait sur quatre, ce qui
            // décalait la sortie dès qu'elle passait par un vrai terminal.
            const std::uint16_t next =
                static_cast<std::uint16_t>((g_state.column / 8u + 1u) * 8u);

            while (g_state.column < next && g_state.column < g_state.size.columns) {
                PutCell(U' ');
            }
            return true;
        }

        default:
            return codepoint < 0x20 || codepoint == 0x7F;
        }
    }

} /* namespace */

ConsoleResult<void> Initialise(void) {
    if (!HAL::Console::Init()) {
        return lib::Err(ConsoleError::NoOutput);
    }

    g_state.ready  = true;
    g_state.matrix = HAL::Console::HasMatrix();
    g_state.size   = HAL::Console::MatrixSize();

    g_state.row    = 0;
    g_state.column = 0;
    g_parser.stage = Parser::Stage::Text;

    if (g_state.matrix) {
        EraseCells(0, static_cast<std::uint32_t>(g_state.size.rows) *
                          g_state.size.columns);
        SyncHardwareCursor();
    }

    return lib::Ok<void>{};
}

void Consume(const char* bytes, std::size_t length) {
    if (bytes == nullptr || length == 0) {
        return;
    }

    // --- Le flux d'abord, intact ---
    //
    // Le terminal à l'autre bout comprend l'UTF-8 et les séquences ANSI mieux
    // que ce moteur : lui transmettre les octets tels quels est le meilleur
    // rendu possible, et cela ne coûte rien.
    if (!HAL::Console::WriteBytes(bytes, length)) {
        NoteError(ConsoleError::TransmitTimeout);
    }

    // --- La matrice ensuite, décodée ---
    if (!g_state.matrix) {
        return;
    }

    for (std::size_t index = 0; index < length; ++index) {
        const auto byte = static_cast<std::uint8_t>(bytes[index]);

        if (FeedEscape(byte)) {
            continue;
        }

        switch (g_state.decoder.Feed(byte)) {
        case Utf8Decoder::Outcome::Pending:
            continue;

        case Utf8Decoder::Outcome::Invalid:
            // Un octet mal placé : on le signale et on le remplace par un
            // caractère visible. Le faire disparaître laisserait un texte
            // silencieusement amputé.
            NoteError(ConsoleError::InvalidUtf8);
            PutCell(U'?');
            continue;

        case Utf8Decoder::Outcome::Complete: {
            const char32_t codepoint = g_state.decoder.Codepoint();
            if (!FeedControl(codepoint)) {
                PutCell(codepoint);
            }
            break;
        }
        }
    }

    SyncHardwareCursor();
}

ConsoleResult<HAL::Console::Size> Size(void) {
    if (!g_state.matrix) {
        return lib::Err(ConsoleError::NoTextMatrix);
    }
    return lib::Ok(g_state.size);
}

ConsoleResult<Position> Cursor(void) {
    if (!g_state.matrix) {
        return lib::Err(ConsoleError::NoTextMatrix);
    }
    return lib::Ok(Position{g_state.row, g_state.column});
}

ConsoleResult<void> MoveTo(std::uint16_t row, std::uint16_t column) {
    if (!g_state.matrix) {
        return lib::Err(ConsoleError::NoTextMatrix);
    }
    if (row >= g_state.size.rows || column >= g_state.size.columns) {
        return lib::Err(ConsoleError::OutOfBounds);
    }

    g_state.row    = row;
    g_state.column = column;
    SyncHardwareCursor();

    return lib::Ok<void>{};
}

void SetColor(Color foreground, Color background) {
    g_state.foreground = foreground;
    g_state.background = background;
    g_state.bright     = false;
    g_state.reverse    = false;
}

void NoteError(ConsoleError error) {
    g_last_error = error;
    g_has_error  = true;
}

} /* namespace aura::kernel::Terminal */

namespace aura::kernel::Console {

lib::Option<ConsoleError> LastError(void) {
    // Deux variables plutôt qu'un `Option` global : `Option` a un destructeur,
    // et un objet global qui en a un exigerait `__cxa_atexit`, que le noyau ne
    // fournit pas. L'`Option` est construit ici, sur la pile, où il ne coûte
    // rien.
    return g_has_error ? lib::Option<ConsoleError>{lib::Some{g_last_error}}
                       : lib::Option<ConsoleError>{};
}

void ClearLastError(void) {
    g_has_error = false;
}

const char* Describe(ConsoleError error) {
    switch (error) {
    case ConsoleError::NoOutput:          return "aucune sortie disponible";
    case ConsoleError::NotInitialised:    return "console non initialisée";
    case ConsoleError::NoTextMatrix:      return "pas d'écran texte sur cette machine";
    case ConsoleError::OutOfBounds:       return "position hors de l'écran";
    case ConsoleError::InvalidArgument:   return "argument invalide";
    case ConsoleError::InvalidUtf8:       return "séquence UTF-8 mal formée";
    case ConsoleError::MalformedSequence: return "séquence d'échappement mal formée";
    case ConsoleError::UnsupportedGlyph:  return "glyphe absent du jeu de caractères";
    case ConsoleError::TransmitTimeout:   return "file d'émission jamais vidée";
    }
    return "erreur inconnue";
}

} /* namespace aura::kernel::Console */