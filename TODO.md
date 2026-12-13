# TODO — AuraOS 0.2 vers un système complet

> Plan de travail structuré comme une revue DevOps senior en C++.
> Chaque tâche a un **critère d'acceptation exécutable** ; une tâche sans test
> ne passe pas en revue. Les branches de travail sont `dev/kernel` et
> `dev/userland` ; toute modification qui touche les deux frontières est
> d'abord commitée sur `dev/kernel`, puis fusionnée dans `dev/userland`.
> Chaque application a sa branche `dev/app-<nom>` : terminal, monitor,
> explorer, editor, media, settings. Une application terminée est fusionnée
> dans `dev/userland` après `make test-all`.

## Convention

| Marque | Sens |
| --- | --- |
| `[x]` | livré et testé au démarrage |
| `[ ]` | à faire |
| `[~]` | partiellement livré, limite documentée |
| **P0** | bloque la fiabilité ou la sécurité |
| **P1** | nécessaire à un usage quotidien |
| **P2** | confort, écosystème, performance |

**Definition of Done commune**

1. Le code compile sur `x86_64`, `aarch64` et `riscv64`.
2. Aucune exception, `-fno-exceptions` conservé ; les erreurs sont des valeurs.
3. Aucune allocation non bornée dans un chemin d'interruption, de rendu ou de
   panique.
4. Un test `REGISTER_TEST` couvre le comportement nominal et au moins un cas
   d'erreur.
5. `make test-all` passe, puis le commit est poussé sur la bonne branche.
6. Le README ou ce fichier est mis à jour si un contrat change.

---

## 1. P0 — Fiabilité du noyau

- [x] **1.1 Verrou de console**
  - [x] Un `IrqSpinlock` autour de `kernel::Console::Print/Printf/Status`.
  - [x] Les sorties concurrentes des services ne corrompent plus l'analyseur
        ANSI ni les cellules VGA ; l'interdiction de réentrance est documentée
        dans le module.
  - [ ] Test automatisé : deux fils impriment 1 000 lignes, aucune ligne
        entrelacée au niveau caractère (vérifié manuellement en QEMU avec
        display+shell+input).

- [~] **1.2 Garde de pile par fil**
  - [x] Piles de service portées à 256 Kio après un dépassement observé à 64 Kio
        (le débordement silencieux est la cause du test flaky corrigé).
  - [ ] Une page non mappée sous chaque pile de fil.
  - [ ] `HAL::Thread::CreateContext` place la pile juste au-dessus.
  - [ ] Test : un fil récursif infini provoque une faute de page nommée, pas une
        corruption silencieuse.

- [ ] **1.3 Ordonnanceur bloquant**
  - [ ] `Block()` / `Wake()` / `SleepTicks()` réels, états `Blocked` et
        `Sleeping` utilisés par la politique.
  - [ ] Idle n'est élu que lorsque la file est vide, sans famine des services.
  - [ ] `sys::SleepMs` n'est plus une attente active.
  - [ ] Test : trois fils alternent sommeil et réveil, l'ordre est vérifié.

- [ ] **1.4 SMP déterministe**
  - [ ] Rejouer `make test-all` 20 fois sans échec (script `tools/repeat-tests.sh`).
  - [ ] Bannir les attentes par temporisation dans les tests ; utiliser des
        barrières ou des compteurs atomiques.
  - [ ] Couvrir `SpawnOn`, `Exit`, `Reap` et IPI sous contention.

- [ ] **1.5 Console d'urgence**
  - [ ] Sortie série directe (sans allocation, sans verrou) pour les paniques.
  - [ ] Tampon de panique circulaire lisible après redémarrage.
  - [ ] Test : panique volontaire en mode test, journal marqué `PANIC-TEST`.

## 2. P0 — Ring 3 et processus réels

- [ ] **2.1 Espaces d'adressage utilisateur**
  - [ ] `AddressSpace` par processus, racine de tables séparée.
  - [ ] Régions `UserText/UserData/UserStack/Guard`.
  - [ ] Copie contrôlée des arguments depuis l'espace noyau.
  - [ ] Test : deux processus écrivent la même adresse virtuelle sans se voir.

