# Bureau, compositeur et applications

Ce document décrit l'interface graphique d'AuraOS : le gestionnaire de
fenêtres, la composition par zones, les fonds d'écran, les paramètres partagés
et le cadre commun des applications (dispositions bureau et mobile).

## 1. Le bureau (`ui::Desktop`)

`userland/include/ui/desktop.hpp`, `userland/src/ui/desktop.cpp`, `window.cpp`.

### Barre des tâches

Une barre unique en bas de l'écran, semi-transparente sur le fond :

- au centre, le bouton **Démarrer** puis une tuile par application installée
  (dans l'ordre du registre `user_apps`). Une application ouverte porte un
  indicateur ; celle qui a le focus, un indicateur d'accent plus large ;
- un clic sur une tuile lance l'application, ramène sa fenêtre au premier plan,
  ou la réduit si elle avait déjà le focus ;
- à gauche, un résumé système (tâches, mémoire libre, jauge, périphériques) ;
- à droite, le voyant des services, l'heure et la date ; tout à droite, une
  fine zone « afficher le bureau » qui réduit ou restaure toutes les fenêtres.

### Menu Démarrer

Grille de toutes les applications, champ de recherche (la frappe filtre sur le
nom, l'identifiant et la description ; Entrée lance la sélection ; flèches pour
naviguer ; Échap ferme), profil et boutons Redémarrer / Éteindre.

### Fenêtres

- Barre de titre avec icône de l'application, titre, boutons réduire,
  agrandir/restaurer et fermer (rouge au survol).
- Coins arrondis antialiasés, ombre douce calculée seulement sur la couronne
  extérieure, bordure d'accent pour la fenêtre active.
- Déplacement par la barre de titre, redimensionnement par les quatre bords et
  les coins (le curseur change de forme), double-clic pour agrandir.
- **Ancrage** : glisser contre le bord haut agrandit, contre un bord latéral
  occupe la moitié de l'écran (aperçu translucide pendant le geste). Saisir une
  fenêtre agrandie la restaure à sa taille flottante sous le curseur.
- Pendant un redimensionnement, le compositeur étire l'ancienne surface ; la
  nouvelle taille n'est annoncée à l'application qu'au relâchement.

### Clavier

| Raccourci | Action |
|---|---|
| Super (seule) | ouvre ou ferme le menu Démarrer |
| Super + ↑ / ↓ | agrandit / restaure ou réduit |
| Super + ← / → | ancre à gauche / à droite |
| Super + D, Super + E | affiche le bureau, ouvre l'Explorateur |
| Alt + Tab | fenêtre suivante (réduites comprises) |
| Alt + F4 | ferme la fenêtre active |
| Ctrl + Alt + T | ouvre un terminal |

### Mode tablette

Le paramètre `mode` vaut `auto`, `desktop` ou `tablet`. En `auto`, un écran
étroit (moins de 720 px logiques) ou en portrait passe en tablette : fenêtres
plein écran, sans bouton agrandir ni déplacement, menu Démarrer pleine largeur.

## 2. Composition par zones

Le bureau tient lui-même la liste des zones modifiées (`gfx::Damage`, au plus
huit rectangles fusionnés). Chaque changement n'invalide que ce qu'il touche :

| Événement | Zone invalidée |
|---|---|
| déplacement de la souris | ancien et nouveau rectangle du curseur |
| survol d'un bouton de titre | barre de titre de la fenêtre |
| déplacement / redimensionnement | ancien et nouveau cadre (ombre comprise) |
| redessin d'une application (`AppDamage`) | zone cliente de sa fenêtre |
| minute qui change | zone de l'horloge |

`Desktop::Compose` redessine chaque zone sous un clip, puis le service
d'affichage ne présente que ces rectangles (`PresentRegion`). Sur un écran 4K,
bouger la souris recopie quelques milliers de pixels au lieu de 8 millions.

Le canevas applique le clip **avant** ses boucles : remplissages et mélanges
ligne par ligne, glyphes par segments, copie de surface en `memcpy` à
l'échelle 1 et par pas entier sinon.

## 3. Fonds d'écran (`gfx::wallpaper`)

Sept styles procéduraux calculés en entiers — `aurora`, `bloom`, `sunset`,
`ocean`, `forest`, `graphite`, `dawn` — avec une trame de Bayer qui supprime les
bandes sur un framebuffer 16 bits. Le paramètre `wallpaper` accepte aussi le
chemin absolu d'un BMP 24/32 bits, lu ligne par ligne et recadré pour couvrir
l'écran (Explorateur → *Fond d'écran* sur un `.bmp`). Le fond est calculé une
fois par changement de style ou de résolution, puis recopié par lignes.

