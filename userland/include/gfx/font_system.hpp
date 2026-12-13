#pragma once

/**
 * @file font_system.hpp
 * @brief Polices du système : une par rôle, partagées par tout le userland.
 *
 * Deux rôles :
 * - `Interface` : texte des fenêtres, menus, boutons (police proportionnelle
 *   possible) ;
 * - `Monospace` : terminal, éditeur, tout ce qui aligne du texte en grille.
 *
 * ## Désigner une police
 * Une police se désigne par une chaîne `spec` :
 * - `builtin` (ou vide) : Terminus intégrée, 8x16 / 12x24 / 16x32 ;
 * - un nom de fichier (`DejaVuSans.ttf`) : police embarquée dans l'image
 *   (voir gfx/font_assets.hpp), sinon fichier de `/etc/aura/fonts/`, qui
 *   persiste sur le disque ;
 * - un chemin absolu (`/etc/aura/fonts/ma-police.otf`) : n'importe quel
 *   fichier du VFS.
 *
 * ## Concurrence
 * Le compositeur et les applications partagent l'espace d'adressage et
 * dessinent depuis plusieurs fils. Un `FontLease` tient le verrou des polices
 * le temps d'un tracé de texte : la police ne peut pas être remplacée, et son
 * cache de glyphes pas modifié, pendant qu'un autre fil s'en sert. Le
 * chargement d'une nouvelle police (lecture, décompression, analyse) se fait
 * **hors** du verrou ; seul l'échange des pointeurs est protégé.
 */

#include <cstddef>
#include <cstdint>

#include "gfx/font.hpp"
#include "lib/text.hpp"

namespace aura::gfx {

    enum class FontRole : std::uint8_t { Interface = 0, Monospace = 1 };
    inline constexpr std::size_t FONT_ROLE_COUNT = 2;

    /// Taille par défaut : la ligne de la police 8x16 historique.
    inline constexpr std::int32_t DEFAULT_FONT_SIZE = 16;
    /// Bornes d'une taille système (avant le facteur d'échelle des widgets).
    inline constexpr std::int32_t SYSTEM_FONT_MIN_SIZE = 10;
    inline constexpr std::int32_t SYSTEM_FONT_MAX_SIZE = 48;

    inline constexpr const char* BUILTIN_FONT = "builtin";
    /// Polices installées par l'utilisateur (persistantes, sous /etc).
    inline constexpr const char* USER_FONT_DIRECTORY = "/etc/aura/fonts";
    inline constexpr std::size_t FONT_SPEC_CAPACITY = 96;

    /// Accès exclusif aux polices le temps d'un tracé (voir l'en-tête).
    class FontLease {
    public:
        explicit FontLease(FontRole role);
        ~FontLease();
        FontLease(const FontLease&) = delete;
        FontLease& operator=(const FontLease&) = delete;

        [[nodiscard]] Font& Get() const { return *m_font; }
        /// Taille effective pour un facteur d'échelle d'interface.
        [[nodiscard]] std::int32_t Size(std::int32_t scale) const;

    private:
        Font* m_font;
        std::int32_t m_size;
    };

    /// `true` si `spec` est une désignation acceptable (caractères, longueur,
    /// pas de `..`). Ne vérifie pas que le fichier existe.
    [[nodiscard]] bool IsValidFontSpec(aura::kernel::lib::StringView spec);

    /**
     * @brief Ouvre la police désignée par `spec` dans `font`.
     *
     * Une police embarquée est lue en place ; un fichier est copié en mémoire.
     */
    [[nodiscard]] FontError OpenFont(aura::kernel::lib::StringView spec, Font& font);

    /**
     * @brief Remplace la police d'un rôle.
     *
     * En cas d'échec, la police courante est conservée. `size` est bornée à
     * [SYSTEM_FONT_MIN_SIZE, SYSTEM_FONT_MAX_SIZE].
     */
    [[nodiscard]] FontError SetSystemFont(FontRole role, aura::kernel::lib::StringView spec,
                                          std::int32_t size);

    /// Taille système d'un rôle.
    [[nodiscard]] std::int32_t SystemFontSize(FontRole role);
    /// Désignation de la police courante d'un rôle.
    void SystemFontSpec(FontRole role, aura::kernel::lib::BasicText<FONT_SPEC_CAPACITY>& spec);

    /// Incrémenté à chaque changement de police : les vues qui mettent du texte
    /// en page (terminal, éditeur) comparent cette valeur pour se recalculer.
    [[nodiscard]] std::uint32_t FontGeneration();

    struct FontEntry {
        char name[64]{};
        bool embedded = false;
    };

    /// Polices disponibles : embarquées, puis celles de USER_FONT_DIRECTORY.
    /// La police intégrée n'y figure pas (elle est toujours disponible).
    [[nodiscard]] std::size_t ListFonts(FontEntry* entries, std::size_t capacity);

    /// `true` si le nom désigne un fichier de police reconnu par son extension.
    [[nodiscard]] bool HasFontExtension(aura::kernel::lib::StringView name);

} /* namespace aura::gfx */
