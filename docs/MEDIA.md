# Audio et multimédia

## Ce qui fonctionne réellement

### Sortie audio — AC'97

Le noyau expose un flux stéréo 16 bits à 48 kHz via le contrôleur AC'97 de
QEMU (`kernel/src/audio/audio.cpp`) :

- découverte PCI (classe 0x04/0x01 ou Intel 82801AA) ;
- BAR d'entrée-sortie NAM/NABM ;
- tampon DMA et liste de descripteurs BDL ;
- volume, fréquence programmable, reset du codec ;
- `AudioPlay` bloquant par bloc (`aura::kernel::audio::Play`).

Le pilote est initialisé après l'allocateur DMA. `Play` attend la fin du bloc
DMA ; un lecteur avance donc par morceaux de quelques milliers de trames.

QEMU est lancé avec AC'97 :

```text
-audiodev sdl,id=auraaudio -device AC97,audiodev=auraaudio
```

`AUDIO_BACKEND` choisit le backend hôte (`sdl`, `pa`, `pipewire`, …). Les tests
automatisés utilisent `none` : le périphérique et le DMA sont exercés, mais le
son est jeté.

### WAV PCM

`userland/src/media/wav.cpp` décode :

- RIFF/WAVE PCM entier ;
- 8, 16, 24 et 32 bits ;
- mono et stéréo ;
- rééchantillonnage linéaire vers 48 kHz stéréo ;
- blocs `fmt `, `data`, `WAVE_FORMAT_EXTENSIBLE` PCM.

Le lecteur multimédia charge le fichier, affiche ses paramètres, propose
Lecture/Pause et envoie les trames au pilote audio par blocs.

### Images

Le lecteur conserve la visionneuse BMP, le diaporama et le redimensionnement
adaptatif de l'interface.

## Ce qui n'est pas implémenté

La demande initiale — « tous les formats audio et vidéo, en reprenant FFmpeg »
— n'est pas réalisable dans un noyau freestanding en une seule évolution :

- **MP3** : décodeur psychoacoustique complet (tables de Huffman, filtres
  polyphasés, IMDCT, synthèse) ;
- **Vorbis/Opus/FLAC/AAC** : analyse spectrale, fenêtres, codebooks, prédiction
  et gestion de flux Ogg/Matroska ;
- **H.264/HEVC/VP8/VP9/AV1** : prédiction, transformées, déblocking, gestion
  d'images de référence et de threads ;
- **MIDI** : synthèse et banques d'instruments, ce n'est pas un flux PCM direct ;
- **FFmpeg** : les sources présentes dans l'environnement représentent environ
  119 Mio et supposent libc, allocation dynamique, threads, arithmétique
  flottante et des décisions de portage par codec. Les copier telles quelles ne
  produirait pas un binaire AuraOS fonctionnel.

Le lecteur affiche donc explicitement « décodeur absent » pour les extensions
compressées. Il n'annonce plus `mp3`, `ogg`, `mp4`, `avi` ou `mkv` comme
formats pris en charge.

## Architecture d'extension

Le point d'entrée audio est volontairement étroit :

```cpp
bool audio::Play(const std::int16_t* pcm, std::uint32_t frames);
```

Un futur décodeur MP3/Vorbis/vidéo n'a qu'à produire des trames PCM 48 kHz
stéréo. Les décodeurs doivent être ajoutés un par un, avec leurs tests et leurs
contraintes de licence :

1. décodeur de conteneur/démuxeur ;
2. décodeur audio ou vidéo ;
3. conversion vers le format de sortie ;
4. intégration dans le registre de formats du lecteur ;
5. tests de fichiers de référence et de corruption.

Une intégration FFmpeg devrait être un **port sélectif** (par exemple un
décodeur MP3 ou un décodeur vidéo), pas une copie de la bibliothèque entière.

## Tests

- `syscall.audio_pcm` : présence AC'97, format 48 kHz stéréo 16 bits, envoi
  d'un bloc de silence et arrêt.
- `wav.pcm16_mono`, `wav.pcm8_stereo_et_invalides` : décodage PCM, conversion
  mono/stéréo et refus des fichiers invalides.
- `media.bmp_*`, `ui.*` : visionneuse et interface.

Vérification actuelle :

- x86_64 : **420/420** tests ;
- AArch64 : **394/394** tests ;
- RISC-V 64 : **394/394** tests.

AArch64 et RISC-V n'ont pas d'AC'97 dans leur machine `virt` ; le pilote audio
y est indisponible et le test vérifie proprement ce cas.