- [ ] **2.2 Entrée en Ring 3 / EL0 / U-mode**
  - [ ] `syscall` (x86_64), `svc` (AArch64), `ecall` (RISC-V).
  - [ ] Sauvegarde/restauration complète des registres, changement de pile.
  - [ ] `sys::Invoke` devient le handler unique, sans changement d'ABI.
  - [ ] Test : un programme utilisateur appelle `Version`, `UptimeMs`, puis
        provoque une faute et est tué sans emporter le noyau.

- [ ] **2.3 Chargement ELF**
  - [ ] Vérification bornée des en-têtes et segments.
  - [ ] `exec` d'un binaire depuis le VFS (ou mémoire partagée).
  - [ ] `init` lance `display`, `shell`, `input`, `device`.
  - [ ] Test : ELF minimal en mémoire, mauvais magic refusé, mauvais segment
        refusé.

- [ ] **2.4 Capacités et isolation**
  - [ ] Chaque processus reçoit une liste de handles (framebuffer, entrée,
        VFS) au lieu d'un accès global.
  - [x] `ProcessStop` refuse le PID nul et le PID 1 (`init`).
  - [ ] Test : un service sans capacité framebuffer ne peut pas présenter.

## 3. P1 — Système de fichiers et persistance

- [ ] **3.1 Cache de blocs**
  - [ ] Politique LRU bornée, écriture différée contrôlée.
  - [ ] Test : écriture/lecture de 10 000 blocs, cohérence et compteurs.

- [ ] **3.2 Pilote FAT32**
  - [ ] Lecture des répertoires, noms longs, clusters libres.
  - [ ] `stat`, `open`, `readdir`, `create`, `write`, `truncate`.
  - [ ] Test sur une image FAT32 de référence, montage en lecture puis en
        écriture.

- [ ] **3.3 Image disque de démarrage**
  - [ ] Le Makefile assemble une image avec `/bin`, `/etc`, `/home`.
  - [ ] Le noyau monte cette image sur `/` ou `/sysroot`.
  - [ ] Test : `make run` démarre sur une image préparée, pas seulement tmpfs.

- [ ] **3.4 Journal de fichiers**
  - [ ] Journaliser les métadonnées avant écriture.
  - [ ] Rejouer un journal interrompu.
  - [ ] Test : coupure simulée entre deux écritures, image cohérente.

## 4. P1 — Bureau et expérience utilisateur

- [x] **4.0 Bibliothèque de widgets C++ et factories**
  - [x] Tous les widgets SDL-UI portés en classes `ui::Widget`.
  - [x] Chaque widget expose un `Builder` dérivé de `ui::Builder`.
  - [x] `ApplyStyle`/`Build` virtuels et `Configure(fn)` pour les factories
        applicatives.
  - [x] `ui.builders_tous_les_widgets` : static_assert sur les 46 builders,
        construction et dessin d'un échantillon.
  - [ ] Backends réels pour `Image`/`ImageView` (décodeur), `DocView` et
        coloration syntaxique de `CodeEdit`.

- [x] **4.0 bis Affichage adaptatif et écran de démarrage**
  - [x] Espace logique plafonné à 1920x1080, rapport d'aspect conservé.
  - [x] `PresentScaled` : lettrage centre et mise à l'échelle vers 800x600,
        1080p ou 4K.
  - [x] Souris ramenée des pixels physiques vers l'espace logique.
  - [x] Splash noyau AuraOS avec progression et nom de l'OS.
  - [x] Tests `ui.adaptation_4k`, `gfx.splash_4k`, `gfx.surface_lineaire`.
  - [ ] Validation sur un vrai framebuffer HDMI 4K (QEMU/VBE plafonne le mode ;
        le calcul et la présentation sont testés synthétiquement).

- [x] **4.0 ter Init de type supervisor**
  - [x] Unités JSON et syntaxe script dans `/etc/aura/supervisor`.
  - [x] Cibles, `requires`/`wants`/`after`, politique de redémarrage.
  - [x] `init` démarre `default.target` et surveille les processus.
  - [x] Commandes `service.*` dans Aura Shell.
  - [x] Tests `supervisor.*` : ordre, échec requis, `wants` non bloquant,
        redémarrage, formats JSON et script.
  - [ ] Relations `Before`/`After` complètes entre unités déjà demandées.
  - [ ] Arrêt en cascade des dépendants lors d'un `stop`.

