# Éditeur

L'Éditeur (`applications/editor`) ouvre trois sortes de contenus dans des
onglets :

- **texte brut** et **code** (Aura Shell, C, C++), avec coloration syntaxique ;
- **documents mis en page** (texte stylisé, tableaux, images, table des
  matières, format de page), enregistrés en `.docdb` et exportables en PDF.

Autour de la zone d'édition : une barre de menus (**File**, **Edit**, **View**,
**Run**, **Help**), une barre d'outils propre au type d'onglet, une
arborescence de fichiers à droite, un terminal Aura intégré en bas et une barre
d'état.

```
┌ File  Edit  View  Run  Help ─────────────────────────── /tmp/essai.docdb ┐
│ essai.docdb ●  demo.aura  +                                              │
│ Enregistrer │ ↶ ↷ │ Normal▾ Police▾ 11▾ │ G I S B │ … │ Page  PDF          │
├──────────────────────────────────────────────────────┬───────────────────┤
│                                                      │ /                 │
│        page (zoom ajusté ou fixe)                    │ ▸ dev             │
│                                                      │ ▾ tmp             │
│                                                      │     essai.docdb   │
├──────────────────────────────────────────────────────┴───────────────────┤
│ Terminal Aura integre - F5 : executer, F6 : verifier, F1 : aide du mot … │
│ aura> 6 * 7                                                              │
├──────────────────────────────────────────────────────────────────────────┤
│ Modifie                          Page 1/1   14 mots   A4 portrait  129 % │
└──────────────────────────────────────────────────────────────────────────┘
```

## 1. Lancement

```aura
app.launch("editor")                    # écran d'accueil, arborescence sur /
app.launch("editor", "/tmp/demo.aura")  # ouvre (ou crée) le fichier
app.launch("editor", "/tmp/projet")     # ouvre le dossier comme projet
```

