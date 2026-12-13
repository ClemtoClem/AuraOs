# Audio et multimédia

## Vue d'ensemble

La pile audio d'AuraOS est séparée en deux couches :

```text
application / lecteur
        │
        ▼
userland/include/audio/       math, format, resampler, stream, sound, mixer, effects
        │  AudioPlay / AudioSetVolume
        ▼
kernel/src/audio/             façade audio + AC'97 + Intel HDA
kernel/src/dev/drivers/       virtio-sound (transport virtio)
        │
        ▼
contrôleur matériel ou paravirtualisé
```

Le noyau expose **un seul flux de sortie** : stéréo entrelacé, 16 bits,
48 kHz. C'est le format natif d'AC'97 et le plus simple à alimenter par un
mélangeur. Le mélangeur, le rééchantillonnage, les effets et les formats
multiples vivent dans le userland, où ils peuvent être testés sans matériel.

## Pilotes matériels

### Intel High Definition Audio (HDA)

`kernel/src/audio/hda.cpp` prend en charge les contrôleurs PCI de classe
`0x04/0x03`, notamment `intel-hda` de QEMU. Le pilote :

- mappe le BAR MMIO du contrôleur et active le maître de bus PCI ;
- réinitialise le contrôleur (`GCTL`) et attend la déclaration des codecs
  (`STATESTS`) ;
- met en place les anneaux **CORB/RIRB** (256 entrées) pour envoyer les verbes
  HDA et lire les réponses ;
- énumère les fonctions audio, les convertisseurs (widgets de type DAC), les
  pins de sortie et leurs listes de connexions ;
- choisit un chemin DAC → pin, configure les sélecteurs de connexion, active
  la sortie et l'EAPD ;
- règle le format du convertisseur (`0x0711` : 48 kHz, 16 bits, 2 canaux) et
  son *stream tag* ;
- programme le descripteur de flux (CBL, LVI, BDL, format) et attend la
  complétion DMA (`BCIS`) ;
- expose le volume via l'amplificateur de sortie du DAC.

QEMU :

```text
-audiodev sdl,id=auraaudio -device intel-hda -device hda-output,audiodev=auraaudio
```

### virtio-sound

`kernel/src/dev/drivers/virtio_sound.cpp` implémente le périphérique virtio
de type 25 (`virtio,device19` en hexadécimal) de la spécification 1.2 §5.14 :

- files `control` et `tx` du transport virtio existant ;
- requête `PCM_INFO` pour choisir un flux de sortie S16 à 48 kHz ;
- `SET_PARAMS`, `PREPARE`, `START` et `STOP` par la file de contrôle ;
- périodes PCM transportées par la file `tx`, avec en-tête
  `virtio_snd_pcm_xfer` et statut `virtio_snd_pcm_status` ;
- reprise automatique du flux après un `AudioStop` suivi d'un nouvel
  `AudioPlay`.

C'est le backend commun aux trois architectures émulées :

```text
# x86_64
-device virtio-sound-pci,audiodev=auraaudio

# AArch64 et RISC-V, machine virt
-device virtio-sound-device,audiodev=auraaudio
```

### AC'97

Le pilote historique reste disponible pour les machines plus anciennes et les
tests de non-régression (`kernel/src/audio/ac97.cpp`) :

- découverte PCI (classe `0x04/0x01` ou Intel 82801AA) ;
- BAR d'entrée-sortie NAM/NABM ;
- reset du codec, volume maître et PCM, VRA et fréquence 48 kHz ;
- tampon DMA et liste de descripteurs BDL ;
- `AudioPlay` bloquant par bloc.

QEMU :

```text
-audiodev sdl,id=auraaudio -device AC97,audiodev=auraaudio
```

### Priorité et sélection

`audio::Initialise()` sonde HDA, puis AC'97. virtio-sound s'enregistre auprès
de la façade depuis son pilote, après la mise en service de l'allocateur DMA.
La priorité est : **HDA (30) > virtio-sound (20) > AC'97 (10)**. Le nom du
contrôleur retenu est affiché au démarrage et exposé dans `AudioInfo::name`.

### Volume et contrôle

Deux appels système ont été ajoutés :

