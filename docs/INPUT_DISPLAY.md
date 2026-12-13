# Entrées clavier/souris et affichage adaptatif

## 1. Partage des rôles : le noyau rapporte, le userland interprète

Le noyau ne fournit que l'interface matérielle. Ses pilotes décodent leur
protocole (octets PS/2, préfixes `E0`/`E1`, paquets IntelliMouse) et publient
des **événements bruts** `aura::kernel::input::RawEvent` (`kernel/include/input/raw.hpp`) :

| Forme | Champs | Sens |
|---|---|---|
| `RawKind::Key` | `scancode`, `pressed` | Touche **physique** (numérotation USB HID) appuyée ou relâchée. |
| `RawKind::Pointer` | `dx`, `dy`, `wheel`, `buttons` | Déplacement relatif, crans de molette (positifs vers le haut), état des boutons. |
| `RawKind::Absolute` | `x`, `y` (0..65535), `buttons`, `pressure`, `contacts` | Position absolue normalisée : tablette, stylet, écran ou pavé tactile. |
| `RawKind::Gamepad` | `control`, `pressed` ou `value` | Bouton ou axe de manette (disposition Xbox, axes normalisés). |

Chaque enregistrement porte sa **source** (`InputSource`) : clavier, souris,
pavé tactile, écran tactile, stylet de tablette graphique, pointeur absolu
(tablette de QEMU) ou manette. Le pilote virtio-input l'identifie à partir des
capacités déclarées par le périphérique, avec les mêmes règles qu'udev :

| Capacités | Source |
|---|---|
| `BTN_GAMEPAD` ou `BTN_JOYSTICK` | manette |
| `BTN_TOOL_PEN` / `BTN_STYLUS` + axes absolus | stylet de tablette graphique |
| axes absolus + `BTN_LEFT`, sans multipoint ni `INPUT_PROP_DIRECT` | pointeur absolu |
| contact (`BTN_TOUCH`, `ABS_MT_*`) + `INPUT_PROP_DIRECT` | écran tactile |
| contact + `BTN_TOOL_FINGER`, sans `DIRECT` | pavé tactile |
| `REL_X`/`REL_Y` + `BTN_LEFT` | souris |
| touches alphanumériques | clavier |