- [ ] **4.1 Gestionnaire de fenêtres**
  - [ ] Plusieurs fenêtres, focus clavier, z-order, redimensionnement.
  - [ ] Boutons réduire/maximiser/fermer, restauration par taskbar.
  - [ ] Test : trois fenêtres, clic, clavier, drag, resize, capture déterministe.

- [x] **4.2 Applications — fondations**
  - [x] Répertoire `applications/<nom>` avec Makefile indépendant.
  - [x] Makefile racine : découverte, compilation par architecture et lien
        `--whole-archive` des descripteurs.
  - [x] Registre `user_apps`, sessions, `Context`, surfaces et fenêtres
        composites (`AppOpen`/`AppDamage`/`AppClose`/`AppEvent`).
  - [x] Redimensionnement natif de la surface cliente.
  - [x] Presse-papiers commun et tests `app.*`.

- [x] **4.2 bis Application Terminal** (`dev/app-terminal`)
  - [x] Makefile propre à `applications/terminal`.
  - [x] Terminal applicatif avec shell Aura et réponse aux commandes.
  - [x] Barres de défilement verticale et horizontale, molette, PageUp/PageDown.
  - [x] Retour à la ligne activable depuis le menu Parametres.
  - [x] Copie intégrale (`Ctrl+Maj+C`) et collage (`Ctrl+Maj+V`).
  - [x] Tests `app.terminal_retour_ligne_et_copie`,
        `app.terminal_barres_defilement`, `app.presse_papiers`.
  - [ ] Sélection partielle du texte à la souris.

- [x] **4.2 ter Application Moniteur système** (`dev/app-monitor`)
  - [x] Onglets Ressources et Processus.
  - [x] Graphes par cœur : interruptions par intervalle et commutations.
  - [x] Mémoire libre/utilisée, uptime, état des cœurs.
  - [x] GPU/affichage détecté par périphérique PCI, disques bloc filtrés,
        liste des périphériques.
  - [x] Processus : PID, état, boîte aux lettres, nom.
  - [x] Sélection d'un processus (clic, flèches) et arrêt coopératif par
        bouton ou `Suppr` ; l'arrêt de `init` et du moniteur lui-même est refusé.
  - [x] Une application fermée/arrêtée disparaît de la liste des tâches dès que
        son fil s'est terminé ; `ProcessManager::Reap` recycle l'emplacement.
  - [x] Lancement depuis le menu du bureau.
  - [x] Tests `app.registre_monitor`, `app.fermeture_retire_le_processus`,
        `process.recyclage_des_processus_termines`, `syscall.statistiques_cpu`.
  - [ ] Historique glissant et lissage des graphes.
  - [ ] GPU par pilote dédié quand le noyau exposera ses compteurs.

- [x] **4.2 quater Application Editeur** (`dev/app-editor`)
  - [x] Tampon fixe 16 Kio, curseur, lignes, défilement.
  - [x] Clavier : saisie, Entrée, Retour arrière, Suppr, flèches, Début/Fin.
  - [x] `Ctrl+S` enregistre et rechargement depuis l'argument d'ouverture.
  - [x] Barre d'état : ligne, colonne, état modifié/propre.
  - [x] Associations déclarées : txt, md, h, hpp, c, cpp, json, conf, log.
  - [x] Tests `app.registre_editeur_et_associations`.

- [x] **4.2 quinquies Application Paramètres** (`dev/app-settings`)
  - [x] Fichier `/etc/aura/settings.json` : thème, clavier, langue, horloge.
  - [x] Thème sombre/clair appliqué à chaud au compositeur et à l'application.
  - [x] Disposition AZERTY/QWERTY appliquée par le service d'entrée.
  - [x] Langue persistée et horloge UTC/local UTC+1.
  - [x] Tests `settings.aller_retour_json`, `settings.themes_nommes`,
        `app.registre_parametres`.

