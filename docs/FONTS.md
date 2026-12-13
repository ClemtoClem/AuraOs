# Polices

AuraOS dessine tout son texte, du premier pixel du noyau aux applications, avec
deux familles de polices :

- **la police intégrée**, Terminus en bitmap, compilée dans le noyau. Elle sert
  au splash, à la console graphique et de police par défaut à l'interface ;
- **des polices chargées depuis un fichier**, TrueType (`.ttf`), OpenType
  (`.otf`, contours TrueType ou CFF) ou PSF (`.psf`, `.psfu`, compressées en
  gzip ou non). Le système les utilise telles quelles, sans conversion préalable.

```
                 Paramètres ─► /etc/aura/settings.json (font, font_mono, font_size)
                                        │
                                        ▼
 polices embarquées ─┐        services.cpp : ApplyFonts ─► SetSystemFont(rôle, nom, taille)
 /etc/aura/fonts/  ──┼─► OpenFont ─► gfx::Font ─┐                    │ génération +1
 chemin absolu     ──┘   (gzip, PSF, sfnt, CFF)  │                    ▼
                                                 └──► rôle Interface / Monospace
                                                               │ FontLease
                                                               ▼
                                     Canvas::DrawText, TextWidth, LineHeight, CharWidth
```

## 1. La police intégrée (noyau)

| Fichier | Contenu |
| --- | --- |
| `kernel/include/gfx/font_cp437.hpp` | constantes, `UNICODE_TO_GLYPH`, `FindGlyph`, `GlyphIndex`, `DecodeUtf8` |
| `kernel/src/gfx/font_cp437.cpp` | `FONT_DATA` (8×16), table Unicode, recherche |
| `kernel/src/gfx/font_cp437_24.cpp` | `FONT_DATA_24` (12×24) |
| `kernel/src/gfx/font_cp437_32.cpp` | `FONT_DATA_32` (16×32) |

Les trois tableaux ont **le même nombre de glyphes, dans le même ordre** : un
indice désigne le même caractère en 8×16, 12×24 et 16×32.

- Les indices 0 à 255 suivent la page de code 437, que la console et les
  anciens appelants indexent encore octet par octet.
- Les indices suivants couvrent tout le reste d'Unicode que Terminus dessine
  dans les trois tailles : latin étendu, grec, cyrillique, hébreu, vietnamien,
  traits de boîtes, flèches, symboles. Ils sont triés par premier point de code.
- Deux caractères identiques à l'œil (A latin, А cyrillique, Α grec)
  partagent un glyphe.
- `UNICODE_TO_GLYPH` est triée par point de code. `FindGlyph` y cherche par
  dichotomie, avec un raccourci pour l'ASCII imprimable.
- Un caractère absent donne `GLYPH_MISSING` avec `FindGlyph`, et `?` avec
  `GlyphIndex`.

Format des lignes :

- 8×16 : un octet par ligne, bit 7 à gauche ;
- 12×24 et 16×32 : un mot de 16 bits par ligne, bit 15 à gauche.

### Régénération

Ces quatre fichiers sont générés : ne pas les modifier à la main.

```sh
# Polices console Terminus : paquet console-setup (Debian/Ubuntu)
ls /usr/share/consolefonts/*-Terminus{16,24x12,32x16}.psf.gz
python3 tools/fonts/gen_font_cp437.py          # racine du dépôt déduite du script
```

Le générateur (`tools/fonts/gen_font_cp437.py`, avec le lecteur
`tools/fonts/psf.py`) produit le même résultat à chaque exécution :

1. il fusionne les jeux de caractères (Uni1, Uni2, Uni3, Lat…) de chaque taille ;
2. il ne garde que les caractères présents dans les trois tailles ;
3. il dédoublonne les glyphes identiques.

Il remplace ▶ et ◀, absents de Terminus, par leurs équivalents pleins (U+25BA
et U+25C4 deviennent U+25B6 et U+25C0).

Terminus est sous licence SIL OFL 1.1.

## 2. Polices chargées depuis un fichier (userland)

| Fichier | Rôle |
| --- | --- |
| `userland/include/gfx/font.hpp`, `src/gfx/font.cpp` | `gfx::Font` : détection du format, PSF, cache de glyphes, police intégrée |
| `userland/include/gfx/font_outline.hpp` | `SfntFace` (lecture TrueType/OpenType) et `Rasterizer` |
| `userland/src/gfx/font_sfnt.cpp` | tables sfnt, `cmap`, `glyf`/`loca`, CFF et charstrings Type 2 |
| `userland/src/gfx/font_raster.cpp` | remplissage des contours avec anticrénelage |
| `userland/include/gfx/inflate.hpp`, `src/gfx/inflate.cpp` | décompression DEFLATE et gzip (pour les `.psf.gz`) |
| `userland/include/gfx/font_system.hpp`, `src/gfx/font_system.cpp` | polices du système : rôles, recherche, changement à chaud |
| `userland/include/gfx/font_assets.hpp`, `assets/embed_fonts.sh` | polices embarquées dans l'image |