Pilotes : PS/2 (clavier, souris IntelliMouse) sur PC ; **virtio-input**
(clavier, souris, tablette, multipoint, manette transmise par l'hôte) sur les
trois architectures. Les files virtio sont relevées à chaque lecture de la file
d'entrée par le userland (`input::RegisterPoller`).

Le noyau ne connaît ni touche logique, ni modificateur, ni répétition, ni
position absolue du curseur, ni disposition : une file bornée (`EventQueue`,
128 entrées, pertes comptées) relie les interruptions au syscall `InputPoll`.
Ajouter un pilote (USB HID, virtio-input) revient à produire ces deux formes.

Tout le reste est construit par le **gestionnaire d'entrée** du userland,
`aura::input::Manager` (`userland/include/input/manager.hpp`), seul endroit du
système qui donne un sens aux événements :

- modificateurs et verrous (Maj, Ctrl, Alt, AltGr, Super, Verr Maj, Verr Num —
  ce dernier actif au démarrage, comme sur un PC) ;
- détection de la répétition automatique ;
- disposition du clavier (`KeyboardLayout`, voir §2) ;
- texte Unicode, filtré pour les raccourcis (Ctrl, Super, Alt seul) ;
- position absolue du curseur, **bornée à l'écran logique** publié par le
  compositeur (`input::PublishScreenBounds`) ;
- transitions de boutons, une par bouton, et molette.

Selon la source :

- **pointeur absolu, stylet, écran tactile** : la position désigne directement
  un point de l'écran (aucune accélération), ramenée dans le bureau s'il est
  tourné ; la pression du stylet est transmise (`ui::Event::pressure`) ;
- **pavé tactile** : un doigt déplace le curseur, deux doigts font défiler, une
  tape brève vaut un clic ;
- **manette** : le stick gauche déplace le curseur (vitesse progressive, zone
  morte), le stick droit fait défiler, A et B cliquent, la croix donne les
  flèches, Y valide, Back échappe, Start ouvre le menu Démarrer.

Il produit directement des `ui::Event` (qui portent leur `source`), le
vocabulaire du compositeur et des applications. Le service d'entrée lit la file du noyau, confie chaque
enregistrement au gestionnaire, fusionne les déplacements consécutifs (au plus
une position par lot) et transmet le reste au compositeur sans perte.

Une touche qui produit un caractère donne **deux** événements : `KeyDown`
(touche logique, utile aux raccourcis) puis `Text` (le caractère). Les widgets
de saisie n'insèrent du texte qu'à partir de `Text` : c'est la seule source.
Cette séparation est celle de SDL : un raccourci reste utilisable même si la
touche produit un caractère différent selon la disposition.

## 2. Disposition AZERTY étendue

La couche `aura::input::KeyboardLayout` gère :

- les lettres AZERTY (`A` physique → `q`, `Q` physique → `a`, etc.) ;
- les chiffres et symboles de la rangée supérieure (`& é " ' ( - è _ ç à`) ;
- les touches de ponctuation déplacées (`M` physique → `,`/`?`, etc.) ;
- Shift et CapsLock ;
- AltGr (`€`, `©`, `æ`, `œ`, ponctuation supplémentaire) ;
- le pavé numérique avec et sans Verr Num ;
- les touches mortes `^`, `¨`, `` ` ``, `~`, `´` et leur composition avec les
  voyelles (`ê`, `ü`, `à`, `ñ`…) ;
- `Alt + pavé numérique` : composition décimale d'un point de code Unicode,
  validée au relâchement d'Alt (`Alt + 6 + 5` → `A`).

La disposition QWERTY reste disponible et utilise les mêmes couches.

## 3. Souris PS/2

Le pilote PS/2 :

- active le protocole IntelliMouse (200/100/80) et lit l'identifiant pour
  savoir si la molette est présente ;
- accepte les paquets de 3 ou 4 octets et gère les déplacements signés sur
  9 bits ;
- publie un `RawEvent::Pointer` par paquet (déplacement, molette, boutons).

Position, bornes de l'écran et transitions de boutons sont calculées par le
gestionnaire d'entrée : le curseur ne peut plus « sortir » de l'écran, et un
changement de résolution conserve sa position relative.

Sous QEMU, la tablette virtio (`virtio-tablet`, ajoutée par le Makefile) est
préférable à la souris PS/2. Une souris relative non capturée oblige QEMU à
convertir les mouvements de l'hôte en sauts de plusieurs dizaines de pixels.
La tablette transmet la position exacte du pointeur de l'hôte : le curseur
suit au pixel près, sans capture.

## 4. Affichage adaptatif

Les sorties, les pilotes graphiques (virtio-gpu, VGA) et la configuration
(résolution, fréquence, échelle, rotation, multi-écran) sont décrits dans
[`DISPLAY.md`](DISPLAY.md). Ce qui suit concerne le framebuffer du chargeur,
utilisé quand aucun contrôleur de sorties n'est présent.

### Résolution logique

`gfx::LayoutFor` calcule un espace logique plafonné à 1920×1080, en conservant
le rapport d'aspect physique. Le compositeur dessine dans cet espace ; le noyau
présente l'image à la résolution native avec letterboxing.

### Changement de mode

Sur la carte VGA standard de QEMU (x86_64), `HAL::Display` programme Bochs VBE.
La commande shell :

```text
display.mode(1280, 720)
```

appelle le syscall `DisplaySetMode`, qui reprogramme le contrôleur et met à
jour `DisplayInfo`. Le service d'affichage relit la résolution toutes les
500 ms ; s'il constate un changement :

1. il recalcule `DisplayLayout` ;
2. il redimensionne le canevas logique ;
3. `Desktop::Resize` replace et redimensionne les fenêtres ;
4. il marque toute la surface comme endommagée et présente l'image complète.

Les architectures sans mode programmable (AArch64, RISC-V `virt`) rendent
`NotSupported` : le framebuffer reste celui du firmware, mais la mise à
l'échelle logique continue de fonctionner.

### Limite importante

Avec `-vga std` et SDL, QEMU ne transmet pas la taille de la fenêtre hôte au
guest. Le guest peut donc **changer sa résolution** (et la fenêtre QEMU s'y
adapte), mais ne peut pas lire automatiquement la taille choisie par
l'utilisateur. Un vrai suivi de la fenêtre hôte demanderait `virtio-gpu` et son
protocole de contrôle. La commande `display.mode` est le chemin explicite
disponible aujourd'hui.

## 5. Tests

- `input.file_bornee`, `input.paquet_pointeur` : file d'événements bruts.
- `keyboard.gestionnaire_texte_et_raccourcis`, `keyboard.gestionnaire_pointeur` :
  modificateurs, répétition, texte filtré, curseur borné, transitions.
- `keyboard.*` : AZERTY, Shift/Caps, AltGr, touches mortes, pavé numérique,
  Alt Unicode, QWERTY et noms de touches.
- `gfx.changement_de_mode` : programmation Bochs VBE et restauration.
- `ui.redimensionnement_du_bureau` : `Desktop::Resize` replace les fenêtres.
- `ui` : saisie UTF-8 et curseur.

Vérification :

- x86_64 : **405/405** tests ;
- AArch64 : **379/379** tests ;
- RISC-V 64 : **379/379** tests.
