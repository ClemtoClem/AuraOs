# Affichage : sorties, pilotes et configuration

AuraOS suit le modèle de KMS (Linux) : le noyau décrit des **sorties**
(connecteurs) et applique une configuration ; le **serveur d'affichage** du
userland décide de cette configuration à partir des réglages.

## 1. Sorties

`kernel/include/gfx/output.hpp`

| Élément | Contenu |
|---|---|
| Nom | `HDMI-A-1`, `HDMI-C-1` (mini), `HDMI-D-1` (micro), `DP-1`, `eDP-1`, `VGA-1`, `DVI-D-1`, `Virtual-1`… |
| Type | `ConnectorType` : VGA, DVI, HDMI A/C/D, DisplayPort, Mini DisplayPort, eDP, USB‑C (DP Alt Mode / Thunderbolt), virtuelle |
| État | connectée, active, mode courant, position dans la surface, rotation |
| EDID | fabricant (code PNP), nom du moniteur, taille physique, modes (résolution + fréquence), récepteur HDMI |

L'analyseur EDID (`ParseEdid`) lit le bloc de base (descripteurs détaillés,
synchronisations établies et standard, nom du moniteur) et les extensions
CEA‑861 (codes VIC, bloc fournisseur HDMI `00-0C-03`). Le premier descripteur
détaillé est le mode préféré.

Les pilotes enregistrent un `OutputController` ; le registre attribue les noms
et tient un compteur de **génération**, incrémenté à chaque branchement,
débranchement, nouvelle taille préférée ou reconfiguration.

## 2. Pilotes

| Pilote | Matériel | Sorties | Remarques |
|---|---|---|---|
| `virtio-gpu` | QEMU `virtio-vga`, `virtio-gpu-pci`, `virtio-gpu-device` (ARM, RISC‑V) | `Virtual-1..4` | EDID par `GET_EDID`, taille préférée = taille de la fenêtre hôte, suivi des redimensionnements (`VIRTIO_GPU_EVENT_DISPLAY`), multi‑écran étendu ou miroir |
| `bochs-vga` | carte VGA standard QEMU/Bochs (PCI `1234:1111`) | `VGA-1` | EDID lu dans le BAR 2, changement de mode par VBE |

Le pilote virtio-gpu crée une ressource 2D couvrant toutes les sorties actives,
adossée à une réserve contiguë de l'image noyau (1920×1200 pixels au plus au
total), et affecte à chaque sortie son rectangle. Chaque zone présentée est
recopiée vers l'hôte (`TRANSFER_TO_HOST_2D` + `RESOURCE_FLUSH`).

**HDMI, DisplayPort, eDP, USB‑C.** Le modèle (types de connecteurs, noms,
détection HDMI par l'EDID) est en place. Ces sorties existent sur des moteurs
d'affichage propres à chaque GPU (Intel, AMD, NVIDIA, VideoCore…). Aucun de ces
moteurs n'est émulé par QEMU, et aucun de leurs pilotes n'est encore écrit.
Un tel pilote n'aura qu'à implémenter `OutputController`.

## 3. Plans : échelle et rotation

Le `gfx::Framebuffer` reçoit des **plans** : une région de l'image logique
composée par le userland, affichée dans la zone d'une sortie, mise à
l'échelle et tournée (0°, 90°, 180°, 270°). Sans plan, l'image unique est
agrandie sur toute la surface en conservant ses proportions.

## 4. Configuration du serveur d'affichage

`userland/include/service/display_config.hpp` — une fonction pure, testée
(`test_display.cpp`), transforme « sorties + réglages » en configuration
noyau, taille du bureau et rectangles des écrans.

| Réglage (`/etc/aura/settings.json`) | Valeurs | Effet |
|---|---|---|
| `display_output` | `auto`, `primary`, nom de sortie | sortie à laquelle s'appliquent mode, échelle, rotation, position |
| `display_mode` | `preferred`, `1920x1080`, `1920x1080@60`, `1920x1080@59.94` | définition et fréquence (la plus proche disponible) |
| `display_scale` | `auto`, `1`, `1.25`, `1.5`, `2`… | facteur HiDPI ; `auto` le déduit de la densité (EDID) |
| `display_rotation` | `normal`, `right`, `inverted`, `left` | orientation |
| `display_layout` | `extend`, `mirror`, `single` | bureau étendu, dupliqué, ou écran principal seul |
| `display_primary` | `auto`, nom de sortie | écran qui porte la barre des tâches (`auto` : eDP, sinon le premier) |
| `display_position` | `right`, `left`, `above`, `below` | place de la sortie réglée par rapport à l'écran principal |

Les mêmes réglages sont proposés dans **Paramètres → Affichage**, avec la liste
des sorties détectées (connecteur, moniteur, mode courant, taille physique,
HDMI) et les modes annoncés par chaque écran.

Le serveur d'affichage reconfigure quand la génération des sorties change
(fenêtre hôte redimensionnée, écran branché) ou quand un réglage d'affichage
change. Si la configuration demandée est refusée (surface trop grande, mode
inconnu), il applique l'écran principal seul à son mode préféré.

Le bureau devient multi‑écran : barre des tâches et menu Démarrer sur l'écran
principal, agrandissement et ancrage dans l'écran qui contient la fenêtre,
fond d'écran cadré pour chaque écran. Un écran portrait passe le bureau en
mode tablette (`mode = auto`).

## 5. Essayer dans QEMU

```text
make run                    # virtio-gpu : suit la taille de la fenêtre
make run OUTPUTS=2          # deux sorties, deux fenêtres (bureau étendu)
make run GPU=vga            # carte VGA standard : sortie VGA-1
```

Redimensionner la fenêtre QEMU change la taille préférée de `Virtual-1` : le
bureau s'y redispose en quelques centaines de millisecondes. Une seconde
sortie n'est connectée que lorsque l'interface hôte l'ouvre (SDL ou GTK) :
sans fenêtre (`-display none`, `make test`), seule `Virtual-1` est active.