### Formats reconnus

`Font::Load` reconnaît le format à son contenu, et non à l'extension du fichier.

| Signature | Format | Remarques |
| --- | --- | --- |
| `1F 8B` | gzip | décompressé, puis analysé à nouveau (CRC et taille vérifiés) |
| `36 04` | PSF1 | 256 ou 512 glyphes, 8 px de large, table Unicode facultative |
| `72 B5 4A 86` | PSF2 | jusqu'à 32 px de large, table Unicode UTF-8 facultative |
| `00 01 00 00`, `true` | TrueType | `glyf`/`loca`, glyphes composites (transformations F2Dot14) |
| `OTTO` | OpenType CFF | CFF 1, y compris les polices CID (FDSelect 0 et 3) |
| `ttcf` | collection | la première police de la collection |
| `wOFF`, `wOF2` | WOFF | refusé (`Unsupported`) |

Chaque table et chaque décalage est vérifié avant d'être lu. Les limites sont
fixes :

| Limite | Valeur |
| --- | --- |
| Taille d'un fichier | 16 Mio |
| Profondeur d'un glyphe composite | 8 |
| Pile et appels de sous-routines CFF | bornés |
| Arêtes par glyphe | 65 536 |
| Taille d'un glyphe | 1024 px de côté |

Un fichier tronqué ou incohérent est refusé avec `FontError::Corrupt` : il ne
provoque jamais de lecture hors du tampon.

### Taille et métriques

**La taille est une hauteur de ligne en pixels.** Elle est bornée entre
`FONT_MIN_SIZE` et `FONT_MAX_SIZE` (8 et 256), et entre 10 et 48 pour une police
système.

- **Police à contours.** La mise à l'échelle fait tenir l'ascendante plus la
  descendante de la police (tables `hhea`, à défaut `OS/2`) dans la taille
  demandée. La ligne de base s'en déduit.
- **Police PSF.** Elle est agrandie d'un facteur entier, le plus grand qui
  garde le glyphe dans la taille demandée.
- **Police intégrée.** Elle choisit la plus grande de ses tailles natives (32,
  24, 16) qui divise la taille demandée, sinon la plus grande qui y tient, puis
  l'agrandit d'un facteur entier. À 20 px, elle reste donc en 8×16 avec une
  ligne de 20 px.

`Canvas::LineHeight(scale, rôle)`, `Canvas::CharWidth(scale, rôle)` et
`Canvas::TextWidth(texte, scale, rôle)` rendent les métriques de la police
système en vigueur. **Un widget ne doit plus supposer 16 px de haut** : une
mise en page figée sur 16 px rognerait le texte d'une police plus haute.

### Rendu

Le rendu évite les flottants, parce que le noyau x86_64 est compilé sans SSE :
tout est en entiers à virgule fixe.

1. Les contours sont convertis en arêtes, en coordonnées 24.8.
2. Les courbes quadratiques (TrueType) et cubiques (CFF) sont découpées en
   segments, avec une tolérance de 0,2 px et au plus 64 segments par courbe.
3. Chaque pixel est échantillonné sur 16 sous-lignes, avec une couverture
   horizontale exacte et la règle d'enroulement non nul. Le résultat est une
   carte de couverture de 0 à 255.
4. `Canvas::DrawCoverageGlyph` dessine les pixels pleins par segments et
   mélange les pixels de bord avec la couleur du texte.

Un cache de 512 glyphes par police (adressage direct par point de code et
taille) évite de remplir à nouveau les mêmes contours.

Une police à contours à laquelle il manque un caractère (symbole, flèche,
trait de boîte) **se rabat sur la police intégrée** pour ce caractère. En mode
grille (rôle `Monospace`), tous les caractères avancent de la largeur de « M »,
pour que le terminal reste aligné.

Il n'y a ni hinting, ni crénage (`kern`/`GPOS`), ni mise en forme complexe
(`GSUB`, ligatures, écritures de droite à gauche).

## 3. Polices du système

### Rôles

| Rôle | Utilisé par | Réglage |
| --- | --- | --- |
| `FontRole::Interface` | widgets, fenêtres, barre des tâches, connexion | `font` |
| `FontRole::Monospace` | terminal, éditeur (`TerminalView`, `Canvas::SetFontRole`) | `font_mono` |

La taille (`font_size`, 16 par défaut) est commune aux deux rôles. Un widget
dessiné à l'échelle `scale` reçoit `taille × scale`.

### Désigner une police

| Désignation | Police |
| --- | --- |
| `builtin` | la police intégrée (Terminus) |
| `DejaVuSans.ttf` | une police embarquée de ce nom, sinon `/etc/aura/fonts/DejaVuSans.ttf` |
| `/chemin/absolu.otf` | ce fichier |

`IsValidFontSpec` refuse :

- les chemins relatifs, sauf un nom simple ;
- toute composante `..` ;
- tout caractère hors de `A-Z a-z 0-9 . _ + - /` ;
- toute désignation de plus de 95 octets.

Un réglage invalide relu depuis `/etc/aura/settings.json` redevient `builtin`.