Un argument qui désigne un dossier devient la racine de l'arborescence. Un
fichier s'ouvre dans un onglet, et son dossier devient la racine. Un chemin
inexistant ouvre un onglet vide qui sera créé au premier enregistrement.
L'application se déclare pour les extensions `txt, md, aura, ash, sh, c, h,
cpp, hpp, cc, cxx, hh, inl, json, conf, log, docdb` : l'Explorateur l'utilise
pour ouvrir ces fichiers.

En mode compact (petit écran ou mobile), l'arborescence et le terminal sont
masqués au départ ; **View** les réaffiche.

## 2. Menus

| Menu     | Contenu |
| -------- | ------- |
| **File** | Nouveau fichier, nouveau document, ouvrir un fichier, ouvrir un dossier (projet), enregistrer, enregistrer sous, tout enregistrer, exporter en PDF, mise en page, titre du document, fermer l'onglet, actualiser l'arborescence |
| **Edit** | Annuler, rétablir, couper, copier, coller, tout sélectionner. Pour le code : indenter, désindenter, commenter, décommenter, basculer le commentaire ; pour un script Aura, les modèles de syntaxe (voir plus bas). Pour un document : insérer un tableau, une image, une table des matières, un saut de page ; ajouter ou supprimer des lignes et des colonnes de tableau |
| **View** | Langage de l'onglet (Texte, Aura Shell, C, C++), arborescence, terminal, numéros de ligne, zoom avant/arrière, zoom 100 %, ajuster à la largeur |
| **Run**  | Exécuter le fichier, exécuter la sélection, vérifier (analyse stricte), compiler en `.auc`, vider le terminal, aller au terminal, revenir à l'éditeur |
| **Help** | Raccourcis clavier, aide Aura Shell (sur le mot sous le curseur), guide du langage Aura, à propos |

Les menus s'ouvrent à la souris ou au clavier (`AltGr` + initiale, puis
flèches, `Entrée`, `Échap`). Une entrée sans objet est grisée, par exemple
**Exécuter** pour du C ou **Supprimer la ligne** hors d'un tableau.

## 3. Code et texte

L'éditeur de code (`ui::CodeEdit`) partage son moteur d'édition avec le
terminal et les champs de saisie (`ui::EditBuffer`). Il y ajoute :

- annulation et rétablissement (`Ctrl+Z`, `Ctrl+Y` ou `Ctrl+Maj+Z`), une étape
  par mot tapé ;
- indentation d'une sélection (`Tab`, `Maj+Tab`) ; après `Entrée`, la ligne
  garde le retrait de la précédente et gagne un niveau après `{`, `(`, `[`,
  `case x:` ou une ouverture de bloc Aura ;
- mise en commentaire et retrait des commentaires (`Ctrl+/`), avec la marque du
  langage : `#` pour Aura, `//` pour C et C++ ;
- numéros de ligne, ligne courante surlignée, défilement à la molette.

Le langage est déduit de l'extension et se change dans **View → Langage** ou
dans la liste de la barre d'outils.

| Langage | Extensions                          | Commentaire | Coloration                    |
| ------- | ----------------------------------- | ----------- | ----------------------------- |
| Texte   | autres                              | aucun       | aucune                        |
| Aura    | `.aura .ash .sh`                    | `#`         | celle du terminal             |
| C       | `.c .h`                             | `//`        | mots-clés C11/C23             |
| C++     | `.cpp .cc .cxx .hpp .hh .hxx .inl`  | `//`        | mots-clés C++23               |

La coloration C et C++ (`ui/code_syntax.hpp`) reconnaît les directives du
préprocesseur, les commentaires sur plusieurs lignes, les chaînes (y compris
brutes `R"(...)"`), les caractères, les nombres (hexadécimal, binaire,
suffixes, séparateur `'`), les types de base, les littéraux et les appels de
fonction.

### Écrire de l'Aura Shell

- **Coloration** : celle du terminal, y compris les types en position
  d'annotation (`let n: int32`, `-> text`, `: own Point`), les paramètres de
  template (`max<T: comparable>`), les attributs (`@text`) et les nombres
  (`0b101`, `1_000`, `6.02e23`).
- **Complétion** (`Ctrl+Espace`) : le moteur du terminal (`shell::Complete`),
  avec en plus les noms déclarés dans le fichier (`fn`, `class`, `enum`,
  `let`, `for`...). Après `:` ou `->`, il propose les types et les concepts ;
  après `@`, les attributs ; dans une chaîne, les chemins relatifs au dossier du
  fichier. Un seul candidat est inséré ; sinon, le préfixe commun est inséré et
  la barre d'état liste les choix.
- **Modèles** (**Edit → Modèle : ...**) : fonction typée, fonction template,
  classe template, classe RAII (`own`, `drop`), pointeurs `share`/`weak`, enum
  `@text`, nombres. Le modèle est inséré au curseur, avec l'indentation de la
  ligne courante.
- **Aide** : `F1` ouvre la fiche du mot sous le curseur (`@text`, `own`,
  `int8`, `comparable`...). Pour `objet.methode` sans fiche, `F1` cherche
  `methode`. **Help → Guide du langage Aura** ouvre le guide `syntaxe`, d'où l'on
  rejoint `types`, `templates`, `pointeurs`...

Un fichier de code est limité à 256 Kio. Un fichier qui contient des octets
nuls est refusé comme binaire.

## 4. Terminal intégré et exécution

Le panneau du bas est un `ui::TerminalView` relié au service de shell, comme
l'application Terminal : coloration, complétion, historique, `help()`.

- `F5` (**Run → Exécuter le fichier**) enregistre le script Aura puis lance
  `run("chemin")`. Un tampon jamais enregistré est envoyé tel quel.
- `Maj+F5` exécute la sélection, ou la ligne courante sans sélection.
- `F6` (**Run → Vérifier**) enregistre le script puis lance `compile("chemin")` :
  analyse stricte (types connus, mémoire, boucles, variables), rapport et IR,
  sans rien exécuter. Les diagnostics portent le nom du fichier et la ligne.
- `Maj+F6` (**Run → Compiler en .auc**) écrit `chemin.auc` à côté du script
  (`calc.aura` donne `calc.auc`), que `run("calc.auc")` exécute sans nouvelle
  analyse.
- La commande exécutée est recopiée dans le terminal avant son résultat.
  `answer` y reprend le dernier résultat (voir
  [`TERMINAL.md`](TERMINAL.md#answer)).
- L'arborescence est actualisée à la fin de chaque commande : un fichier créé
  par un script y apparaît.
- Le C et le C++ s'éditent mais ne s'exécutent pas : AuraOS n'a pas de
  compilateur. **Exécuter** l'indique dans la barre d'état.

## 5. Arborescence

Le panneau de droite (`editor::FileTree`) affiche le dossier racine :
dossiers d'abord, puis fichiers, triés sans tenir compte de la casse. Les
fichiers temporaires `.~enr` sont masqués.

- Un clic sur un dossier le déplie ou le replie ; un clic sur un fichier
  l'ouvre.
- Au clavier : flèches, `Début`, `Fin`, `Gauche` (replier ou remonter au
  parent), `Droite` (déplier), `Entrée`.
- Le dossier sélectionné sert de dossier par défaut pour **Enregistrer sous**
  et **Exporter en PDF**. Sans sélection, c'est la racine.
- L'arborescence garde les dossiers dépliés quand elle s'actualise.
- `Ctrl+Maj+E` affiche ou masque le panneau.

## 6. Documents

Un onglet de document (`editor::DocumentView`) affiche les pages sur un fond
gris, telles qu'elles seront imprimées : l'écran et l'export PDF lisent la
même mise en page (`doc::Layout`).

### Mise en forme

- Caractères : gras, italique, souligné, barré, police (sans empattement, avec
  empattement, chasse fixe), taille de 4 à 144 pt, couleur du texte,
  surlignage, effacement de la mise en forme. Sans sélection, le style
  s'applique au texte tapé ensuite.
- Paragraphes : Normal, Titre, Titre 1 à 3, Citation, Code ; alignement à
  gauche, centré, à droite, justifié ; listes à puces ou numérotées.
- `Entrée` après un titre repasse en Normal.

### Objets

- **Tableau** : nombre de lignes (1 à 50) et de colonnes (1 à 16) dans une
  boîte de dialogue ; la première ligne est un en-tête. `Tab` passe à la
  cellule suivante et ajoute une ligne après la dernière cellule ; `Maj+Tab`
  revient en arrière. Les boutons `+L +C -L -C` apparaissent quand le curseur
  est dans un tableau.
- **Image** : PNG (toutes profondeurs et palettes, transparence, non
  entrelacé), BMP 24 ou 32 bits, PPM et PGM binaires. Une image trop grande
  est réduite à la largeur utile.
- **Table des matières** : elle liste les titres 1 à 3 avec leur numéro de
  page, avec des points de conduite, et se recalcule à chaque mise en page.
- **Saut de page**.

### Mise en page

La boîte **Mise en page** choisit :

- le format : A4, A3, A5, Letter ou Legal ;
- l'orientation : portrait ou paysage ;
- les marges : préréglages Normales (25,4 mm), Étroites (12,7 mm) et Larges
  (38,1 mm), ou chaque marge par pas de 5 mm, de 0 à 80 mm.

### Affichage

- Le zoom ajuste la page à la largeur de la vue, sans dépasser 150 %. Le
  zoom peut aussi être fixé (`Ctrl+=`, `Ctrl+-`, `Ctrl+0`, ou `Ctrl+molette`).
- Un texte de moins de 8 pixels à l'écran est remplacé par un trait gris.
- Les glyphes viennent de DejaVu Sans, Linux Biolinum et DejaVu Sans Mono,
  mis à l'échelle pour occuper les largeurs des polices PDF standard
  (Helvetica, Times, Courier) qui placent les caractères.

### Édition

- Souris : clic, `Maj+clic`, double-clic (mot), glisser, molette.
- Clavier : flèches (`Ctrl` : mot), `Début`/`Fin` (`Ctrl` : document),
  `Page préc.`/`Page suiv.`, `Retour arrière` et `Suppr` (`Ctrl` : mot).
- Annulation : jusqu'à 100 étapes, une par mot tapé.

### Fichiers `.docdb` et PDF

- Un document s'enregistre toujours en `.docdb` : l'extension est ajoutée si
  elle manque. C'est le format de la bibliothèque apps-lib (application
  Scribe) : une base de données en un seul fichier (`VQDB`, version 1, CRC-32
  final), dont les tables `nodes`, `properties` et `resources` décrivent
  l'arbre du document. Un fichier écrit ici s'ouvre dans Scribe, et
  inversement, aux limites près (§8). Détails :
  [`userland/include/doc/docdb.hpp`](../userland/include/doc/docdb.hpp).
- **Exporter en PDF** (`Ctrl+P`) écrit un PDF 1.4 :
  - polices standard avec encodage WinAnsi, donc rien à embarquer ;
  - justification par l'opérateur `Tw` ;
  - images RVB avec masque de transparence ;
  - signets des titres 1 à 3.
- L'écriture passe par un fichier temporaire `.~enr` renommé à la fin : un
  enregistrement interrompu ne détruit pas l'original.

## 7. Raccourcis clavier

| Raccourci | Action |
| --------- | ------ |
| `Ctrl+N` / `Ctrl+Maj+N` | nouveau fichier / nouveau document |
| `Ctrl+O` / `Ctrl+Maj+O` | ouvrir un fichier / un dossier |
| `Ctrl+S` / `Ctrl+Maj+S` | enregistrer / enregistrer sous |
| `Ctrl+W`, `Ctrl+Tab`, `Ctrl+Page préc./suiv.` | fermer l'onglet, changer d'onglet |
| `Ctrl+Z` / `Ctrl+Y` | annuler / rétablir |
| `Ctrl+X` / `C` / `V` / `A` | couper, copier, coller, tout sélectionner |
| `Tab` / `Maj+Tab` | indenter / désindenter (code) ; cellule suivante / précédente (tableau) |
| `Ctrl+/` | commenter ou décommenter (code) |
| `Ctrl+B` / `I` / `U` | gras, italique, souligné (document) |
| `Ctrl+L` / `E` / `R` / `J` | aligner à gauche, centrer, à droite, justifier |
| `Ctrl+P` | exporter en PDF |
| `F5` / `Maj+F5` | exécuter le script / la sélection |
| `F6` / `Maj+F6` | vérifier le script / le compiler en `.auc` |
| `Ctrl+Espace` | compléter (script Aura) |
| `F1` | aide Aura Shell (mot sous le curseur) |
| ``Ctrl+` `` / `Ctrl+Maj+E` | terminal / arborescence |
| `Ctrl+=`, `Ctrl+-`, `Ctrl+0` | zoom |
| `AltGr+F/E/V/R/H` | ouvrir un menu |

## 8. Limites

- Le C et le C++ ne s'exécutent pas : il n'y a pas de compilateur.
- Images : PNG, BMP et PPM/PGM seulement. Les PNG entrelacés sont refusés et
  les CRC des blocs PNG ne sont pas vérifiés.
- Une cellule de tableau contient un seul paragraphe, et les colonnes ont des
  largeurs égales.
- Le PDF n'utilise que les polices standard en WinAnsi. Un caractère hors de
  ce jeu devient `?`.
- À l'écran, les glyphes DejaVu sont placés aux largeurs Helvetica : quelques
  majuscules paraissent un peu espacées.
- Le chargeur `.docdb` ignore ce que l'éditeur ne sait pas représenter :
  formes, groupes, en-têtes et pieds de page, ressources PNG de Scribe
  (`assets`).
- L'annulation garde 100 étapes et au plus 24 Mio d'instantanés.

## 9. Code

| Fichier | Rôle |
| ------- | ---- |
| `applications/editor/src/app.cpp` | onglets, fichiers, commandes, raccourcis, terminal |
| `applications/editor/src/chrome.cpp` | menus, onglets, barre d'outils, barre d'état, accueil |
| `applications/editor/src/dialogs.cpp` | saisie de chemin, mise en page, tableau, confirmation |
| `applications/editor/src/doc_view.cpp` | widget du document : édition, annulation, dessin |
| `applications/editor/src/file_tree.cpp` | arborescence |
| `applications/editor/src/files.cpp` | lecture et écriture par blocs de 64 Kio, chemins |
| `userland/src/ui/code_syntax.cpp` | coloration C/C++, commentaires, indentation |
| `userland/src/doc/` | modèle, métriques, mise en page, `.docdb`, PDF, images |

Tests de démarrage :

- `editor.*` dans `userland/tests/test_editor.cpp` : modèle, mise en page,
  `.docdb` (y compris un fichier produit par Scribe), PDF, images ;
- `editor_app.*` dans `applications/editor/tests/` : chemins, saisie et
  annulation, tableaux, format de page, rendu, taille de police par défaut.
