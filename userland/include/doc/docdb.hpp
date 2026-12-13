#pragma once

/**
 * @file docdb.hpp
 * @brief Fichiers `.docdb` : le document dans une base de donnees mono-fichier.
 *
 * Format d'apps-lib (`engine.document`, application Scribe) : un instantane
 * `foundation.sql` — magie « VQDB », version 1, tables triees par nom,
 * schema puis lignes de valeurs typees, CRC-32 (zlib) final — dont les tables
 * decrivent l'arbre du document :
 *
 * | Table         | Colonnes                                              |
 * | ------------- | ----------------------------------------------------- |
 * | `meta`        | key (cle), value : format, version, next_id...        |
 * | `nodes`       | id (cle), type, parent (index), position, generated   |
 * | `properties`  | id (cle), node (index), name, kind, ival, rval, tval  |
 * | `memberships` | appartenance aux groupes (vide ici)                   |
 * | `resources`   | id (cle), kind `rgba8`, width, height, data (zlib)    |
 * | `assets`, `packages` | ressources du format 2 (vides ici)             |
 *
 * Arbre ecrit : Document > Groups, Section > Body > blocs (Paragraph > Text,
 * Table > TableRow > TableCell > Paragraph, Image, PageBreak,
 * TableOfContents). Les proprietes portent les noms du catalogue d'apps-lib
 * (`FontSize`, `Bold`, `OutlineLevel`, `PageFormat`...) avec leur type
 * (`kind` : 0 booleen, 1 entier, 2 reel, 3 couleur RGBA, 4 texte) : un
 * fichier ecrit ici s'ouvre dans Scribe, et inversement.
 *
 * Les types de paragraphe propres a l'editeur (titre, citation, code) sont
 * rappeles par la propriete `Name` (`aura:title`...), en plus de leur
 * apparence (taille, gras, police) que Scribe sait afficher.
 *
 * A la lecture, ce que le modele ne sait pas representer (formes, dessins,
 * en-tetes et pieds de page, groupes) est ignore ; plusieurs sections sont
 * mises bout a bout, separees par un saut de page.
 */

#include <cstddef>
#include <cstdint>

#include "doc/document.hpp"
#include "lib/text.hpp"

namespace aura::doc {

    inline constexpr std::size_t MAX_DOCDB = 64u * 1024u * 1024u;

    /// Serialise `document` dans `out`.
    bool SaveDocDb(const Document& document, String& out, aura::kernel::lib::Text& error);

    /// Remplace `document` par le contenu du fichier. En cas d'echec, le
    /// document est vide (un paragraphe) et `error` explique pourquoi.
    bool LoadDocDb(const std::uint8_t* data, std::size_t size, Document& document, aura::kernel::lib::Text& error);

    /// Vrai si les octets commencent par la magie d'un instantane foundation.sql.
    [[nodiscard]] bool IsDocDb(const std::uint8_t* data, std::size_t size);

} /* namespace aura::doc */