### Changement à chaud

`SetSystemFont(rôle, désignation, taille)` procède ainsi :

1. Il charge la nouvelle police **hors verrou**.
2. En cas d'échec, il garde l'ancienne et rend l'erreur. Le service d'affichage
   journalise alors `police X ignoree : …`.
3. En cas de succès, il échange les polices sous un verrou tournant global,
   puis incrémente `FontGeneration()`.
4. Il détruit l'ancienne police **après** l'échange.

Tout tracé passe par une `FontLease`, qui prend ce verrou : aucun tracé ne
peut utiliser une police pendant sa destruction.

Le changement se propage sans redémarrage :

- le service d'affichage applique les polices au démarrage, puis à chaque
  modification de `font`, `font_mono` ou `font_size`, et redessine tout le
  bureau quand la génération change ;
- la boucle des applications (`app::Run`) surveille la même génération et
  appelle `OnSettingsChanged`. Les applications à widgets reconstruisent alors
  leur arbre avec les nouvelles métriques.

### Polices embarquées

Tout fichier `.ttf`, `.otf`, `.ttc`, `.psf`, `.psf.gz`, `.psfu` ou `.psfu.gz`
placé dans `userland/assets/fonts/` est inclus dans l'image du noyau :

1. `assets/embed_fonts.sh` génère, dans `build/bin/<arch>/generated/`, un
   fichier assembleur (`.incbin`) et la table `FONT_ASSETS`.
2. Le fichier n'est réécrit que si son contenu change.
3. Les noms sont validés comme une désignation.

La table stocke des pointeurs de début **et de fin**, et non une taille. Une
différence d'adresses exigerait un initialiseur dynamique, et le noyau n'exécute
pas `.init_array`.

Polices fournies, environ 1,5 Mio dans l'image :

| Fichier | Format | Licence |
| --- | --- | --- |
| `DejaVuSans.ttf` | TrueType | Bitstream Vera / DejaVu (`LICENSE-DejaVu.txt`) |
| `DejaVuSansMono.ttf` | TrueType, chasse fixe | idem |
| `LinBiolinum_R.otf` | OpenType CFF | GPL avec exception de police / OFL (`LICENSE-LinuxLibertine.txt`) |

Pour retirer une police embarquée, supprimer son fichier. Pour en installer une
sans recompiler, la copier dans `/etc/aura/fonts/` : elle apparaît dans les
Paramètres.

### Paramètres

Le chemin est Paramètres → Personnalisation → **Polices**.

- Deux colonnes, Interface et Terminal et éditeur, listent « Terminus
  (intégrée) », les polices embarquées et le contenu de `/etc/aura/fonts`.
- Une ligne de boutons choisit la taille : 12, 14, 16, 20 ou 24 px.

Le choix est enregistré dans `/etc/aura/settings.json` et appliqué aussitôt.

## 4. Tests

| Test | Vérifie |
| --- | --- |
| `gfx.table_unicode_de_la_police` | table triée, indices valides, CP437 à sa place, glyphes partagés, trois tailles alignées |
| `font.deflate_et_gzip` | blocs stockés, fixes et dynamiques ; CRC et taille gzip |
| `font.psf2_et_table_unicode` | PSF2, table UTF-8, glyphe absent |
| `font.psf1_compressee` | PSF1 compressée en gzip, table Unicode, glyphe partagé |
| `font.police_integree_trois_tailles` | choix 16 / 24 / 32 et facteur d'agrandissement |
| `font.remplissage_de_contours` | carrés, trou, demi-couverture, « r » et « : » de DejaVu Sans Mono |
| `font.truetype_dejavu` | `cmap` formats 4 et 12 (U+1F600), métriques, couverture, glyphe composite (é) |
| `font.opentype_cff_biolinum` | CFF, courbes cubiques, contour creux, tout l'ASCII sans erreur |
| `font.polices_corrompues` | troncatures et décalages hors bornes refusés sans faute |
| `font.designation_des_polices` | `IsValidFontSpec`, recherche embarquée puis `/etc/aura/fonts` |
| `font.police_systeme_dans_le_canevas` | changement de police, génération, métriques du canevas, rabattement |
| `font.parametres_de_police` | lecture et écriture de `font`, `font_mono`, `font_size`, valeurs invalides |

## 5. Limites connues

- Pas de hinting : les petites tailles (moins de 12 px) d'une police à
  contours sont floues. La police intégrée reste le meilleur choix pour une
  console dense.
- Pas de crénage ni de mise en forme complexe (voir §2, Rendu).
- WOFF, WOFF2, CFF2 et les polices variables (`fvar`) ne sont pas pris en
  charge. Une police variable est rendue dans son instance par défaut.
- PSF : 32 px de large au plus.
- Pas de gras ni d'italique synthétiques. Le style `Bold` des widgets redessine
  le texte décalé d'un pixel, quelle que soit la police.
- Quelques mises en page des applications ont des hauteurs fixes : à 24 px et
  au-delà, certains libellés sont rognés au lieu d'agrandir leur conteneur.