- [~] **4.2 sexies Application Multimédia** (`dev/app-media`)
  - [x] Décodeur BMP 24/32 bits sans allocation, lignes haut/bas.
  - [x] Visionneuse avec mise à l'échelle et ajustement du cadre.
  - [x] Diaporama des images BMP du répertoire, précédent/suivant/molette.
  - [x] Image d'exemple générée dans `/tmp/aura.bmp` au premier lancement.
  - [x] Audio/vidéo reconnus et affichés avec la limite « backend absent ».
  - [x] Lecture WAV par le mélangeur userland (`Sound`, `Mixer`, `Pump`).
  - [x] Tests `media.bmp_2x2`, `media.bmp_invalide`,
        `app.registre_multimedia`.
  - [ ] Décodeurs PNG/JPEG et audio compressé (FLAC, MP3, Opus, AAC).
  - [ ] Lecture des fichiers depuis l'explorateur et les associations.

- [~] **4.2 septies Application Explorateur** (`dev/app-explorer`)
  - [x] Navigation par listes, parent, clavier et double-clic.
  - [x] Ouverture par application associee, modal si plusieurs candidats.
  - [x] Création de dossier, suppression récursive, copie/collage récursif.
  - [x] Création et extraction d'archives TAR (fichiers et répertoires).
  - [x] Suit le thème système.
  - [x] Test `app.registre_explorateur`.
  - [ ] Renommage avec saisie de nom et glisser-déposer.
  - [ ] Test automatisé du format TAR (les opérations sont vérifiées en QEMU).
  - [ ] Compression gzip/zip.