| Primitive | Effet |
| --- | --- |
| `AudioSetVolume(percent)` | règle le volume matériel (0..100), erreur `NotSupported` si le contrôleur ne le permet pas |
| `AudioGetVolume()` | relit le dernier volume appliqué |

AC'97 et HDA implémentent le réglage. virtio-sound ne dispose pas de contrôles
de volume dans la configuration QEMU par défaut : le gain reste alors
entièrement logiciel, dans le mélangeur.

## Bibliothèque userland

Les en-têtes sont dans `userland/include/audio/`, les implémentations dans
`userland/src/audio/`. Aucun ne dépend d'une bibliothèque standard hôte :
l'arithmétique est en virgule fixe pour rester identique sur x86_64, AArch64
et RISC-V sans unité flottante.

### `audio/math.hpp` — arithmétique audio

- saturation Q15, addition/soustraction/multiplication, division ;
- racine carrée entière, `log2`, logarithmes népérien et décimal, hypoténuse,
  exponentielle, puissance ;
- sinus, cosinus, tangente, arcsinus, arccosinus, arctangente et `atan2`
  (CORDIC), phases Q32 ;
- conversion note MIDI → fréquence en millihertz ;
- dB ↔ gain linéaire, panoramique equal-power, atténuation de distance ;
- oscillateurs sinus, carré, triangle, dent de scie et bruit xorshift ;
- enveloppe ADSR ;
- filtres biquad (passe-bas, passe-haut, passe-bande, coupe-bande) et un pôle.

### `audio/format.hpp` — formats et canaux

- `AudioSpec` : format, fréquence, canaux ;
- U8, S8, S16, S32 et F32 (F32 est converti par manipulation de bits, sans
  opération flottante) ;
- conversions de canaux mono, stéréo, quadri, 5.1 et 7.1 ;
- conversions de blocs complets et calculs de durée.

### `audio/resampler.hpp` — rééchantillonnage

- interpolation linéaire ;
- sinc fenêtré (Hann, 16 taps par défaut), coefficients Q15 précalculés ;
- conservation de l'historique entre blocs ;
- conversion de canaux intégrée ;
- `InputFramesFor` pour dimensionner un bloc de sortie.

### `audio/stream.hpp` — flux de conversion

`AudioStream` reprend le rôle de `SDL_AudioStream` : `Put` accepte des octets
dans un format source, `Get` rend des trames dans le format destination, avec
rééchantillonnage, conversion de canaux et de format. `Flush` vide
l'historique du filtre.

### `audio/sound.hpp` — données audio

`Sound` représente un son immuable, à la manière d'un `MIX_Audio` :