## 4. Paramètres partagés (`config::Current`)

`/etc/aura/settings.json` est lu une fois. Tous les composants partagent un
cache : `config::Current()` en rend une copie, `config::Apply()` l'écrit, le
persiste et incrémente `config::Generation()`. Un composant qui veut réagir à
chaud compare deux entiers à chaque tour de boucle, au lieu de relire et
d'analyser le fichier chaque seconde comme le faisaient auparavant chaque
service et chaque application.

## 5. Cadre des applications

### Sessions (`app/application.hpp`)

Chaque lancement reçoit une session : contexte, **stockage propre** de 192 Kio
pour l'objet application — plusieurs instances d'une même application
coexistent sans partager d'état — et une surface prise dans un réservoir
commun de 24 Mio découpé en blocs de 256 Kio. La surface suit la taille de la
fenêtre : agrandir une fenêtre réserve une surface plus grande au lieu d'étirer
l'image ; si la mémoire graphique manque, l'application garde sa surface et le
compositeur l'agrandit.

`app::Run` traite tout le commun : décodage des entrées, redimensionnement,
fermeture, changement de paramètres, redessin différé. Une application se
déclare en une ligne :

```cpp
AURA_APPLICATION(calculator, "Calculatrice", "Description", "", CalculatorApplication);
```

### Base widgets (`app/widget_application.hpp`)

`app::WidgetApp<TailleArene>` porte l'arène, le `ui::Ui`, le thème et le cycle
de construction :

- `Build(root)` décrit l'interface ; `Compact()` indique la disposition
  **mobile** (zone cliente de moins de 640 px). Franchir ce seuil en
  redimensionnant la fenêtre reconstruit l'arbre dans l'autre disposition ;
- un changement de thème reconstruit l'arbre avec la nouvelle palette ;
- la construction se fait sous `ui::BuildScope`, verrou qui garantit que les
  widgets créés par `ui::factory::*` vont dans l'arène de la bonne application
  même quand plusieurs applications se construisent en parallèle ;
- `RequestRebuild()` diffère une reconstruction demandée depuis le rappel d'un
  widget jusqu'à la fin de la distribution de l'événement ;
- briques communes : `Toolbar()`, `Title()`, `Caption()`, `Card()`, `Fill()` et
  `Tool(glyphe, libellé, …)`, bouton qui n'affiche que son icône en mobile.

| Application | Bureau | Mobile |
|---|---|---|
| Paramètres | navigation latérale, cartes, galerie de fonds en 4 colonnes | onglets à icônes, une colonne, galerie en 2 colonnes |
| Explorateur | emplacements, colonnes Nom / Type / Taille | liste seule, lignes hautes, actions en icônes |
| Moniteur | cartes sur deux colonnes, tableau complet | une colonne, colonnes secondaires masquées |
| Calculatrice | pavé et historique côte à côte | pavé plein écran |
| Éditeur | gouttière de numéros, chemin complet | texte pleine largeur, nom court |
| Terminal, Multimédia | barres d'outils libellées | barres d'outils à icônes |

### Icônes (`ui/icons.hpp`)

Un seul jeu de pictogrammes vectoriels sert au dock, aux barres d'outils, aux
`IconButton` et aux applications ; `icons::DrawApp` dessine la tuile en dégradé
d'une application.

### Widgets (`ui/widgets/`)

Chaque widget est déclaré dans `userland/include/ui/widgets/<nom>.hpp` et
implémenté dans `userland/src/ui/widgets/<nom>.cpp` ; `ui/widgets/base.hpp`
porte les énumérations et la macro de builder communes, et `ui/widgets.hpp`
rassemble tout. Les aides de dessin internes sont dans
`userland/src/ui/widgets/draw.hpp`.