- [x] **4.2 octies Pile audio**
  - [x] Façade noyau multi-backends : AC'97, Intel HDA et virtio-sound.
  - [x] HDA : CORB/RIRB, énumération des widgets, chemin DAC → pin, BDL.
  - [x] virtio-sound : files control/tx, PCM 48 kHz S16, reprise après stop.
  - [x] AC'97 : volume maître/PCM et registre VRA corrigé.
  - [x] Volume matériel (`AudioSetVolume`, `AudioGetVolume`) et nom du
        contrôleur dans `AudioInfo`.
  - [x] Bibliothèque userland : math Q15, formats U8/S8/S16/S32/F32,
        rééchantillonneur linéaire et sinc, `AudioStream`, `Sound`.
  - [x] Mélangeur multipiste : 32 pistes, 8 groupes, volume, pan, 3D simple,
        fondus, boucles, callbacks et API canaux.
  - [x] Effets fournis : écho, trémolo, saturation et biquad.
  - [x] Tests `audio.*` et `syscall.audio_pcm` sur x86_64, AArch64 et RISC-V.
  - [ ] Capture audio (ADC HDA/AC'97).
  - [ ] USB Audio Class (dépend d'une pile xHCI/EHCI).
  - [ ] Sound Blaster 16 (DMA ISA 8237).
  - [ ] Décodeurs compressés avec tests de référence.

- [x] **4.3 Rendu SDL3 et layout dynamique**
  - [x] `gfx::Surface` et `gfx::Texture` (couleur/alpha mod, blend, filtre).
  - [x] `Canvas` : viewport, pile de clip, alpha et modes None/Blend/Add/Mod.
  - [x] `gfx::FramePacer` et option VSync persistante.
  - [x] Pipeline 3D logiciel Q16.16 : matrices, projection, z-buffer,
        rasterisation et shader de fragments.
  - [x] `ui::LayoutHost`, invalidation, flex, marges et bornes min/max.
  - [x] Tests `gfx.viewport_et_clip`, `gfx.modes_de_melange`,
        `gfx.texture_surface`, `gfx.pipeline_3d`, `gfx.maths_fixe_3d`,
        `gfx.cadence_vsync`, `layout.flex_et_marges`, `layout.hote_dynamique`.
  - [ ] Backend Vulkan/GPU et compilation de shaders SPIR-V.
  - [x] `ui::CanvasView` : contenu personnalisé clippé dans un arbre de widgets.
  - [x] Paramètres entièrement reconstruit avec `Container`, `Label` et
        `Button::Builder` ; layout dynamique au redimensionnement.
  - [x] Moniteur : en-tête et onglets en builders, corps graphique en
        `CanvasView`.
  - [x] Multimédia : en-tête, boutons et barre d'état en builders, image en
        `CanvasView` ; correction du pitch de la surface décodée.
  - [ ] Migrer Terminal, Éditeur et Explorateur vers ce modèle.
  - [ ] Réécrire l'interface du bureau et des fenêtres en widgets.

- [x] **4.3 bis Factory UI arborescente**
  - [x] Arene fixe `ui::Arena` et contexte `ui::Ui`.
  - [x] IDs stables `WidgetId`, registre et `Ui::Find`.
  - [x] `NodeBuilder` copiable, `Children(initializer_list)` et refs.
  - [x] Widgets `AddChild`, `Bold`, `FontSize`, `PreferredWidth/Height`.
  - [x] `Position`/`Anchor`, enfants absolus, `Justify`.
  - [x] Dimensions px/% parent/root/viewport sans flottants.
  - [x] Tests `factory.arbre_et_ids`, `factory.overlay_de_style`.
  - [x] Overflow Hidden/Scroll, molette, barre de defilement.
  - [x] Ombres portees par couches (blur, spread, offset).
  - [x] ResolveFonts recursif avec bornes min/max.
  - [x] Flex shrink iteratif avec freezing min/max.
  - [x] Parametres, Moniteur, Multimedia, Editeur, Terminal et Explorateur
        migres vers Ui/NodeBuilder (arene, IDs, en-tete, CanvasView).
  - [x] Toutes les applications ont leur arbre Ui. Les contenus specialises
        restent des CanvasView/TerminalView.

- [ ] **4.2 octies Finitions**
  - [ ] Test : chaque application s'ouvre par le lanceur et se ferme.
  - [ ] Sélection des applications par défaut éditable.

- [ ] **4.3 Thème et accessibilité**
  - [ ] Thème clair/sombre à chaud, contraste suffisant.
  - [ ] Navigation clavier complète (Tab, Entrée, Échap).
  - [ ] Test : contraste calculé >= 4,5:1 pour le texte normal.

- [ ] **4.4 Polices et texte**
  - [ ] Rendu 8×16 actuel + éventuellement une police 8×8.
  - [ ] Césure et défilement horizontal du terminal.
  - [ ] Test : 200 lignes UTF-8 françaises, aucun caractère perdu.

## 5. P2 — Langage et outillage

- [ ] **5.1 Langage**
  - [ ] Héritage multiple contrôlé et `super`.
  - [ ] Fermetures et capture d'environnement.
  - [ ] Tableaux associatifs et itérateurs.
  - [ ] Modules `import`.
  - [ ] Test hôte du parseur et de l'interpréteur (hors QEMU).

- [ ] **5.2 Tests hôtes**
  - [ ] `make test-host` compile le langage et le canevas avec g++/clang++ hôte.
  - [ ] Fuzzing léger du lexer/parseur (entrées aléatoires bornées).
  - [ ] ASan/UBSan sur les tests hôtes.

- [ ] **5.3 Observabilité**
  - [ ] Trace structurée (niveau, module, horodatage) sur série.
  - [ ] Compteurs par service (`messages`, `cpu`, `frames`) exposés dans le
        moniteur système.
  - [ ] Capture de trace au moment d'une panique.
  - [ ] Test : une trame de trace contient les champs obligatoires.

- [ ] **5.4 Chaîne de build**
  - [ ] `-Werror` sur les nouveaux modules après nettoyage des avertissements.
  - [ ] Build reproductible (SOURCE_DATE_EPOCH, ordre stable).
  - [ ] Mesure de taille par module, budget binaire vérifié en CI.
  - [ ] `make test-all` + `make test-host` + `make lint` dans une CI unique.

## 6. P2 — Matériel et écosystème

- [ ] **6.1 Pilotes supplémentaires** : clavier USB HID, disque AHCI/NVMe,
      réseau virtio-net (ARP/IP/UDP minimal), son virtio-snd.
- [ ] **6.2 DeviceManager userland** : reçoit les annonces du noyau, associe
      matériel et binaire de pilote, relance un pilote mort, publie dans `/dev`.
- [ ] **6.3 IPC avancé** : canaux de streaming, partage de mémoire, capacités
      transférables.
- [ ] **6.4 Sécurité** : W^X, SMEP/SMAP, KASLR, pile d'interruption dédiée,
      vérification des pointeurs utilisateur, quotas par processus.
- [ ] **6.5 Extinction/redémarrage** : ACPI FADT sur x86_64, PSCI sur AArch64,
      SBI SRST sur RISC-V, avec un chemin de secours documenté.
- [ ] **6.6 Multi-utilisateurs** : UID/GID, répertoires personnels, permissions.

---

## 7. Dette technique connue (à traiter avant P2)

- [ ] `kernel/include/test/framework.hpp` : macro finale sans saut de ligne
      (`-Wpedantic` le signale sur GCC).
- [ ] `Makefile` : `Makefile` commun aux deux branches ; conserver le contrôle
      conditionnel du marqueur userland.
- [ ] `Console` : formatage non réentrant, à verrouiller (P0 1.1).
- [x] `ProcessManager::Reap` recycle les emplacements dont le fil est terminé ;
      `ProcessList` n'énumère que les processus vivants.
- [ ] `File` : `Read`/`Write` ne portent pas encore de droits par capacité ;
      aujourd'hui le mode est une indication.
- [ ] `userland/src/test/test_ui.cpp` : `TerminalView` statique alloué par
      placement new pour éviter le coût de pile sur RISC-V ; à déplacer dans un
      fixture de test dédié.
- [ ] `services.cpp` : journal de démarrage encore bavard ; passer en niveaux
      `Debug/Info` quand la trace structurée arrive.
- [ ] `README.md` : certains chapitres historiques décrivent l'état 0.1 ; la
      section 6 fait foi pour la 0.2.

## 8. Scénarios d'acceptation 0.2 (à rejouer à chaque release)

1. `make test-all` trois fois de suite : succès, aucune sortie `[FAILED]`.
2. `make run ARCH=x86_64` : le bureau apparaît, le curseur bouge, le terminal
   accepte `help()`, `system.info()`, `device.list()`, `file.write("/tmp/a","x")`
   puis `file.read("/tmp/a")`.
3. `sendkey` QEMU : saisie, retour arrière, historique haut/bas, commande
   longue tronquée proprement.
4. Fermeture de la fenêtre puis clic sur le lanceur de taskbar : la fenêtre
   revient au premier plan.
5. `make ARCH=aarch64 test` et `make ARCH=riscv64 test` : marqueurs noyau et
   userland, aucun panic.
6. `make NODES=2 CPUS=4 test` : deux nœuds NUMA annoncés, tests verts.
6 bis. `ui.adaptation_4k` et `gfx.splash_4k` : 3840x2160 -> 1920x1080 ×2,
       800x600 inchangé, métriques du splash cohérentes.
7. Coupure volontaire d'un service (futur `task.kill`) : le compositeur reste
   réactif, le service est relancé ou signalé.

## 9. Journal des décisions (ADR courts)

| Date | Décision | Raison |
| --- | --- | --- |
| 2026-12 | Pas de `std::` dans le userland bas niveau | pas de runtime, déterminisme, taille |
| 2026-12 | Valeurs indexées dans une arène | copies sûres, pas de GC, pas d'exceptions |
| 2026-12 | Une table d'appels unique | frontière stable avant Ring 3 |
| 2026-12 | Tampon de composition statique 800×600 | pas d'allocation critique, capture reproductible |
| 2026-12 | Messages de 256 octets | tient en pile/boîte, copie bornée |
| 2026-12 | Priorité uniforme des services | éviter la famine tant qu'il n'y a pas de blocage réel |
| 2026-12 | Framebuffer demandé par tag Multiboot2 | sans lui GRUB reste en mode texte |
| 2026-12 | Helpers atomiques ARMv8.0 fournis | pas de libgcc/libatomic en freestanding |
| 2026-12 | Espace logique 1920x1080 + `PresentScaled` | 4K sans tampon 33 Mio ni allocation contiguë ; modèle SDL3 letterbox |
| 2026-12 | Splash noyau avant le userland | retour visuel pendant l'initialisation, nom AuraOS affiché |