- chargement RIFF/WAVE PCM 8/16/24/32 bits et F32 ;
- conservation du format natif (fréquence et canaux d'origine) ;
- chargement depuis un tampon mémoire ou depuis le VFS ;
- génération de sinusoïdes et de silence ;
- durée et accès aux échantillons.

### `audio/mixer.hpp` — mélangeur multipiste

Le mélangeur s'inspire de SDL_mixer 3 :

- jusqu'à 32 pistes et 8 groupes ;
- `Sound` par piste, position, boucles, pause, reprise, arrêt avec fondu ;
- gain par piste, gain maître, panoramique, gains stéréo explicites ;
- position 3D simple (atténuation de distance et spatialisation stéréo) ;
- chaîne d'effets par piste et par groupe (4 effets) ;
- callbacks de fin de piste, de post-mix de piste, de groupe et de mélangeur ;
- rendu hors ligne (`Render`) ou vers le périphérique (`Pump`) ;
- API « canaux » : `PlayChannel`, `HaltChannel`, `FadeInChannel`,
  `SetChannelVolume`, `SetChannelPanning`, `SetChannelDistance`,
  `SetChannelFinished`.

Exemple minimal :

```cpp
aura::audio::Mixer mixer;
mixer.Configure({aura::audio::SampleFormat::S16, 48000, 2}, 16);
aura::audio::Sound* sound = aura::audio::Sound::LoadFile("/musique.wav");
if (mixer.OpenDevice()) {
    mixer.PlayChannel(0, *sound, 0, 20); // 20 ms de fondu d'entrée
}
// Dans la boucle de l'application :
mixer.Pump(512);
```

Le mélangeur ne crée pas de thread : `Pump` rend un bloc et l'envoie au
noyau. Une application l'appelle depuis `OnTick`, ou un service audio dédié
peut le faire à cadence fixe. Le lecteur multimédias utilise cette API depuis
la version actuelle.

### `audio/effects.hpp` — effets fournis

- `Echo` : ligne de retard circulaire avec feedback et mix sec/effet ;
- `Tremolo` : modulation sinusoïdale de l'amplitude ;
- `Distortion` : saturation avec mélange sec/effet ;
- `BiquadEffect` : filtre par canal, configurable à chaud.

Un effet est un simple callback `EffectProcess` ; une application peut donc
brancher son propre traitement sans modifier le mélangeur.

## Lecteur multimédias

`applications/media` conserve le décodeur WAV historique pour l'affichage des
métadonnées et utilise désormais `audio::Mixer` pour la lecture :

- chargement du WAV dans un `Sound` natif ;
- création d'une piste avec fondu d'entrée ;
- `Pump(512)` à chaque tour de boucle ;
- arrêt avec fondu de 30 ms ;
- détection de fin par `TrackPlaying`.

Les images BMP, le diaporama et le redimensionnement adaptatif sont inchangés.

## Tests

Tests noyau et userland ajoutés :

- `syscall.audio_pcm` : présence, format, volume, silence, arrêt ;
- `audio.mathematiques` : saturation, racine, trigonométrie, MIDI, dB,
  panoramique, ADSR ;
- `audio.formats_et_conversions` : U8/S16/S32/F32, mono/stéréo, durée ;
- `audio.reechantillonnage` : descente 48→24 kHz, montée 24→48 kHz en sinc ;
- `audio.flux_et_sons` : `AudioStream`, WAV PCM et sinusoïde ;
- `audio.mixeur_pistes_et_effets` : pistes, groupes, effets, fondu, callback ;
- `audio.sortie_materielle` : `Pump` vers le périphérique quand il existe.

Les tests s'exécutent sur les trois architectures :

- x86_64 : AC'97 (tests standard) et validations manuelles HDA/virtio-sound ;
- AArch64 et RISC-V : virtio-sound sur la machine `virt`.

`make test-all` passe sur x86_64, AArch64 et RISC-V 64.

## Limites connues

- **Pas de capture** : seuls les flux de sortie sont exposés. Les ADC et les
  entrées HDA/AC'97 ne sont pas configurés.
- **Pas de USB Audio Class** : le noyau n'a pas encore de pile hôte USB
  (xHCI/EHCI). UAC1/UAC2 est donc hors de portée pour l'instant.
- **Pas de Sound Blaster 16** : le support ISA nécessiterait un contrôleur DMA
  8237 et une allocation de canaux ISA ; HDA, virtio-sound et AC'97 couvrent
  les cibles actuelles.
- **Pas de codecs compressés** : FLAC, MP3, Vorbis, Opus et AAC demandent des
  décodeurs dédiés, ajoutés un par un avec leurs tests et leurs licences.
- **Un seul flux matériel** : le mélangeur additionne les pistes côté
  userland ; le noyau ne mélange pas plusieurs processus.
- **`Play` bloquant** : une application qui appelle `Pump` attend la fin du
  bloc DMA. Les blocs de 512 à 2048 trames gardent une latence faible et
  bornée.

## Extension

Pour ajouter un backend matériel :

1. implémenter `audio::detail::BackendOps` et enregistrer un
   `audio::detail::Backend` avec sa priorité ;
2. respecter le format de sortie S16 stéréo 48 kHz ;
3. appeler `PrepareForDevice` / `CompleteFromDevice` autour des transferts
   DMA ;
4. publier un nom lisible dans `Info::name` ;
5. ajouter un test de démarrage et, si possible, une validation avec
   `-audiodev wav` pour vérifier que le signal n'est pas silencieux.

Pour ajouter un format ou un codec, produire des trames S16 au format natif
dans un `Sound`, puis laisser le mélangeur rééchantillonner vers 48 kHz.
