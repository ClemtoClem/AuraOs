# AuraOS — noyau bare-metal cross-architecture

## Description

**AuraOS** est un système d'exploitation cross-architecture. Il vise à fournir une abstraction matérielle propre (HAL) pour supporter plusieurs architectures processeur tout en exposant une API unifiée aux couches supérieures de l'OS.

L'analyse comparée avec BoltOS et hhuOS, les patterns retenus et le guide
d'extension sont dans [`docs/ARCHITECTURE_PATTERNS.md`](docs/ARCHITECTURE_PATTERNS.md).
Le banc d'essai et les campagnes de charge sont décrits dans
[`docs/STRESS_BENCH.md`](docs/STRESS_BENCH.md). Les entrées clavier/souris et
l'affichage adaptatif sont détaillés dans
[`docs/INPUT_DISPLAY.md`](docs/INPUT_DISPLAY.md). Le bureau (barre des tâches,
menu Démarrer, fenêtres, fonds d'écran), la composition par zones et le cadre
des applications bureau/mobile sont décrits dans
[`docs/DESKTOP.md`](docs/DESKTOP.md). Les sorties d'affichage (HDMI, DP, eDP,
VGA, virtio-gpu), leurs modes et la configuration du serveur d'affichage
(résolution, échelle, rotation, multi-écran) sont dans
[`docs/DISPLAY.md`](docs/DISPLAY.md). L'état réel de la pile audio
et multimédia, avec sa matrice de formats, est dans
[`docs/MEDIA.md`](docs/MEDIA.md). L'écran de démarrage, l'assistant de premier démarrage,
la connexion, les comptes et rôles, et l'authentification dans le shell sont
décrits dans [`docs/ACCOUNTS.md`](docs/ACCOUNTS.md). Les polices (Terminus
intégrée en trois tailles, fichiers TrueType, OpenType et PSF) et leur
changement à chaud sont dans [`docs/FONTS.md`](docs/FONTS.md). L'Editeur
(code, documents `.docdb`, export PDF, terminal intégré) est décrit dans
[`docs/EDITOR.md`](docs/EDITOR.md).---

## Sommaire

- [1. Feuille de route](#ch-feuille-de-route)
  - [1.1. Le noyau](#todo-noyau)
    - [1.1.1. Abstraction de base (HAL commune)](#todo-hal)
    - [1.1.2. Implémentation x86_64](#todo-x86)
    - [1.1.3. Implémentation AArch64](#todo-arm)
    - [1.1.4. Implémentation RISC-V 64 (RV64IMAC)](#todo-riscv)
    - [1.1.5. Sous-système mémoire](#todo-mémoire)
      - [Jalon 0 — Prérequis et framework de tests](#todo-jalon0)
      - [Jalon 1 — Cœur et synchronisation](#todo-jalon1)
      - [Jalon 2 — Gestionnaire de mémoire physique](#todo-jalon2)
      - [Jalon 2 bis — NUMA](#todo-numa)
      - [Jalon 3 — Backends d'architecture et mémoire virtuelle](#todo-jalon3)
      - [Jalon 4 — Tas du noyau](#todo-jalon4)
      - [Jalon 5 — DMA et MMIO](#todo-jalon5)
      - [Jalon 5 bis — IOMMU et isolation DMA](#todo-iommu)
      - [Jalon 6 — Mémoire virtuelle avancée](#todo-jalon6)
      - [Jalon 7 — Système de fichiers virtuel et tmpfs](#todo-fs)
    - [1.1.6. SMP, cœurs secondaires et multi-threading](#todo-smp)
      - [Ordonnanceur modulaire et orienté objet](#todo-sched)
    - [1.1.7. Modèle de périphériques](#todo-devices)
      - [Jalon 8 — Modèle unifié dans le noyau et devfs](#todo-jalon8)
      - [Jalon 9 — Pilotes en espace utilisateur](#todo-jalon9)
    - [1.1.8. Au-delà du noyau actuel](#todo-reste)
  - [1.2. Le userland](#todo-userland)
- [2. Vue d'ensemble](#ch-vue-ensemble)
  - [2.1. Noyau et userland](#ch-noyau-et-userland)
  - [2.2. Arborescence du dépôt](#mod-tree)
- [3. Le noyau](#ch-noyau)
  - [3.1. Amorçage (Multiboot2 / GRUB2)](#ch-amorçage)
    - [3.1.1. Le processus de démarrage](#ch-le-processus-de-demarrage)
  - [3.2. Architectures et registres](#ch-registres)
    - [3.2.1. Architecture x86_64](#arch-x86)
      - [3.2.1.1. L'Interrupt Descriptor Table (IDT) - Entrée 64-bits](#ch-l-interrupt-descriptor-table-idt-entree-64-bits)
      - [3.2.1.2. Le registre EFER (Extended Feature Enable Register)](#ch-le-registre-efer-extended-feature-enable-registe)
      - [3.2.1.3. Le Registre de Contrôle 0 (CR0)](#ch-le-registre-de-controle-0-cr0)
      - [3.2.1.4. Le Registre de Contrôle 3 (CR3)](#ch-le-registre-de-controle-3-cr3)
      - [3.2.1.5. Le Registre RFLAGS](#ch-le-registre-rflags)
    - [3.2.2. Architecture AArch64 (ARMv8)](#arch-arm)
      - [3.2.2.1. Registre SCTLR_EL1 (System Control Register)](#ch-registre-sctlr-el1-system-control-register)
      - [3.2.2.2. PSTATE (Process State) / SPSR (Saved Program Status Register)](#ch-pstate-process-state-spsr-saved-program-status-r)
      - [3.2.2.3. VBAR_EL1 (Vector Base Address Register)](#ch-vbar-el1-vector-base-address-register)
      - [3.2.2.4. TCR_EL1 (Translation Control Register)](#ch-tcr-el1-translation-control-register)
    - [3.2.3. Architecture RISC-V 64 bits (RV64)](#arch-riscv)
      - [3.2.3.1. Le hart d'amorçage n'est pas le hart 0](#riscv-hart)
      - [3.2.3.2. Le registre SATP (Supervisor Address Translation and Protection)](#ch-le-registre-satp-supervisor-address-translation)
      - [3.2.3.3. Entrée de table de pages Sv39](#ch-entree-de-table-de-pages-sv39)
      - [3.2.3.4. Le registre SSTATUS](#ch-le-registre-sstatus)
      - [3.2.3.5. Le registre SCAUSE](#ch-le-registre-scause)
  - [3.3. Modules implémentés](#modules)
    - [3.3.1. La HAL (`kernel/include/hal/`)](#mod-hal)
    - [3.3.2. La topologie des processeurs (`cpu/`)](#mod-cpu)
      - [3.3.2.1. Deux types, précisément pour qu'ils ne se confondent pas](#ch-deux-types-precisement-pour-qu-ils-ne-se-confond)
      - [3.3.2.2. L'invariant central : le cœur d'amorçage porte toujours `CpuId(0)`](#ch-l-invariant-central-le-c-ur-d-amorçage-porte-tou)
      - [3.3.2.3. `CpuLocal` : ce qu'un cœur possède en propre](#ch-cpulocal-ce-qu-un-c-ur-possede-en-propre)
      - [3.3.2.4. D'où vient la liste des processeurs](#ch-d-ou-vient-la-liste-des-processeurs)
      - [3.3.2.5. Deux corrections rendues nécessaires par cette étape](#ch-deux-corrections-rendues-necessaires-par-cette-e)
    - [3.3.3. Les types du cœur mémoire (`memory/core/`)](#mod-core)
    - [3.3.4. La bibliothèque de base (`lib/`)](#mod-lib)
      - [`Vector` et `String` : le contrat d'infaillibilité](#mod-lib-infaillible)
    - [3.3.5. La synchronisation (`memory/sync/`)](#mod-sync)
    - [3.3.6. Le gestionnaire de mémoire physique (`memory/pma/`)](#mod-pma)
    - [3.3.7. La topologie de proximité (`memory/pma/numa.hpp`)](#mod-numa)
    - [3.3.8. Les backends de pagination (`arch/<arch>/paging.hpp`)](#mod-paging)
    - [3.3.9. Les espaces d'adressage (`memory/vmm/`)](#mod-vmm)
    - [3.3.10. Les fautes de page](#mod-fault)
    - [3.3.11. La mémoire virtuelle paresseuse (`memory/vmm/`)](#mod-jalon6)
    - [3.3.12. Bascule des tables : une opération sans filet](#mod-bascule)
    - [3.3.13. Le tas du noyau (`memory/heap/`)](#mod-heap)
      - [Ce que `new` et `delete` ne font pas encore](#mod-heap-new)
    - [3.3.14. Le DMA et les registres de périphériques (`memory/dma/`, `memory/mmio/`)](#mod-dma)
    - [3.3.15. Le framework de tests (`test/framework.hpp`)](#mod-test)
    - [3.3.16. Pourquoi des en-têtes standard maison](#mod-std)
    - [3.3.17. Les contrôleurs d'interruptions et les sources de temps](#mod-controleurs)
    - [3.3.18. La somme de contrôle CRC-32C (`lib/crc32.hpp`)](#mod-crc32)
    - [3.3.19. Complément de la HAL x86_64, d'après la HAL Intel](#mod-hal-x86)
    - [3.3.20. Six défauts trouvés par comparaison avec un noyau pair](#mod-audit-pair)
    - [3.3.21. La console : UTF-8, cadres et séquences d'échappement](#mod-console)
  - [3.4. Conception du sous-système SMP](#ch-smp)
    - [3.4.0. Ce qui est écrit, et ce que le démarrage a révélé](#smp-livre)
      - [3.4.0.1. Trois défauts que seule l'exécution multi-cœur pouvait révéler](#smp-defauts)
      - [3.4.0.2. Ce que les tests prouvent réellement](#smp-preuve)
      - [3.4.0.4. Les IPI et le shootdown](#smp-ipi-livre)
        - [L'interblocage qu'il fallait voir venir](#smp-deadlock)
      - [3.4.0.6. L'ordonnanceur et les fils](#smp-sched-livre)
      - [3.4.0.7. Les fils sur les cœurs secondaires](#smp-placement)
      - [3.4.0.8. Ce qui n'est pas fait](#smp-reste)
      - [3.4.0.9. La minuterie par cœur, et la préemption réelle](#smp-timer-livre)
    - [État d'avancement du SMP](#smp-etat)
    - [3.4.1. Définir le modèle abstrait d'un CPU](#smp-1)
    - [3.4.2. Détecter les processeurs disponibles](#smp-2)
    - [3.4.3. Créer le backend `SmpBackend`](#smp-3)
    - [3.4.4. Démarrer le cœur secondaire x86_64](#smp-4)
    - [3.4.5. Démarrer le cœur secondaire AArch64](#smp-5)
    - [3.4.6. Démarrer les harts secondaires RISC-V64](#smp-6)
    - [3.4.7. Initialisation commune d'un CPU secondaire](#smp-7)
    - [3.4.8. Données per-CPU](#smp-8)
    - [3.4.9. Interruptions inter-processeurs (IPI)](#smp-9)
    - [3.4.10. Préemption](#smp-10)
    - [3.4.11. Extension de `HAL::Thread`](#smp-11)
    - [3.4.12. États d'un thread](#smp-12)
    - [3.4.13. Thread Idle par CPU](#smp-13)
    - [3.4.14. Scheduler local](#smp-14)
    - [3.4.15. Timer par CPU](#smp-15)
    - [3.4.16. Demande de rescheduling](#smp-16)
    - [3.4.17. Affinité CPU](#smp-17)
    - [3.4.18. Migration des threads](#smp-18)
    - [3.4.19. Load balancing](#smp-19)
    - [3.4.20. TLB Shootdown SMP](#smp-20)
    - [3.4.21. Primitive générique `Cpu::Relax()`](#smp-21)
    - [3.4.22. Synchronisation SMP avancée](#smp-22)
    - [3.4.23. STUB](#smp-23)
    - [3.4.24. Architecture du contexte d'exécution](#smp-24)
    - [3.4.25. Première commutation de thread](#smp-25)
    - [3.4.26. Première exécution multi-cœur](#smp-26)
    - [3.4.27. Tests SMP obligatoires](#smp-27)
    - [3.4.28. Critère de validation du chapitre](#smp-28)
    - [3.4.29. Ordre strict d'implémentation](#smp-29)
    - [3.4.30. Architecture cible finale](#smp-30)
    - [3.4.31. Dépendances avec les autres jalons](#smp-deps)
  - [3.5. Conception du NUMA](#ch-numa)
    - [3.5.1. Rôle et organisation](#numa-role)
    - [3.5.2. Interaction avec les autres systèmes de mémoire](#numa-interaction)
    - [3.5.3. Les politiques de mémoire](#numa-politiques)
    - [3.5.4. Ce que chaque étape recouvre](#numa-etapes)
  - [3.6. Conception du système de fichiers](#ch-fs)
    - [3.6.1. Ce que cela débloque](#fs-pourquoi)
    - [3.6.2. L'architecture modulaire](#fs-couches)
    - [3.6.3. Le VFS : chemins, inodes, montages](#fs-vfs)
    - [3.6.4. Le tmpfs et le gestionnaire de mémoire](#fs-tmpfs)
    - [3.6.5. Les six formes d'un nœud, et ce qu'elles coûtent](#fs-kinds)
    - [3.6.6. Ce qui est écrit, et ce que les tests ont montré](#fs-livre)
    - [3.6.7. Ordre d'implémentation](#fs-ordre)
  - [3.7. Conception du modèle de périphériques](#ch-devices)
    - [3.7.1. Le point de départ : chaque pilote fait sa loi](#dev-etat)
    - [3.7.2. Le modèle unifié : trois abstractions](#dev-modele)
    - [3.7.3. Exposer les périphériques en fichiers](#dev-devfs)
    - [3.7.4. La ségrégation d'interfaces](#dev-interfaces)
    - [3.7.5. « Un noyau sans pilote » : la formulation exacte](#dev-noyau-minimal)
    - [3.7.6. L'isolation d'un pilote utilisateur dépend d'une IOMMU](#dev-isolation)
    - [3.7.7. L'ordre, et pourquoi il n'est pas celui de la cible](#dev-ordre)
- [4. Le userland](#ch-userland)
- [5. Compilation et exécution](#build)
  - [5.1. Ajouter une architecture](#ch-ajouter-une-architecture)
  - [5.2. Chaîne de compilation](#ch-chaine-de-compilation)
  - [5.3. Pourquoi un média de démarrage différent par architecture](#ch-pourquoi-un-media-de-demarrage-different-par-arc)
  - [5.4. Pourquoi une image brute sur AArch64](#ch-pourquoi-une-image-brute-sur-aarch64)
  - [5.5. Le garde-fou d'édition de liens](#build-postlink)
  - [5.6. Pourquoi les tests tournent sur quatre cœurs](#build-smp)
  - [5.7. Ce que vérifie `make test`](#build-test)

---

<a id="ch-feuille-de-route"></a>

## 1. Feuille de route

Cette liste ne porte que l'**état d'avancement**. Chaque rubrique renvoie au
chapitre qui explique ce qui a été bâti, comment, et pourquoi de cette façon.


<a id="todo-noyau"></a>

### 1.1. Le noyau

| Marque | Signification |
| --- | --- |
| `[x]` | écrit, compilé sur les trois architectures et couvert par des tests exécutés au démarrage |
| `[ ]` | non commencé |
| `[ ]` + *(partiel)
* | une partie existe déjà, le reste est décrit dans le chapitre lié |


<a id="todo-hal"></a>

#### 1.1.1. Abstraction de base (HAL commune) — [détails](#mod-hal)

- [x] `CPU` : arrêt, masquage des interruptions, identification.
- [x] `Interrupt` : vecteurs, contrôleur, et routage définitif une fois la
  mémoire virtuelle en service (`InitRouting`, `ControllerName`) — [détails](#mod-controleurs).
- [x] ~~`MMU`~~ — absorbée par le [jalon 3](#mod-paging) : `hal/mmu.hpp` et les
  trois `mmu.cpp` ont été supprimés. La ligne reste barrée plutôt que retirée,
  car elle documente une étape réellement franchie.
- [x] `Thread` : sauvegarde et restauration du contexte matériel.
- [x] `Timer` : horloge murale (cœur d'amorçage), minuterie par cœur pour la
  préemption (`Init` / `InitLocal`, `SetHandler` / `SetLocalHandler`), et horloge
  monotone haute résolution (`Counter`, `Nanoseconds`).
- [x] `Bus/IO` : ports x86 contre projection mémoire ARM et RISC-V.
- [x] `Console` : diagnostic dès la première ligne de C++, UTF-8, cadres et
  séquences ANSI, erreurs en `Result` — [détails](#mod-console).
- [x] `BootInfo` : carte mémoire et liste des processeurs normalisées.
- [x] `Crc32` : CRC-32C accéléré par le jeu d'instructions du processeur, avec
  repli sur une table — [détails](#mod-crc32).
- [x] `Rtc` : date et heure du monde (MC146818, PL031, Goldfish) — [détails](#mod-hal-x86).


<a id="todo-x86"></a>

#### 1.1.2. Implémentation x86_64 — [détails](#arch-x86)

- [x] En-tête Multiboot2 et stub de démarrage 32 bits.
- [x] Pagination à quatre niveaux (PML4) et passage en Long Mode.
- [x] GDT 64 bits, TSS et pile IST pour la double faute — **une de chaque par cœur** ([pourquoi](#mod-controleurs)).
- [x] IDT 64 bits et routines de service.
- [x] PIC 8259A, remappé sur les vecteurs 32 à 47.
- [x] PIT 8254.
- [x] Lecture ACPI : RSDP, RSDT/XSDT, MADT — [détails](#mod-cpu).
- [x] APIC local *(module `lapic.cpp` : projection unique, activation par cœur,
  IPI, INIT-SIPI-SIPI, timer intégré)
* — [§3.4.4](#smp-4).
- [x] IO-APIC : le PIC est remappé puis **éteint** par `InitRouting`, et les
  lignes de périphériques passent par les entrées de redirection — [détails](#mod-controleurs).
- [x] HPET, source de temps de meilleure résolution *(10 ns ; il alimente
  l'horloge monotone `HAL::Timer::Nanoseconds`)
* — [détails](#mod-controleurs).
- [x] SSE 4.2 : instruction `crc32` pour le CRC-32C, détectée par `CPUID.1:ECX[20]`
  — [détails](#mod-crc32).
- [x] `Cpuid` : identité du processeur et dix-neuf capacités nommées, en un seul
  module — [détails](#mod-hal-x86).
- [x] `Msr` : accès typé aux registres spécifiques au modèle — [détails](#mod-hal-x86).
- [x] RTC MC146818 : date et heure, décodage BCD et fenêtre de mise à jour —
  [détails](#mod-hal-x86).


<a id="todo-arm"></a>

#### 1.1.3. Implémentation AArch64 — [détails](#arch-arm)

- [x] Stub de démarrage et descente de EL2/EL3 vers EL1.
- [x] En-tête d'image Linux AArch64, pour recevoir le Device Tree.
- [x] MMU et tables de traduction (TTBR0/TTBR1).
- [x] Table des vecteurs d'exceptions (VBAR_EL1), seize entrées.
- [x] GICv2.
- [x] Generic Timer (CNTV_*_EL0).
- [x] GICv3 : registres système au lieu du MMIO, redistributeur par cœur,
  routage par affinité. Version reconnue à l'exécution sur `GICD_PIDR2` ;
  `make ARCH=aarch64 GIC=3` l'exerce — [détails](#mod-controleurs).
- [x] PSCI, pour le réveil des cœurs secondaires — voir [§3.4.5](#smp-5).
- [x] Jeu d'instructions CRC d'ARMv8 (`<arm_acle.h>`), détecté par
  `ID_AA64ISAR0_EL1` — [détails](#mod-crc32).


<a id="todo-riscv"></a>

#### 1.1.4. Implémentation RISC-V 64 (RV64IMAC) — [détails](#arch-riscv)

- [x] **1.** Registres et CSR (`arch/riscv64/arch_registers.hpp`).
- [x] **2.** Stub de démarrage (`boot/boot.S`) : hart d'amorçage désigné par
  revendication atomique — [pourquoi](#riscv-hart).
- [x] **3.** Interface SBI (`sbi.cpp`) : minuterie, identification, arrêt.
- [x] **4.** Console (`console.cpp`) : UART NS16550A, repli sur le firmware.
- [x] **5.** Device Tree : carte mémoire, `timebase-frequency`, `/cpus`.
- [x] **6.** Point d'entrée des trappes (`boot/trap.S`).
- [x] **7.** Répartiteur (`interrupt.cpp`) et réclamation PLIC.
- [x] **8.** PLIC (`plic.cpp`) : contexte superviseur, priorités, seuil.
- [x] **9.** Minuterie (`timer.cpp`) : échéance calculée sans dérive.
- [x] **10.** MMU Sv39 (`mmu.cpp`), absorbée depuis par le [jalon 3](#mod-paging).
- [x] **11.** Commutation de contexte (`boot/context.S`).
- [x] **12.** Sv48 *(quatre niveaux, 48 bits de virtuel ; choisi à la compilation
  par `make ARCH=riscv64 SV=48`, et `satp` relu pour refuser un processeur qui
  l'ignore)
* — [détails](#mod-controleurs). La LA57 du [jalon 3](#todo-jalon3)
  reste à faire, sur le même principe.
- [x] **13.** Réveil des harts par l'extension SBI HSM — voir [§3.4.6](#smp-6).
- [x] **14.** Extension Zbc (`clmul`) pour le CRC-32C, par réduction de Barrett.
  Détectée dans la chaîne `riscv,isa` du Device Tree — [détails](#mod-crc32).


<a id="todo-mémoire"></a>

#### 1.1.5. Sous-système mémoire

Un gestionnaire modulaire, cross-architecture et SMP-safe, en remplacement des
deux replis provisoires d'origine : le pool statique de trente-deux trames de
`HAL::MMU` et l'allocateur « bump » de `malloc`. Chaque jalon compile sur les
trois architectures et embarque ses tests, exécutés au démarrage.


<a id="todo-jalon0"></a>

##### Jalon 0 — Prérequis et framework de tests — [détails](#mod-test)

- [x] **1.** Remplaçants freestanding de la bibliothèque standard (`include/std/`).
- [x] **2.** Framework de tests (`test/framework.hpp`).
- [x] **3.** Enregistrement par section `ktests`, dans les trois scripts de liens.
- [x] **4.** `Runner::RunPhase` appelé aux points correspondants de `kmain`.
- [x] **5.** Intégration à `make test` ; `make TESTS=0` retire les tests.
- [x] **6.** Tests — 10 en phase `Core`.


<a id="todo-jalon1"></a>

##### Jalon 1 — Cœur et synchronisation — [détails](#mod-core)

- [x] **1.** Point de sélection d'architecture (`arch/current.hpp`).
- [x] **2.** Types forts d'adresses (`memory/core/address.hpp`).
- [x] **3.** Pages (`memory/core/page.hpp`).
- [x] **4.** Plages (`memory/core/range.hpp`).
- [x] **5.** Attributs génériques (`memory/core/memory_attributes.hpp`).
- [x] **6.** `Option<T>` (`lib/option.hpp`) — [détails](#mod-lib).
- [x] **7.** `Result<T, E>` (`lib/result.hpp`).
- [x] **8.** `Ref<T>` et `RefMut<T>` (`lib/ref.hpp`).
- [x] **9.** `MemoryError` (`memory/core/memory_error.hpp`).
- [x] **10.** Tests — 35 en phase `Core`.
- [x] **11.** Atomiques (`memory/sync/atomic.hpp`) — [détails](#mod-sync).
- [x] **12.** Verrous (`memory/sync/spinlock.hpp`).
- [x] **13.** Gardes (`memory/sync/lock_guard.hpp`).
- [x] **14.** Allocateur d'amorçage (`memory/pma/bootstrap.hpp`) — [détails](#mod-pma).
- [x] **15.** Tests — 15 de plus, phases `Sync` et `Bootstrap` ; 50 au total.


<a id="todo-jalon2"></a>

##### Jalon 2 — Gestionnaire de mémoire physique — [détails](#mod-pma)

- [x] **1.** Métadonnées par trame (`memory/pma/page_metadata.hpp`).
- [x] **2.** Contrat `PhysicalAllocator` (`memory/pma/physical_allocator.hpp`).
- [x] **3.** Balayage de la carte mémoire (`memory/pma/memory_map.hpp`).
- [x] **4.** Allocateur à bitmap (`memory/pma/bitmap.hpp`).
- [x] **5.** Allocateur à liste chaînée (`memory/pma/free_list.hpp`).
- [x] **6.** Allocateur binaire (`memory/pma/buddy.hpp`).
- [x] **7.** Zones physiques (`memory/pma/zone.hpp`).
- [x] **8.** Gestionnaire complet, bâti depuis `HAL::BootInfo`.
- [x] **9.** Garde-fou d'édition de liens — [pourquoi](#build-postlink).
- [x] **10.** Tests — 16 en phase `Pma` ; 66 au total.


<a id="todo-numa"></a>

##### Jalon 2 bis — NUMA — [détails](#numa-etapes)

- [x] **1.** Sources firmware : `SRAT` ACPI, `numa-node-id` du Device Tree.
- [x] **2.** Distances entre nœuds : `SLIT`, `numa-distance-map-v1`.
- [x] **3.** Extension de `BootInfo` : plages et affinités normalisées.
- [x] **4.** Type fort `NodeId`.
- [x] **5.** `NumaTopology` (`memory/pma/numa.hpp`).
- [x] **6.** Zones par nœud dans `PhysicalMemoryManager`.
- [x] **7.** Nœud d'une trame déduit de l'adresse, non stocké.
- [x] **8.** Nœud et politique dans `PhysicalAllocationConstraints`.
- [x] **9.** Politiques `Default`, `Bind`, `Interleave`, `Preferred`.
- [x] **10.** Liste de secours triée par distance.
- [x] **11.** Statistiques locales contre distantes.
- [x] **12.** Environnement de test : `make NODES=2`, et un contrôle qui exige
  que le noyau reconnaisse exactement les nœuds émulés.
- [x] **13.** Tests — 9 en phase `Pma` ; 132 au total, verts à un et à deux
  nœuds sur les trois architectures.
- [x] **14.** Documentation — [§3.3.7](#mod-numa).
- [ ] **15.** Compteur d'entrelacement per-CPU, quand le SMP existera : il est
  aujourd'hui global, donc partagé entre tous les cœurs.

> Les étapes 8 à 11 ne se valident qu'une fois le [chapitre 6](#smp-etat)
> acquis : « le nœud local » ne veut rien dire tant qu'un seul cœur s'exécute.


<a id="todo-jalon3"></a>

##### Jalon 3 — Backends d'architecture et mémoire virtuelle — [détails](#mod-paging)

- [x] **1.** Contrat `HardwarePaging` (`memory/vmm/hardware_paging.hpp`).
- [x] **2.** Parcours générique (`memory/vmm/page_table_walker.hpp`).
- [x] **3.** Backend x86_64 (`arch/x86_64/paging.hpp`).
- [x] **4.** Backend AArch64 (`arch/aarch64/paging.hpp`).
- [x] **5.** Backend RISC-V (`arch/riscv64/paging.hpp`).
- [x] **6.** Sélection unique (`arch/current_paging.hpp`).
- [x] **7.** Tests — 8 en phase `Vmm` ; 74 au total.
- [x] **8.** Zones de mémoire virtuelle (`memory/vmm/vma.hpp`) — [détails](#mod-vmm).
- [x] **9.** Espaces d'adressage (`memory/vmm/address_space.hpp`).
- [x] **10.** Gestion du TLB (`memory/vmm/tlb.hpp`).
- [x] **11.** Tests — 12 de plus en phase `Vmm` ; 86 au total.
- [x] **12.** Fautes de page (`memory/vmm/page_fault.hpp`) — [détails](#mod-fault).
- [x] **13.** Espace d'adressage du noyau (`memory/vmm/kernel_space.hpp`) — [détails](#mod-bascule).
- [x] **14.** Suppression de `HAL::MMU` sur les trois architectures.
- [ ] **15.** Durcissement : code en lecture-exécution, données sans exécution.
  Exige un mappage en pages de 4 Kio par section du script d'édition de liens.
- [ ] **16.** Sv48 sur RISC-V *(**fait** : `make ARCH=riscv64 SV=48` —
  [détails](#mod-controleurs))*, LA57 sur x86_64 *(à faire, sur le même
  principe : le nombre de niveaux est un paramètre de type du parcoureur de
  tables, choisi à la compilation)*.


<a id="todo-jalon4"></a>

##### Jalon 4 — Tas du noyau — [détails](#mod-heap)

- [x] **1.** Classes de tailles (`memory/heap/size_classes.hpp`).
- [x] **2.** Source de pages (`memory/heap/page_source.hpp`).
- [x] **3.** Allocateur slab (`memory/heap/slab.hpp`).
- [x] **4.** Tas du noyau (`memory/heap/kernel_heap.hpp`).
- [x] **5.** Rebranchement de `malloc`, `free`, `new` et `delete`.
- [x] **6.** Conteneurs infaillibles (`lib/storage.hpp`, `lib/vector.hpp`, `lib/string.hpp`) — un point d'allocation unique qui arrête le noyau plutôt que de rendre un pointeur nul ; copie et affectation profondes, déplacement, destructeurs appelés, accès borné.
- [x] **7.** Tests — 13 de plus en phase `Heap`, dont un type témoin qui compte constructions et destructions ; 23 dans la phase, 146 au total.
- [ ] **8.** `new` et `delete` conscients des zones (`kernel/include/std/new`) — choisir l'étage d'allocation d'après la taille et l'alignement demandés, au lieu de tout confier au tas. Voir [§3.3.13](#mod-heap-new).
- [ ] **9.** SLUB — reporté après le démarrage des cœurs secondaires : ce qui le distingue du slab est son cache par cœur, sans objet tant qu'un seul cœur s'exécute. Voir [§3.4.31](#smp-deps).


<a id="todo-jalon5"></a>

##### Jalon 5 — DMA et MMIO — [détails](#mod-dma)

- [x] **1.** `DeviceAddress` (`memory/core/address.hpp`).
- [x] **2.** Entretien des caches (`arch/<arch>/cache.hpp`).
- [x] **3.** Allocateur contigu (`memory/dma/contiguous_allocator.hpp`).
- [x] **4.** Abstraction IOMMU (`memory/dma/iommu.hpp`).
- [x] **5.** Tampons DMA (`memory/dma/dma_allocator.hpp`).
- [x] **6.** Projection MMIO (`memory/mmio/mmio_mapping.hpp`).
- [x] **7.** Tests — 7 en phase `Dma` ; 102 au total.
- [ ] **8.** Réserve contiguë dédiée, pour les tampons dépassant 4 Mio.


<a id="todo-iommu"></a>

##### Jalon 5 bis — IOMMU et isolation DMA — [détails](#mod-iommu)

Le [jalon 5](#todo-jalon5) a posé `DeviceAddress` et un contrat `IommuBackend`
réduit à trois fonctions, avec `NoIommu` pour seul backend : la traduction y est
l'identité. Ce jalon-ci lui substitue de vraies unités matérielles. Il apporte
au passage l'énumérateur PCI, sans lequel aucune IOMMU ne saurait à quel
périphérique appliquer quoi.

**Phase 1 — Audit** (aucune modification)- [x] **1.** Inventaire des abstractions réutilisables : `MmioRegion`, `PageTableWalker`, `PhysicalMemoryManager`, `IrqSpinlock`, ACPI, Device Tree.
- [x] **2.** Relevé des manques : ni PCI, ni DMAR/IVRS/IORT, ni codes d'erreur matériels.
- [x] **3.** Vérification du terrain d'essai sous QEMU 8.2 — ce qui est émulé, ce qui ne l'est pas.
- [x] **4.** Choix de l'effacement de type, et sa justification.
- [x] **5.** Plan d'implémentation incrémental et registre des risques.

**Phase 2 — Abstraction générique**- [x] **6.** Codes d'erreur manquants dans `MemoryError` : `HardwareError`, `Timeout`, `Busy`, `InvalidDevice`, `NotPresent`, `InvalidArgument`.
- [x] **7.** `DmaPermissions`, `DmaDirection`, `DeviceStream`, `ScatterList`, `DmaFault` (`memory/dma/iommu_types.hpp`) et `DeviceRange`.
- [x] **8.** `IommuOps` — table d'opérations `constexpr`, en lecture seule après édition de liens, dérivée du Concept par `MakeOps`.
- [x] **9.** `IommuDomain`, `IommuDevice`, `IommuGroup` et `DeviceAddressAllocator` (`memory/dma/iommu_domain.hpp`).
- [x] **10.** `IommuManager` — découverte, domaines, rattachement (`memory/dma/iommu.hpp`), et `arch/current_iommu.hpp` comme sixième point de sélection.
- [x] **11.** `NoIommu` reformulé sur le nouveau contrat, sans régression du jalon 5 ; `kmain` initialise l'IOMMU **avant** l'allocateur DMA.
- [x] **12.** Tests — 19 en phase `Iommu` ; 246 au total sur x86_64, 228 sur AArch64 et RISC-V.
- [ ] **13.** Généralisation de `PageTableWalker` à un type d'adresse et d'attributs paramétrés. *Reporté à la phase 4 : la forme exacte du raccord ne se saura qu'avec son premier consommateur réel, et modifier spéculativement le fichier le plus partagé du sous-système mémoire n'apporterait rien.*

**Phase 3 — Bus PCI**- [x] **14.** Accès à l'espace de configuration : ports 0xCF8/0xCFC sur x86_64, ECAM ailleurs (`dev/pci/pci_config.hpp`).
- [x] **15.** `PciAddress`, `PciDevice`, `PciBar` et le format de l'en-tête (`dev/pci/pci_address.hpp`, `pci_device.hpp`).
- [x] **16.** Parcours récursif des ponts, dimensionnement des BAR, garde-fous contre les cycles (`dev/pci/pci.cpp`).
- [x] **17.** Table `MCFG` (x86_64) et nœud `pci-host-ecam-generic` (Device Tree), via `hal/pci.hpp`.
- [x] **18.** Tests — 12 en phase `Pci`, dont la découverte matérielle ; 258 au total sur x86_64, 240 sur AArch64 et RISC-V.
- [x] **19.** Correction : `TCR_EL1.IPS` déduit de `ID_AA64MMFR0_EL1.PARange` sur AArch64 — il était câblé à 36 bits, ce qui rendait inatteignable toute adresse physique au-delà de 64 Gio.
- [x] **20.** Correction : le lanceur de tests débordait sa capacité en silence ; elle est désormais exposée et vérifiée.
- [ ] **21.** Attribution des BAR non programmés. Sur la machine `virt` d'ARM, le firmware ne place aucune fenêtre : l'énumération les dimensionne correctement mais leur base reste nulle, et aucun pilote ne pourrait s'en servir.

**Phase 4 — x86_64**- [x] **22.** Analyse de la table `DMAR` : DRHD, portées de périphériques, unités multiples (`arch/x86_64/acpi.cpp`).
- [x] **23.** Intel VT-d : registres, capacités, tables racine et de contexte, activation (`arch/x86_64/vtd.cpp`).
- [x] **24.** Tables de second niveau VT-d — format propre, distinct de celui du processeur.
- [x] **25.** Invalidations VT-d : cache de contexte, IOTLB, attente de l'acquittement matériel.
- [x] **26.** Analyse de la table `IVRS` et backend AMD-Vi : Device Table, anneau de commandes, attente d'achèvement en mémoire (`arch/x86_64/amdvi.cpp`).
- [x] **27.** Généralisation de `PageTableWalker` — reportée depuis la phase 2, faite ici avec son premier consommateur : type d'adresse, type d'attributs, validité d'adresse et niveau de table paramétrables, sans modifier aucun backend d'architecture.
- [x] **28.** `DmaBuffer` traduit dans un domaine réel ; domaine du noyau distinct du domaine de repli.
- [x] **29.** Tests — 7 en phase `Iommu` propres au x86 ; 266 au total, dont 265 exercés avec une unité matérielle active.
- [ ] **30.** Remappage des interruptions (`IRTA`, mode `IR`). La `DMAR` de la machine d'essai l'annonce ; le noyau ne s'en sert pas, ses MSI n'étant pas encore routés.
- [ ] **31.** Superpages : refusées pour l'instant sur les deux backends, car leur encodage diffère et une entrée mal formée fait échouer la plage entière.

**Phase 5 — AArch64**- [ ] **32.** Découverte SMMUv3 par Device Tree (`arm,smmu-v3`) et par `IORT`.
- [ ] **33.** Stream Table, STE, contexte de traduction stage-1.
- [ ] **34.** File de commandes et file d'événements : allocation, publication, `CMD_SYNC`, achèvement.

**Phase 6 — RISC-V**- [ ] **35.** Découverte par Device Tree (`riscv,iommu`), Device Context, sélection Sv39/Sv48/Sv57.

**Phase 7 — Intégration**- [ ] **36.** `DmaBuffer` sur mémoire fragmentée : pages dispersées, plage périphérique contiguë.
- [ ] **37.** Domaine d'isolation par défaut, et fermeture par défaut de tout accès non demandé.
- [ ] **38.** Rattachement PCI → groupe → domaine, et remontée des fautes matérielles.
- [ ] **39.** Tests unitaires, tests d'intégration QEMU et tests négatifs.
- [ ] **40.** Documentation : `docs/iommu.md` et chapitre du README.

<a id="todo-jalon6"></a>

##### Jalon 6 — Mémoire virtuelle avancée — [détails](#mod-jalon6)

- [x] **1.** Allocation paresseuse — `VmaFlag::Populated` devient l'exception, et son absence la règle : une zone anonyme ne consomme plus rien avant d'être touchée.
- [x] **2.** Résolution des fautes (`AddressSpace::HandleFault`) — branchée sur le gestionnaire installé au jalon 3, qui ne panique plus qu'après son refus.
- [x] **3.** Copy-on-Write (`ShareAsCopyOnWrite`), au-dessus du compteur de références du [jalon 2](#todo-jalon2).
- [x] **4.** Formes restantes de `MemoryBacking` : `Shared` et `CopyOnWrite` honorées ; `File` refusée explicitement, faute de système de fichiers.
- [x] **5.** `SwapBackend` (`memory/vmm/swap.hpp`) — Concept, `NoSwap` par défaut, `Evict` et retour à la faute suivante.
- [x] **6.** `Mmap` et `Munmap` anonymes.
- [x] **7.** Tests — 12 en phase `Late` ; 123 au total, verts sur les trois architectures.
- [ ] **8.** Un vrai périphérique d'échange, quand il y aura un pilote de bloc.
- [ ] **9.** Support de fichier projeté, quand il y aura un système de fichiers.


<a id="todo-fs"></a>

##### Jalon 7 — Système de fichiers virtuel et tmpfs — [détails](#ch-fs)

Deux branches du sous-système mémoire refusaient explicitement, faute de système de fichiers. `BackingKind::File` est maintenant honorée ; l'échange sur fichier attend un support persistant, un tmpfs ne pouvant pas servir de périphérique d'échange à lui-même.

**Socle**- [x] **1.** Chemins (`fs/path.hpp`) : découpage, canonicalisation, `.` et `..`,
  parcours à profondeur bornée et **sans aucune allocation**.
- [x] **2.** Nœuds (`fs/node.hpp`) : `Inode`, `NodeKind`, `InodeRef` qui compte les détenteurs.
- [x] **3.** Contrat de pilote (`fs/file_system.hpp`) : racine, nom, destruction.
- [x] **4.** Table de montage et résolution (`fs/vfs.hpp`) : le montage le plus spécifique gagne, et le pilote ne reçoit qu'un chemin relatif à sa racine.
- [x] **5.** Fichiers ouverts : inode, curseur, mode.
- [x] **6.** Façade `Vfs` : `Resolve`, `Open`, `Create`, `MakeDirectory`,
  `Remove`, `Stat`, `ReadDirectory`, `Mount`, `Unmount`.
- [ ] **7.** Registre des pilotes — inutile tant qu'il n'y a qu'un pilote ; à écrire avec le second.

**Premier pilote — le tmpfs**- [x] **8.** Stockage par trames (`fs/tmpfs.hpp`) : une trame par page, prises à l'ordre zéro, jamais contiguës.
- [x] **9.** Pilote tmpfs : répertoires, fichiers, troncature, suppression différée d'un fichier encore ouvert.
- [x] **10.** Quota obligatoire — un quota nul est refusé à la construction.
- [x] **11.** Montage de `/` en tmpfs au démarrage, avant les tests.

**Raccordement au sous-système mémoire**- [x] **12.** `BackingKind::File` honoré, par le contrat `PageProvider`
  (`memory/vmm/page_provider.hpp`) que le sous-système mémoire **déclare** et
  que le système de fichiers implémente.
- [x] **13.** Liens symboliques — résolution transparente par `Vfs::Resolve`,
  traversée plafonnée, distinction `stat` / `lstat`, cibles relatives. Écrits en prévision des noms de périphériques du [jalon 8](#todo-jalon8).
- [x] **14.** Tests — 4 en phase `Core`, 11 en phase `Late` ; 161 au total.
- [ ] **15.** `SwapBackend` adossé à un fichier — un tmpfs ne peut pas servir de périphérique d'échange : évincer ses propres pages dans ses propres fichiers serait circulaire. Attend un système de fichiers persistant.

**Suspendu à d'autres jalons**- [ ] **15.** Table de descripteurs par tâche — exige les fils du
  [§3.4](#ch-smp).
- [x] **16.** `devfs`, pour les commandes `device.*` et `driver.*` du userland — voir le [jalon 8](#todo-jalon8).
- [ ] **17.** Un pilote sur support persistant, quand il y aura un pilote de bloc.

<a id="todo-smp"></a>

#### 1.1.6. SMP multi-cœur & multi-threading — [détails](#smp-etat)

- [x] **1.** Modèle abstrait d'un CPU — [détails](#smp-1).
- [x] **2.** Détection des processeurs — [détails](#smp-2).
- [x] **3.** Backend `SmpBackend` — [détails](#smp-3).
- [x] **4.** Démarrage du cœur secondaire x86_64 *(trampoline 16 bits, INIT-SIPI-SIPI)
* — [détails](#smp-4).
- [x] **5.** Démarrage du cœur secondaire AArch64 *(PSCI)
* — [détails](#smp-5).
- [x] **6.** Démarrage des harts secondaires RISC-V *(SBI HSM)
* — [détails](#smp-6).
- [x] **7.** Initialisation commune d'un cœur secondaire — [détails](#smp-7).
- [x] **8.** Données per-CPU — [détails](#smp-8).
- [x] **9.** Interruptions inter-processeurs — [détails](#smp-9).
- [ ] **9 bis.** ASID / PCID — le *shootdown
* purge aujourd'hui le tampon entier faute d'étiquettes de contexte. Correct, mais coûteux : chaque invalidation du noyau efface aussi ce qu'un cœur avait mis en cache pour le reste. Voir [§3.4.0.8](#smp-reste).
- [x] **9 ter.** `PerCpu<T>` — une case par cœur, alignée sur une ligne de
  cache pour écarter le faux partage. Voir [§3.4.0.6](#smp-sched-livre).
- [x] **10.** Préemption *(compteur imbriqué dans `CpuLocal`)
* — [détails](#smp-10).
- [x] **11.** Séparation `ThreadContext` / `Thread` — [détails](#smp-11).
- [x] **12.** États d'un thread *(les six, transitions vérifiées)
* — [détails](#smp-12).
- [x] **13.** Thread de repos par cœur — [détails](#smp-13).
- [x] **14.** Ordonnanceur local — [détails](#smp-14).
- [x] **15.** Minuterie par cœur *(`HAL::Timer::InitLocal` : comparateur bancarisé sur ARM et RISC-V, timer du Local APIC calibré sur x86_64)
* — [détails](#smp-timer-livre).
- [x] **16.** Demande de rescheduling *(drapeau + IPI `Reschedule` + bascule en sortie d'interruption)
* — [détails](#smp-16).
- [x] **17.** Affinité CPU *(stricte : un cœur, pas un masque)
* — [détails](#smp-17).
- [ ] **18.** Migration des threads — [détails](#smp-18).
- [ ] **19.** Équilibrage de charge — [détails](#smp-19).
- [x] **20.** TLB shootdown *(avec attente des accusés)
* — [détails](#smp-20).
- [x] **21.** `Cpu::Relax()` — employé par les verrous, l'attente de démarrage, le *shootdown
* et le fil de repos — [détails](#smp-21).
- [x] **22.** Synchronisation SMP avancée *(atomiques et verrous éprouvés sous contention réelle, quatre cœurs)
* — [détails](#smp-22).
- [ ] **23.** STUB — [détails](#smp-23).
- [x] **24.** Architecture du contexte d'exécution *(`Thread` ne contient aucun registre : ils vivent dans `HAL::Thread::Context`)
* — [détails](#smp-24).
- [x] **25.** Première commutation de thread — [détails](#smp-25).
- [x] **26.** Première exécution multi-cœur — [détails](#smp-26).
- [ ] **27.** Tests SMP *(17 des 18 écrits ; manquent la migration et l'arrêt propre d'un cœur)
* — [détails](#smp-27).
- [ ] **28.** Critère de validation *(`make test` exige les 4 cœurs en ligne)
* — [détails](#smp-28).

L'ordre d'implémentation n'est pas libre : il est fixé en [§3.4.29](#smp-29), avec les deux corrections qu'une relecture y a rendues nécessaires.

<a id="todo-sched"></a>

##### Ordonnanceur modulaire et orienté objet — [détails](#smp-14)

Architecture modulaire, extensible et sûre entre cœurs de l'ordonnanceur sous forme d'objets C++23, dissociant la politique d'ordonnancement de l'exécution matérielle.

> **Cette liste est faite**, et son avertissement d'origine — « rien n'est réalisable aujourd'hui, tout dépend des étapes 8 à 13 » — s'est vérifié à la lettre : `PerCpu<T>`, la préemption, `Thread` et ses états ont bien dû venir d'abord. Le détail de ce qui a été écrit est en [§3.4.0.6](#smp-sched-livre).

- [x] **1.** Enums et structures du domaine (`sched/types.hpp`) — `ThreadState`, `Priority` (type fort, jamais un entier nu), `TimeSlice` (durée en ticks).

  > **À réconcilier avec le [§3.4.12](#smp-12)**, qui déclare six états là où cette liste en retient quatre. `Created` est un état réel — un fil construit mais jamais mis en file ; `Sleeping` se distingue de `Blocked` par ce qui le réveille : une échéance plutôt qu'un événement. Les replier au départ est défendable, mais ce doit être une décision, pas un écart entre deux listes.

- [x] **2.** Abstraction des politiques `SchedulerPolicy` (`sched/policy.hpp`) — `Enqueue(Thread&)`, `Dequeue() -> Option<RefMut<Thread>>`, `Yield(Thread&)`, `OnTick(Thread&) -> RescheduleHint`.

  > **Concept, et non classe virtuelle.** La règle du projet est écrite au [§3.6.2](#fs-couches) : table virtuelle là où l'ensemble se constitue à l'exécution, Concept là où le choix est connu à la compilation. Une politique d'ordonnancement se choisit à la construction du noyau, et `OnTick` est le chemin le plus chaud du système — une indirection y serait payée à chaque tick, sur chaque cœur. La politique devient donc un paramètre de type de `LocalScheduler`, comme `Paging` l'est d'`AddressSpace`.
  > `Option<RefMut<Thread>>` est en revanche exactement la bonne forme : c'est celle de `StaticVmaTable::Find`, et elle interdit le pointeur nul.

- [x] **3.** Politique priorités / tourniquet `PriorityRoundRobin`
  (`sched/policies/priority_rr.hpp`) — files par niveau de priorité, quantum de
  temps par fil.
- [x] **4.** Contrat du répartiteur `Scheduler` (`sched/scheduler.hpp`) — cycle
  de vie des fils, sélection, dispatching.
- [x] **5.** Ordonnanceur par cœur `LocalScheduler` (`sched/scheduler.hpp`)
  — une instance par cœur, atteinte par `CpuLocal`, qui **porte déjà son
  emplacement** (`m_scheduler`, `m_current_thread`, `m_idle_thread`).

  > **« Sans verrou global » ne veut pas dire « sans verrou ».** Une file locale
  > est touchée par un autre cœur dès qu'un fil y est réveillé ou migré : elle a
  > besoin de son propre verrou. Ce qu'on évite, c'est le verrou *unique*
  > partagé par tous les cœurs — pas la synchronisation.

- [x] **6.** Fil de repos (`sched/runtime.cpp`) — boucle basse
  consommation par cœur, `HAL::CPU::Halt()` étant déjà `hlt` / `wfi` / `wfi`
  selon l'architecture.
- [x] **7.** Commutation de contexte — les primitives existaient :
  `HAL::Thread::SwitchContext(Context
* from, Context
* to)` et
  `StartContext(Context
* to)`, écrites au portage initial et vérifiées sur les
  trois architectures. Il ne manque que l'appelant.
- [x] **8.** Multiplexage du tick (`HAL::Timer`) — le tick de la HAL décrémente
  le quantum du fil courant et lève le drapeau de réordonnancement. La minuterie
  est **par cœur** sur les trois architectures : comparateur bancarisé sur
  AArch64 et RISC-V, timer du Local APIC — calibré sur l'horloge murale — sur
  x86_64. `HAL::Timer::SetLocalHandler` porte le rappel commun à tous les cœurs.
  Voir [§3.4.0.9](#smp-timer-livre).
- [x] **9.** Point de bascule unique — `aura::kernel::sched::OnInterruptReturn()`,
  appelé en **sortie** d'interruption matérielle par les trois répartiteurs,
  consulte le drapeau et commute si la préemption est permise. Jamais au milieu :
  commuter depuis le gestionnaire de tick lui-même laisserait une pile
  d'interruption à demi déroulée. Un fil neuf démarre les interruptions ouvertes
  quelle que soit l'origine du basculement — sans quoi un fil élu depuis le
  répartiteur s'exécuterait masqué et ne pourrait plus être préempté.
- [x] **10.** Tests (phase `Smp`) — 12 écrits : transitions autorisées et interdites,
  équité du tourniquet, respect des priorités, bascule vers l'`IdleThread` quand
  la file se vide, retour au travail dès qu'un fil redevient prêt, minuterie des
  cœurs secondaires, et préemption d'un fil qui ne cède jamais la main.



<a id="todo-devices"></a>

#### 1.1.7. Modèle de périphériques

Aujourd'hui, chaque pilote fait sa propre loi : le PIC, le PIT, le GIC, le PLIC
et les trois consoles sont câblés en dur dans la HAL, sans rien de commun. Cela
tient tant qu'ils se comptent sur une main ; cela ne tient plus dès le premier
bus énumérable.

Deux jalons, et l'ordre entre eux n'est pas négociable — voir [§3.7](#ch-devices).

<a id="todo-jalon8"></a>

##### Jalon 8 — Modèle unifié dans le noyau et devfs — [détails](#dev-modele)

Aucune machinerie de privilège n'est nécessaire : ce jalon est réalisable
immédiatement, et il débloque à lui seul le support persistant et les commandes
`device.*` du shell. Le modèle vit dans `dev/`, à côté de l'énumérateur PCI, et
`dev/dev.hpp` en est le point d'entrée unique.

- [x] **1.** `Device` (`dev/device.hpp`) — l'instance détectée et ses
  ressources brutes : plages MMIO, ports, lignes d'interruption, spécificateur
  d'interruption Device Tree **brut** (non interprété, faute de domaine d'IRQ),
  identité `compatible` ou PCI. Objet plat, noms copiés, adresse stable.
- [x] **2.** `Driver` (`dev/driver.hpp`) — `Match(Device&)` et `Bind(Device&)`,
  virtuels ; tables d'appariement `MatchCompatible` et `MatchPci` (jokers
  `PCI_ANY`), sur le modèle de `of_device_id` et `pci_device_id`.
- [x] **3.** `Bus` (`dev/bus.hpp`) — `Scan()`, et la déclaration au registre
  de ce qu'il a trouvé ; chaque bus a une racine dans l'arborescence.
- [x] **4.** `DriverManager` (`dev/manager.hpp`) — registre, appariement dans
  les deux ordres d'arrivée, **liaison reportée** (`ProbeDeferred`, le
  `-EPROBE_DEFER` de Linux) rejouée après chaque liaison réussie, `Bind`
  appelé hors verrou (état `Probing`), retrait en cascade des descendants.
- [x] **5.** `PlatformBus` depuis le Device Tree (`dev/buses/platform_bus.hpp`)
  — un `Device` par nœud `compatible` non désactivé : enfants de la racine et
  d'un `simple-bus` à `ranges` vide. Les nœuds sous une traduction non
  identitaire sont comptés « hors de portée », jamais déclarés avec de fausses
  adresses. Correction associée : le blob Device Tree est désormais **réservé**
  dans la carte mémoire (il ne l'était sur aucune architecture).
- [ ] **6.** `PlatformBus` depuis l'ACPI sur x86_64 — les périphériques ACPI se
  décrivent en AML, qu'il faudrait interpréter ; seules les tables statiques
  (MADT, HPET) sont lisibles aujourd'hui.
- [x] **7.** `PciBus` (`dev/buses/pci_bus.hpp`) — traduit l'énumération
  existante sans la refaire ; l'arbre suit les ponts ; un BAR mémoire non placé
  (base nulle) n'est pas déclaré.
- [x] **8.** `lib::Span<T>` (`lib/span.hpp`), et `lib::BasicString<N>`
  (`lib/text.hpp`) pour fabriquer des noms sans allouer. `FixedString<N>` et
  `BasicText<N>` sont des alias de cette classe unique.
- [x] **9.** `DeviceError` (`dev/error.hpp`), traduit vers `FsError` par le seul
  devfs — qui gagne `NoDevice`, `IoError` et `InvalidArgument`.
- [x] **10.** `BlockDevice` (`dev/block_device.hpp`) — interface non virtuelle :
  alignement, bornes (sans débordement de `first + count`) et lecture seule
  vérifiés une fois, le pilote ne fournit que `DoRead` / `DoWrite`.
- [x] **11.** `CharDevice` (`dev/char_device.hpp`) — flux d'octets.
- [x] **12.** `DevFs` monté sur `/dev` (`fs/devfs.hpp`) — nœuds publiés par les
  pilotes seuls (`Create` refusé), accès bloc non alignés refusés, lecture
  au-delà de la fin à zéro. `Withdraw` **attend** les opérations en cours : un
  fichier ouvert sur un périphérique retiré rend `NoDevice`, sans jamais
  toucher un pilote détruit.
- [x] **13.** Noms conviviaux — `/dev/disk0` est un lien symbolique vers
  `/dev/ram0`, posé par le pilote au premier `diskN` libre.
- [ ] **14.** Projection d'un périphérique — un framebuffer qui implémente
  `PageProvider` se projette par le chemin écrit au [jalon 7](#todo-fs), sans
  une ligne de plus dans le sous-système mémoire, et sans exposer de `Read` ni
  de `Write` qui n'auraient pas de sens.
- [ ] **15.** `SysFs` monté sur `/sys` — l'arbre des périphériques exposé en
  répertoires. C'est de l'introspection, pas du fonctionnement : après le reste.
- [ ] **16.** Reprise des pilotes existants — GIC, PLIC, PIC, minuterie et
  consoles passent sous le modèle **sauf** ce dont l'amorçage a besoin avant
  lui : voir la note du [§3.7.5](#dev-noyau-minimal). *(partiel)* : la console
  est **exposée** en `/dev/console` sans être reprise.
- [x] **17.** Tests — 18 : `Span` et `BasicString` en phase `Core` ; 16 dans la
  nouvelle phase `Device` (appariement sur un gestionnaire isolé, liaison
  reportée, retrait en cascade, contrôles de bloc, `/dev` traversé par le VFS,
  retrait sous un fichier ouvert, traduction PCI et Device Tree). 284 au total
  sur x86_64, 259 sur AArch64 et RISC-V.

- [x] **18.** Motif commun à tous les pilotes (`dev/driver.hpp`) — un pilote
  n'écrit ni `Bind` ni `Unbind` : il écrit une `DriverInstance` (tables
  `COMPATIBLE` ou `PCI_IDS`, fabrique `Create` faillible, destructeur qui rend
  tout), et `InstanceDriver<T>` fait le reste ; le concept
  `DriverInstanceType` refuse à la compilation un pilote qui s'en écarte.
  Deux briques RAII l'accompagnent : `lib::Box<T>` (propriétaire unique,
  allocation faillible) et `fs::Publication` (un nœud `/dev` retiré à sa
  destruction).
- [x] **19.** Le PCI devient un pilote comme les autres — `PciHostBridge`
  (`dev/drivers/pci_host.hpp`) énumère à la liaison et déclare les fonctions ;
  au détachement il les retire, puis ses fenêtres ECAM sont démappées par le
  destructeur de leur `MmioRegion` (elles étaient jusqu'ici « jamais
  détruites »). `pci::Pci()` rend désormais une `Option`, et le modèle de
  périphériques est mis en service avant l'IOMMU.
- [x] **20.** Correction mise au jour par le point 19 :
  `AddressSpace::UnmapPages` démappait page par page une zone à support
  physique projetée en blocs de 2 Mio, et ignorait le refus du parcoureur —
  la zone quittait la table en laissant ses traductions actives. 286 tests
  sur x86_64, 261 sur AArch64 et RISC-V.

- [x] **21.** Pilotes essentiels, identiques sur les trois architectures
  (`dev/virtio/`, `dev/drivers/`) :
  - **cœur virtio 1.x** — contrat `virtio::Transport`, file « split » tenue dans
    une page DMA, négociation de §3.1.1 ; RAII `DmaAccess` (maître de bus,
    domaine IOMMU) et `Activation` (réinitialisation à la destruction) ;
  - **transport virtio-mmio** (fenêtres `virtio,mmio` du Device Tree, AArch64
    et RISC-V) et **transport virtio-pci moderne** (capacités vendor, x86_64).
    Chacun déclare un `Device` `virtio,device<ID>` — le binding officiel — que
    les pilotes de périphérique apparient par leur table `COMPATIBLE` ;
  - **virtio-blk** → `/dev/vda`, `/dev/disk1` : le premier stockage persistant ;
  - **virtio-rng** → `/dev/hwrng` : l'entropie de l'hôte ;
  - **rtc** → `/dev/rtc` : l'horloge murale de la HAL, en texte ISO 8601.

  Les pilotes virtio ont besoin de l'allocateur DMA, mis en service après le
  modèle : leur liaison rend `ProbeDeferred`, et `kmain` appelle
  `RetryDeferred` une fois le DMA prêt. Limites assumées : interface legacy
  refusée (d'où `-global virtio-mmio.force-legacy=false`), files par
  scrutation faute de domaines d'interruptions et de MSI-X. Le Makefile
  branche un disque d'un mébioctet signé `AURAOS-DISK-v1` (recréé à chaque
  `make test`, conservé par `make run`) et une source d'entropie. 291 tests
  sur x86_64, 266 sur AArch64 et RISC-V.

Pilotes intégrés, tous tirés d'une `DriverInstance` : `mem` (`null`, `zero`,
`full`), `console`, `ramdisk` (disque en RAM d'un mégaoctet, trames non
contiguës), `rtc`, `pci-host`, `virtio-mmio`, `virtio-pci`, `virtio-blk`,
`virtio-rng`. Prochaine étape
naturelle : un système de fichiers persistant au-dessus de `/dev/vda`, puis
l'échange sur fichier du jalon 6.

<a id="todo-jalon9"></a>

##### Jalon 9 — Pilotes en espace utilisateur — [détails](#dev-isolation)

La cible : un noyau sans pilote de périphérique, où chaque pilote est un
processus isolé. Elle suppose quatre mécanismes que le noyau n'a pas encore, et
un cinquième dont l'absence rendrait l'isolation **fictive**.

- [ ] **1.** Ring 3 / EL0, appels système, espaces d'adressage utilisateur —
  préalable absolu, voir [§1.1.8](#todo-reste).
- [ ] **2.** Processus, au-dessus des fils du [§3.4](#ch-smp).
- [ ] **3.** IPC, sous deux formes distinctes — voir [§3.6.5](#fs-kinds) :
  un **tube** (`NodeKind::Pipe`) pour la livraison d'interruptions du noyau vers
  le pilote, flux asynchrone à sens unique ; une **socket locale**
  (`NodeKind::Socket`) pour le dialogue bidirectionnel avec le `DeviceManager`.
  Le tube d'interruptions doit **saturer plutôt qu'empiler** : savoir qu'il y a
  eu au moins une interruption suffit, et une file sans fin ferait croître la
  mémoire du noyau au rythme d'un pilote lent.
- [ ] **4.** Capacités — un jeton non falsifiable désignant une plage MMIO, une
  ligne d'interruption ou un tampon DMA. Sans elles, « donner un périphérique à
  un processus » revient à lui donner la machine.
- [ ] **5.** Projection MMIO en `Privilege::User` — `MemoryAttributes` porte
  déjà le champ ; `MapDevice` le force aujourd'hui à `Kernel`.
- [ ] **6.** Livraison d'interruption à un processus — le noyau acquitte le
  contrôleur, le processus n'y touche jamais.
- [ ] **7.** **IOMMU réelle.** L'abstraction existe depuis le
  [jalon 5](#todo-jalon5), avec `NoIommu` pour seule implémentation. Un pilote
  utilisateur qui programme un contrôleur DMA sans IOMMU écrit **n'importe où
  en mémoire physique** : son isolation ne serait qu'un décor. Voir
  [§3.7.6](#dev-isolation).
- [ ] **8.** `DeviceManager` userland — voir [§1.2](#todo-userland).
- [ ] **9.** Premier pilote isolé, choisi pour être sans danger : un pilote de
  périphérique sans DMA.

<a id="todo-reste"></a>

#### 1.1.8. Au-delà du noyau actuel

- [ ] Passage en Ring 3 / EL0, appels système, espaces d'adressage utilisateur.
- [ ] Processus, au-dessus des fils du [§3.4](#ch-smp).

---


<a id="todo-userland"></a>

### 1.2. Le userland

Le userland est aujourd'hui un **catalogue d'intentions** : 43 fichiers de
commandes existent et se compilent, mais ne contiennent qu'un commentaire
décrivant ce que la commande devra faire. Rien n'est exécutable — voir
[§4](#ch-userland) pour l'inventaire exact.

L'ordre ci-dessous n'est pas libre : la moitié des commandes prévues suppose des
sous-systèmes que le noyau n'a pas encore.

- [ ] **1.** `UserlandMain` — le point d'entrée. Le noyau l'appelle déjà s'il existe :
  le symbole est déclaré faible dans `kernel/src/main.cpp`, et l'éditeur de liens
  le résout à zéro tant que le userland ne le définit pas.
- [ ] **2.** Enregistrement des commandes — `userland/include/shell/register_command.hpp`
  ne contient qu'un `namespace` vide. Le mécanisme peut reprendre celui du
  framework de tests : une section dédiée remplie à la compilation, sans
  constructeur statique.
- [ ] **3.** Boucle de lecture — lecture de ligne, découpage en arguments,
  historique. Elle ne dépend que de la console, déjà disponible.
- [ ] **4.** Commandes autonomes — `help`, `clear`, `date`, `sleep`, `test`,
  `system.info`, `memory.info`, `system.uptime`, `system.reboot`,
  `system.poweroff` : toutes réalisables avec ce que le noyau expose aujourd'hui.
- [ ] **5.** Commandes de tâches — `task.list`, `task.info`, `task.kill`,
  `task.manager` : elles supposent les fils d'exécution du
  [§3.4](#ch-smp).
- [ ] **6.** Appels système et passage en Ring 3 / EL0 — sans quoi le userland
  reste du code noyau qui en porte seulement le nom.
- [ ] **7.** Système de fichiers — les dix-sept commandes `file.*`,
  `directory.*`, `disk.*`, plus `copy`, `move`, `remove` et `rename`, n'ont
  aucun sens avant lui.
- [ ] **8.** Pilotes et périphériques — `device.*` et `driver.*` deviennent une
  simple lecture de `/dev` et `/sys` dès le [jalon 8](#todo-jalon8) : le shell
  n'a pas besoin d'un appel système dédié pour lister des périphériques, un
  parcours de répertoire suffit. C'est tout l'intérêt de les exposer en fichiers.
- [ ] **9.** Comptes utilisateurs — `user.*` suppose une notion d'identité, donc
  des processus, donc le Ring 3.

**Le `DeviceManager`, une fois les processus disponibles**Le serveur central du userland, et le premier programme qui ne soit pas une
commande. Il suppose tout ce que le [jalon 9](#todo-jalon9) énumère.

- [ ] **10.** Réception des annonces du noyau — un périphérique apparaît, le
  noyau le signale par IPC. Rien de plus : le noyau ne décide pas quel pilote
  lancer, il n'en connaît aucun.
- [ ] **11.** Table des correspondances — quel binaire pour quel identifiant de
  matériel. Elle vit en userland, dans un fichier, et se modifie sans
  recompiler le noyau. C'est là toute la différence avec le
  [jalon 8](#todo-jalon8).
- [ ] **12.** Lancement d'un processus pilote, avec pour seul bagage les
  capacités du périphérique qui le concerne.
- [ ] **13.** Surveillance — un pilote qui meurt est relancé, et le
  périphérique reste décrit. Un pilote noyau qui meurt emporte la machine ; c'est
  le bénéfice concret de l'isolation, et il ne s'obtient pas autrement.
- [ ] **14.** Publication dans le système de fichiers — le `DeviceManager`
  expose ce qu'il gère, et les applications parlent au pilote par IPC sans
  jamais savoir lequel c'est.


<a id="ch-vue-ensemble"></a>

## 2. Vue d'ensemble

Ce chapitre situe les deux moitiés du projet l'une par rapport à l'autre. Le
détail du noyau occupe le [§3](#ch-noyau), celui du userland le
[§4](#ch-userland).


<a id="ch-noyau-et-userland"></a>

### 2.1. Noyau et userland

Le système se sépare en deux moitiés, et cette séparation gouverne aussi bien
l'arborescence du dépôt que l'ordre d'édition de liens.

| | Le noyau | Le userland |
| --- | --- | --- |
| Rôle | faire la transition entre le matériel et le logiciel | rendre le système utilisable |
| Connaît | l'architecture, les registres, les tables de pages | la seule HAL |
| Privilège visé | Ring 0, EL1, mode S | Ring 3, EL0, mode U |
| État | trois architectures portées, sous-système mémoire complet | catalogue de commandes, rien d'exécutable |
| Détail | [§3](#ch-noyau) | [§4](#ch-userland) |

Le noyau expose une HAL identique sur x86_64, AArch64 et RISC-V ; le userland
s'appuie sur elle sans jamais savoir laquelle des trois s'exécute sous lui.

> **La séparation de privilèges n'existe pas encore.** Le userland est
> aujourd'hui compilé avec les en-têtes du noyau et s'exécute au même niveau que
> lui : « userland » désigne pour l'instant une séparation de **sources**, pas de
> privilèges. Le passage en Ring 3 / EL0 est inscrit en
> [§1.2](#todo-userland), étape 6.

---


<a id="mod-tree"></a>

### 2.2. Arborescence du dépôt

Le dépôt sépare les deux moitiés du système dès le premier niveau : `kernel/`
d'un côté, `userland/` de l'autre, sans qu'aucun fichier n'appartienne aux deux.

```
kernel/                     le noyau : seul à connaître le matériel
  src/main.cpp              kmain() : séquence de démarrage, identique aux trois architectures
  include/
    std/                    <cstdint>, <cstddef>, <cstdarg>, <type_traits>, <utility>,
                            <new>, <concepts>, <bit>, <functional> — freestanding (§3.3.16)
    hal/                    l'interface que le userland voit : la seule API stable
    cpu/                    identité des processeurs et registre de topologie
    lib/                    Option, Result, Ref, conteneurs, chaînes (text.hpp)
    memory/                 core, sync, pma, vmm, heap, dma, mmio
    kernel/                 services du noyau indépendants du matériel
    test/                   framework de tests exécutés au démarrage
    arch/<arch>/            descriptions de registres, publiques mais spécifiques
  src/
    core/                   console formatée, panic, mémoire, BootInfo,
                            lecteur de Device Tree partagé par ARM et RISC-V
    cpu/                    construction de la table de topologie
    lib/                    implémentations non modélisées
    memory/                 le sous-système mémoire, un répertoire par étage
    test/                   lanceur de tests et suites du noyau
    arch/<arch>/            implémentation de la HAL pour une architecture
      boot/                 assembleur de démarrage, vecteurs, commutation de contexte
      include/              en-têtes privés à l'architecture (GDT, IDT, PIC, GIC, ACPI…)
      arch.mk               chaîne de compilation, drapeaux, script de liens, QEMU
      linker.ld             disposition mémoire de l'image

userland/                   la couche au-dessus, sans accès direct au matériel
  include/
    version.hpp             nom et version du système
    shell/                  enregistrement des commandes (encore vide)
    std/                    trois en-têtes aujourd'hui inatteignables (§4)
  src/shell/commands/       43 commandes, à l'état de catalogue
  assets/fonts/             polices TrueType/OpenType embarquées dans l'image

tools/fonts/                générateur de la police intégrée (docs/FONTS.md)
Makefile                    construction et test des trois architectures
grub.cfg                    configuration GRUB2 de l'image ISO x86_64
```

> Le sens de dépendance est imposé par la construction, et pas seulement par
> convention : le noyau est **lié partiellement avant** que le userland n'entre
> en jeu, ce qui interdit toute référence du noyau vers le userland. Voir
> [§4](#ch-userland).

<a id="ch-noyau"></a>

## 3. Le noyau

Tout ce chapitre décrit du code qui s'exécute au niveau le plus privilégié —
Ring 0, EL1 ou mode superviseur — et qui est le seul à connaître le matériel.

Les sections [3.1](#ch-amorçage) à [3.3](#modules) décrivent ce qui est
**écrit** ; les sections [3.4](#ch-smp) et [3.5](#ch-numa) ce qui est **conçu**et pas encore écrit.

<a id="ch-amorçage"></a>

### 3.1. Amorçage (Multiboot2 / GRUB2)

Pour que le noyau soit chargé par GRUB2 sur une machine x86, il faut utiliser le standard **Multiboot2**. 


<a id="ch-le-processus-de-démarrage"></a>

#### 3.1.1. Le processus de démarrage
1. **BIOS / UEFI** : Le firmware de la carte mère initialise le matériel de base et charge le bootloader (GRUB2) depuis le disque.
2. **GRUB2** : Il lit le fichier `grub.cfg`, trouve notre fichier `kernel.bin` et le charge en mémoire.
3. **Détection Multiboot2** : GRUB2 scanne les 32768 premiers octets du noyau à la recherche d'un **Magic Number** (`0xE85250D6`). S'il le trouve, il sait comment démarrer le noyau.
4. **État initial** : GRUB passe la main à notre noyau. À ce moment précis, le processeur est en **mode protégé 32-bits**, les interruptions sont désactivées, la pagination est désactivée, et le registre `EAX` contient le Magic Number Multiboot2 (preuve que GRUB a bien fait son travail). `EBX` pointe vers une structure de données (Multiboot Information) contenant la carte de la mémoire (Memory Map).
5. **Le Trampoline (Bootstrap OS)** : Puisque notre noyau est compilé en 64-bits (`x86_64`), le processeur ne peut pas exécuter le code C++ tout de suite. Notre fichier d'entrée en assembleur (`boot.asm`) doit :
   - Créer des tables de pages temporaires (PML4, PDPT, PD) pour mapper le premier Giga-octet de RAM.
   - Activer le PAE (Physical Address Extension) dans `CR4`.
   - Activer le mode 64-bits (Long Mode) dans le registre `EFER`.
   - Activer la pagination dans `CR0`.
   - Charger une GDT 64-bits temporaire.
   - Faire un saut lointain (`jmp far`) pour purger le pipeline et entrer officiellement en 64-bits.
   - Appeler notre fonction C++ `kmain()`.

---


<a id="ch-registres"></a>

### 3.2. Architectures et registres


<a id="arch-x86"></a>

#### 3.2.1. Architecture x86_64


<a id="ch-l-interrupt-descriptor-table-idt-entrée-64-bits"></a>

##### 3.2.1.1. L'Interrupt Descriptor Table (IDT) - Entrée 64-bits

Chaque entrée de l'IDT (Gate) prend 16 octets pour stocker les adresses de routine sur 64 bits.

| Bits | Description |
| --- | --- |
| 0 - 15 | **Offset Low** : Bits 0-15 de l'adresse de la routine (ISR). |
| 16 - 31 | **Sélecteur** : Sélecteur du segment de code dans la GDT (ex: 0x08). |
| 32 - 34 | **IST** : Interrupt Stack Table offset. Index pour changer de pile (0 si inutilisé). |
| 35 - 39 | **Réservé** : Doit être à 0. |
| 40 - 43 | **Type** : Type de porte (0xE = Interrupt Gate, 0xF = Trap Gate). |
| 44 | **S (Storage)** : 0 pour les portes d'interruption/trap. |
| 45 - 46 | **DPL** : Descriptor Privilege Level (00 = Kernel, 11 = User). |
| 47 | **P (Present)** : Doit être à 1. |
| 48 - 63 | **Offset Mid** : Bits 16-31 de l'adresse de la routine. |
| 64 - 95 | **Offset High** : Bits 32-63 de l'adresse de la routine. |
| 96 - 127 | **Réservé** : Doit être à 0. |


<a id="ch-le-registre-efer-extended-feature-enable-registe"></a>

##### 3.2.1.2. Le registre EFER (Extended Feature Enable Register)

Un registre spécifique au modèle (MSR 0xC0000080) vital pour activer le 64-bits.

| Bit | Nom | Description |
| --- | --- | --- |
| 0 | **SCE** | System Call Extensions : Active les instructions `syscall`/`sysret`. |
| 8 | **LME** | Long Mode Enable : Demande le passage en 64-bits (activé avant la pagination). |
| 10 | **LMA** | Long Mode Active : Le CPU met ce bit à 1 quand le Long Mode est opérationnel. |
| 11 | **NXE** | No-Execute Enable : Active la protection de la mémoire contre l'exécution (bit NX dans les pages). |


<a id="ch-le-registre-de-contrôle-0-cr0"></a>

##### 3.2.1.3. Le Registre de Contrôle 0 (CR0)

Contrôle les modes de fonctionnement fondamentaux du CPU.

| Bit | Nom | Description |
| --- | --- | --- |
| 0 | **PE** | Protection Enable : 1 = Mode protégé (32/64 bits), 0 = Mode réel (16 bits). |
| 1 | **MP** | Monitor Coprocessor : Interagit avec l'instruction `WAIT`. |
| 2 | **EM** | Emulation : Définit si le FPU (coprocesseur mathématique) est émulé. |
| 16 | **WP** | Write Protect : Interdit au Ring 0 d'écrire dans des pages en lecture seule (vital pour la sécurité). |
| 31 | **PG** | Paging : 1 = Pagination activée (la MMU traduit les adresses virtuelles en physiques). |


<a id="ch-le-registre-de-contrôle-3-cr3"></a>

##### 3.2.1.4. Le Registre de Contrôle 3 (CR3)

| Bits | Description |
| --- | --- |
| 0 - 2 | Flags de cache (PWT, PCD). |
| 12 - 51 | **Adresse Physique** de la table PML4 (Page Map Level 4). Le CPU lit ce registre à chaque accès mémoire pour la traduction. |


<a id="ch-le-registre-rflags"></a>

##### 3.2.1.5. Le Registre RFLAGS

| Bit | Nom | Description |
| --- | --- | --- |
| 0 | **CF** | Carry Flag : Retenue mathématique. |
| 6 | **ZF** | Zero Flag : Résultat d'une opération valant zéro. |
| 9 | **IF** | Interrupt Enable Flag : 1 = Le CPU accepte les interruptions masquables (clavier, timer). 0 = Ignorées (`cli`). |
| 12 - 13 | **IOPL** | I/O Privilege Level : Niveau requis pour utiliser les instructions `in`/`out` (0 = Kernel). |

---


<a id="arch-arm"></a>

#### 3.2.2. Architecture AArch64 (ARMv8)

Contrairement au x86, ARM utilise un modèle d'**Exception Levels (EL)** :
- **EL0** : Applications Utilisateur (Ring 3 x86).
- **EL1** : Noyau OS (Ring 0 x86).
- **EL2** : Hyperviseur.
- **EL3** : Firmware sécurisé (TrustZone).

Notre HAL doit configurer le noyau pour tourner en **EL1**.


<a id="ch-registre-sctlr-el1-system-control-register"></a>

##### 3.2.2.1. Registre SCTLR_EL1 (System Control Register)

Contrôle les fonctionnalités architecturales globales au niveau d'exception 1.

| Bit | Nom | Description |
| --- | --- | --- |
| 0 | **M** | MMU Enable : Active la pagination pour EL0/EL1. |
| 1 | **A** | Alignment Check : Génère une exception si un accès mémoire n'est pas aligné. |
| 2 | **C** | Data Cache : Active le cache de données. |
| 12 | **I** | Instruction Cache : Active le cache d'instructions. |
| 25 | **EE** | Exception Endianness : 0 = Little-endian, 1 = Big-endian. |


<a id="ch-pstate-process-state-spsr-saved-program-status-r"></a>

##### 3.2.2.2. PSTATE (Process State) / SPSR (Saved Program Status Register)

Contient l'état actuel du processeur (équivalent au RFLAGS du x86).

| Bits | Nom | Description |
| --- | --- | --- |
| 0 - 3 | **Mode** | Indique le niveau d'exception actuel (ex: `0b0101` = EL1h). |
| 4 | **nRW** | Execution state : 0 = AArch64, 1 = AArch32. |
| 6 | **F** | FIQ mask : 1 = Désactive les Fast Interrupts. |
| 7 | **I** | IRQ mask : 1 = Désactive les interruptions normales. |
| 8 | **A** | SError mask : 1 = Masque les erreurs asynchrones système. |
| 9 | **D** | Debug mask : 1 = Désactive les exceptions de débogage. |
| 28 - 31 | **NZCV** | Flags arithmétiques : N (Négatif), Z (Zéro), C (Carry), V (Overflow). |


<a id="ch-vbar-el1-vector-base-address-register"></a>

##### 3.2.2.3. VBAR_EL1 (Vector Base Address Register)

Sur ARM, il n'y a pas d'IDT avec des descripteurs complexes. VBAR_EL1 pointe simplement vers l'adresse de base d'une table dans le code source. Chaque type d'exception à un offset fixe (tous les 0x80 octets) depuis cette adresse.

| Bits | Description |
| --- | --- |
| 11 - 63 | **Adresse de base** : Pointeur physique/virtuel vers la table des vecteurs d'exceptions EL1. Les bits 0-10 sont réservés (la table doit être alignée sur 2 Ko). |


<a id="ch-tcr-el1-translation-control-register"></a>

##### 3.2.2.4. TCR_EL1 (Translation Control Register)

Configure la structure de la pagination (MMU) sur ARM, qui gère deux espaces simultanés (TTBR0 pour l'espace User, TTBR1 pour l'espace Kernel).

| Bits | Nom | Description |
| --- | --- | --- |
| 0 - 5 | **T0SZ** | Taille de l'espace d'adressage User (TTBR0). Calcule la taille : `2^(64 - T0SZ)`. |
| 14 - 15 | **TG0** | Granularité User : 00 = 4 Ko, 01 = 64 Ko, 10 = 16 Ko. |
| 16 - 21 | **T1SZ** | Taille de l'espace d'adressage Kernel (TTBR1). |
| 30 - 31 | **TG1** | Granularité Kernel : 10 = 4 Ko, 11 = 64 Ko, 01 = 16 Ko. |

---


<a id="arch-riscv"></a>

#### 3.2.3. Architecture RISC-V 64 bits (RV64)

RISC-V raisonne, comme ARM, en niveaux de privilège, mais il n'en compte que
trois — et surtout, celui du dessus reste **résident** pendant toute la vie du
système :

- **U** (User) : applications utilisateur (Ring 3 x86, EL0 ARM).
- **S** (Supervisor) : noyau (Ring 0 x86, EL1 ARM).
- **M** (Machine) : firmware. Il ne se retire pas après le démarrage : il
  continue de rendre des services au noyau à travers la **SBI**.

C'est la différence de fond avec les deux autres portages. Là où GRUB et le
firmware ARM disparaissent une fois la main passée, OpenSBI reste là : le noyau
lui demande de programmer la minuterie, d'éteindre la machine ou de réveiller
un cœur, par l'instruction `ecall`.


<a id="riscv-hart"></a>

##### 3.2.3.1. Le hart d'amorçage n'est pas le hart 0

C'est la conséquence la plus contre-intuitive de cette résidence du firmware, et
elle a coûté un démarrage entièrement muet.

Le stub filtrait initialement sur `hartid == 0` et parquait tous les autres. Or
**c'est OpenSBI qui choisit le hart qu'il démarre**, et rien ne l'oblige àprendre le zéro : avec quatre harts, il annonce couramment `Boot HART ID : 3`.Le seul hart en vie était donc parqué, et la machine ne disait plus rien —
aucun message, aucune faute, rien à déboguer.

Le premier arrivé revendique désormais le rôle par un `amoswap` sur un drapeau
en `.data`, quel que soit son numéro. La revendication atomique couvre du même
coup le cas d'un firmware qui relâcherait *tous
* les harts au même point
d'entrée, ce qui existe sur d'autres plateformes.

> Le drapeau est en `.data` et non en `.bss` : il est consulté **avant**
> l'effacement de `.bss`, qui n'a pas encore eu lieu à ce point du stub.

Ce défaut serait resté invisible avec `-smp 1`, où le hart d'amorçage est
toujours le zéro. Il n'est apparu que le jour où les tests sont passés à quatre
cœurs — voir [§5.6](#build-smp).


<a id="ch-le-registre-satp-supervisor-address-translation"></a>

##### 3.2.3.2. Le registre SATP (Supervisor Address Translation and Protection)

`satp` réunit en un seul registre ce que le x86 répartit entre `CR0.PG` et
`CR3` : écrire un mode non nul active la pagination immédiatement.

| Bits | Nom | Description |
| --- | --- | --- |
| 0 - 43 | **PPN** | Numéro de page physique de la table racine (l'adresse divisée par 4096). |
| 44 - 59 | **ASID** | Identifiant d'espace d'adressage, pour éviter de purger tout le TLB. |
| 60 - 63 | **MODE** | 0 = pas de traduction, 8 = Sv39 (3 niveaux), 9 = Sv48 (4 niveaux). |


<a id="ch-entrée-de-table-de-pages-sv39"></a>

##### 3.2.3.3. Entrée de table de pages Sv39

| Bits | Nom | Description |
| --- | --- | --- |
| 0 | **V** | Valid : l'entrée est utilisable. |
| 1 | **R** | Readable. |
| 2 | **W** | Writable (interdit sans R). |
| 3 | **X** | Executable. |
| 4 | **U** | Accessible depuis le mode utilisateur. |
| 5 | **G** | Global : non invalidée lors d'un changement d'ASID. |
| 6 | **A** | Accessed : mis à 1 au premier accès, ou faute selon les implémentations. |
| 7 | **D** | Dirty : mis à 1 à la première écriture. |
| 10 - 53 | **PPN** | Numéro de page physique visé. |

Une entrée dont **R, W et X sont tous nuls** ne décrit pas une page : elle
pointe vers la table du niveau inférieur. C'est ce qui distingue une feuille
d'un nœud, là où x86 utilise un bit dédié (PS) et ARM le bit 1.


<a id="ch-le-registre-sstatus"></a>

##### 3.2.3.4. Le registre SSTATUS

| Bit | Nom | Description |
| --- | --- | --- |
| 1 | **SIE** | Supervisor Interrupt Enable : équivalent de `IF` (x86) ou du masque `I` (ARM). |
| 5 | **SPIE** | Valeur qu'avait SIE avant la trappe, restaurée par `sret`. |
| 8 | **SPP** | Mode d'où venait la trappe : 0 = U, 1 = S. |
| 18 | **SUM** | Autorise le noyau à lire les pages marquées « utilisateur ». |
| 19 | **MXR** | Rend lisibles les pages seulement exécutables. |


<a id="ch-le-registre-scause"></a>

##### 3.2.3.5. Le registre SCAUSE

Il n'existe ni IDT ni table de vecteurs : en mode direct, **toutes** les causes
arrivent sur l'unique adresse inscrite dans `stvec`, et c'est `scause` qui dit
ce qui s'est produit.

| Bits | Description |
| --- | --- |
| 63 | 1 = interruption asynchrone, 0 = exception synchrone. |
| 0 - 62 | Code de la cause. |

| Code | Interruption (bit 63 = 1) | Exception (bit 63 = 0) |
| --- | --- | --- |
| 1 | Logicielle | Accès instruction interdit |
| 2 | — | Instruction illégale |
| 5 | **Minuterie** | Accès en lecture interdit |
| 9 | **Externe (PLIC)** | `ecall` depuis le mode S |
| 12 | — | Faute de page (instruction) |
| 13 | — | Faute de page (lecture) |
| 15 | — | Faute de page (écriture) |

Les registres compagnons sont `sepc` (adresse de reprise), `stval` (adresse ou instruction fautive) et `sscratch` (brouillon réservé au noyau).

---


<a id="modules"></a>

### 3.3. Modules implémentés

Ce chapitre décrit ce qui est **réellement écrit** dans le noyau. Ce qui est
seulement conçu se trouve aux chapitres [6](#smp-etat) et [3.5.1](#numa-role).


<a id="mod-hal"></a>

#### 3.3.1. La HAL (`kernel/include/hal/`)

| Module | Rôle | x86_64 | AArch64 | RISC-V 64 |
| --- | --- | --- | --- | --- |
| `cpu` | Arrêt, masquage des interruptions, identification | GDT + TSS, CPUID, `cli`/`sti` | EL1 + SCTLR_EL1, MIDR_EL1, `daifset`/`daifclr` | mode S, `sstatus.SIE`, identité via SBI |
| `interrupt` | Table des vecteurs, contrôleur, routage définitif (`InitRouting`) | IDT 64 bits, PIC 8259A à l'amorçage puis **IO-APIC + Local APIC** | VBAR_EL1 + **GICv2 ou GICv3**, reconnu à l'exécution | `stvec` + PLIC |
| `mmu` | Pagination, `Map`/`Unmap`/`SetFlags` | PML4 → PDPT → PD → PT (CR3) | L0 → L3 (TTBR0/TTBR1, MAIR, TCR) | **Sv39 (3 niveaux) ou Sv48 (4)**, au choix de la compilation (`satp`) |
| `timer` | Horloge murale, minuterie par cœur (`InitLocal`), horloge monotone (`Nanoseconds`) | PIT 8254 sur l'IRQ 0 + timer du Local APIC par cœur + **HPET** pour la haute résolution | Generic Timer `CNTV_*_EL0` sur le PPI 27, un par cœur ; `CNTVCT_EL0` pour la haute résolution | CSR `time` + `sbi_set_timer`, un comparateur par hart |
| `io` | Accès aux périphériques | `in`/`out` + MMIO | MMIO seul (`HasPortIo()` renvoie `false`) | MMIO seul |
| `thread` | Contexte matériel d'un fil | pile + rbx/rbp/r12-r15 | pile + x19-x30 | pile + ra/s0-s11 |
| `console` | Diagnostic précoce | VGA texte 80x25 + UART 16550 | UART PL011 | UART NS16550A projeté en mémoire |
| `boot_info` | Carte mémoire et liste des processeurs, normalisées | tags Multiboot2, puis MADT via le RSDP ACPI | Device Tree aplati (`/memory`, `/cpus`) | Device Tree aplati (`/memory`, `/cpus`) |

Trois façons très différentes de recevoir la main s'y trouvent réunies : sur
x86_64, le noyau est un exécutable Multiboot2 que GRUB2 charge en mode protégé 32 bits, à charge pour lui de passer en Long Mode ; sur AArch64, le firmware saute directement sur l'image, éventuellement à un niveau d'exception trop élevé ; sur RISC-V, un firmware en mode machine (OpenSBI) reste résident et continue de rendre des services au noyau, qui s'exécute en mode superviseur.

`HAL::EarlyInit()` absorbe ces trois protocoles ; le reste de `kmain()` est
identique.


<a id="mod-cpu"></a>

#### 3.3.2. La topologie des processeurs (`cpu/`)

Le module `cpu/` répond à une seule question, mais elle conditionne tout le SMP :
**comment le noyau nomme-t-il un cœur ?**Chaque architecture a sa réponse, et aucune n'est utilisable telle quelle :

| | Identifiant matériel | Forme | Continu ? |
| --- | --- | --- | --- |
| x86_64 | APIC ID (`CPUID.1:EBX[31:24]`) | 8 bits, ou 32 en x2APIC | non — `0, 2, 4, 8` sur une machine à SMT désactivé |
| AArch64 | affinité de `MPIDR_EL1` | hiérarchique, `Aff3.Aff2.Aff1.Aff0` | non — `0x0, 0x1, 0x100, 0x101` avec deux clusters |
| RISC-V | numéro de hart | entier | non — le hart 0 peut être un cœur de service |

Employer ces valeurs comme indices de tableau, c'est écrire hors bornes à la
première machine qui ne commence pas à zéro. Le noyau les traduit donc une fois
pour toutes, à l'amorçage, en identifiants logiques **denses** : `CpuId`.


<a id="ch-deux-types-précisément-pour-qu-ils-ne-se-confond"></a>

##### 3.3.2.1. Deux types, précisément pour qu'ils ne se confondent pas

`CpuId` et `HardwareCpuId` sont deux classes distinctes, toutes deux réduites à
un entier. Elles ne se convertissent pas l'une en l'autre : passer un numéro de
hart là où un `CpuId` est attendu ne compile pas. C'est exactement l'erreur que
la section vise à rendre impossible, et le seul moyen fiable de l'empêcher est
que le compilateur la refuse — un commentaire ne l'aurait pas fait.

La traduction dans les deux sens appartient à `CpuTopology`, et à elle seule :
`Lookup(HardwareCpuId) → Option<CpuId>` pour le sens que les couches génériques
empruntent, `CpuLocal::HardwareId()` pour celui dont les backends ont besoin
quand ils s'adressent réellement au matériel.


<a id="ch-l-invariant-central-le-c-ur-d-amorçage-porte-tou"></a>

##### 3.3.2.2. L'invariant central : le cœur d'amorçage porte toujours `CpuId(0)`

Rien n'oblige le firmware à citer en premier le cœur qui exécute le noyau. La
table le place donc en tête d'office, puis numérote les autres dans l'ordre où
le firmware les déclare. Sur RISC-V, où OpenSBI choisit librement son hart
d'amorçage, l'effet est visible d'un démarrage à l'autre :

```
Boot HART ID : 0                     Boot HART ID : 3
[SMP] processeurs detectes : 4       [SMP] processeurs detectes : 4
      CPU 0   materiel 0x0  ...            CPU 0   materiel 0x3  (amorçage)
      CPU 1   materiel 0x1                 CPU 1   materiel 0x0
      CPU 2   materiel 0x2                 CPU 2   materiel 0x1
      CPU 3   materiel 0x3                 CPU 3   materiel 0x2
```

Le noyau démarre donc sur le cœur zéro *par construction*, et non par chance.


<a id="ch-cpulocal-ce-qu-un-c-ur-possède-en-propre"></a>

##### 3.3.2.3. `CpuLocal` : ce qu'un cœur possède en propre

Un `CpuLocal` par cœur, et un seul : identité, état d'avancement, pile noyau,
fil courant, fil de repos, ordonnanceur local, compteurs. Les objets sont
statiques et appartiennent à `CpuTopology` — ils ne sont jamais alloués,
libérés ni déplacés, ce qui est indispensable : un cœur secondaire aura besoin
du sien avant que le tas n'existe de son point de vue.

L'alignement est celui d'une ligne de cache. Deux cœurs qui incrémentent leurs
compteurs respectifs ne doivent pas se disputer la même ligne : c'est du faux
partage, invisible à la lecture du code et coûteux à l'exécution.

**Garanties SMP.** Un seul champ est lu ou écrit par un cœur autre que sonpropriétaire — `status`, que le cœur d'amorçage observe pour savoir où en est uncœur secondaire. Il est atomique. Tout le reste appartient au cœur propriétaire.

L'énumération s'appelle `CpuStatus` et non `CpuState` : ce dernier nom
désignerait tout aussi bien l'état logiciel complet du cœur, qui est `CpuLocal`.


<a id="ch-d-ou-vient-la-liste-des-processeurs"></a>

##### 3.3.2.4. D'où vient la liste des processeurs

`HAL::BootInfo` porte désormais, à côté de la carte mémoire, la liste des cœurs
déclarés par le firmware. Les trois sources n'ont rien en commun :

- **x86_64** — GRUB2 recopie le RSDP ACPI dans un tag Multiboot2 (14 ou 15). Le
  noyau y suit le RSDT ou le XSDT jusqu'à la table `APIC` (la MADT), et en lit
  les enregistrements *Local APIC
* (type 0) et *Local x2APIC
* (type 9). Le
  module `arch/x86_64/acpi.cpp` n'implémente pas l'ACPI : il n'y a ni
  interpréteur AML ni gestion d'énergie, seulement les deux choses sans
  lesquelles le SMP est impossible — l'énumération des cœurs et l'adresse du
  Local APIC, dont le jalon suivant aura besoin.
- **AArch64 et RISC-V** — les nœuds `/cpus/cpu@N` du Device Tree, dont le `reg`
  porte l'affinité MPIDR ou le numéro de hart, et dont le `status` peut déclarer
  le cœur inutilisable (`disabled`, `fail`).

Un cœur déclaré mais non démarrable reste dans la table : le retirer décalerait
la numérotation logique, et le noyau ne saurait plus dire *lequel
* manque.

Faute de source exploitable, la HAL inscrit le seul cœur dont l'existence n'est
pas discutable : celui qui exécute le code.


<a id="ch-deux-corrections-rendues-nécessaires-par-cette-e"></a>

##### 3.3.2.5. Deux corrections rendues nécessaires par cette étape

**Le lecteur de Device Tree ne suivait que les cellules de la racine.** Le `reg`d'un nœud se lit avec le `#address-cells` de son **parent** — et `/cpus` déclare`<1>` là où la racine déclare `<2>`. Lire un numéro de hart avec les cellules de
la racine aurait renvoyé deux fois trop d'octets. Le lecteur suit désormais une
pile de cellules par profondeur ; le comportement pour les enfants directs de la
racine, seul cas exercé jusqu'ici, est inchangé.

**`HAL::CPU::CoreId()` ne renvoyait sur AArch64 que `MPIDR_EL1.Aff0`.** Or c'estl'affinité complète que le Device Tree publie dans le `reg` d'un `cpu@N` : surune machine à plusieurs clusters, deux cœurs distincts auraient partagé le même
identifiant. Les quatre champs d'affinité sont maintenant recollés, à
l'exclusion des bits de statut du registre.


<a id="mod-core"></a>

#### 3.3.3. Les types du cœur mémoire (`memory/core/`)

**Rôle.** Donner un type à chaque chose que le sous-système manipule, pour quele compilateur refuse les confusions que la relecture laisse passer.
**Quatre familles d'adresses, incompatibles entre elles.** `PhysicalAddress`,`VirtualAddress`, `DeviceAddress` et leurs équivalents en pages ne seconvertissent pas implicitement. Passer une adresse physique à une fonction qui
attend une virtuelle est l'erreur la plus banale d'un noyau, et la plus
difficile à diagnostiquer : elle ne se manifeste qu'à la traduction, très loin
de son origine. Le typage la transforme en erreur de compilation.

Toute l'arithmétique est `constexpr` : décalage, alignement vers le haut ou vers
le bas, test d'alignement, conversion adresse ↔ page. Une adresse mal alignée
peut donc être rejetée avant même que le noyau ne démarre.

**Les bornes ne sont pas figées à 64 bits.** `VirtualAddress::BITS` vient de`arch/<arch>/memory.hpp` : 48 bits sur x86_64 et AArch64, 39 sur RISC-V en Sv39.`IsCanonical()` vérifie l'extension de signe qu'exige le matériel — sur x86_64,
une adresse non canonique ne provoque pas une faute de page ordinaire mais une
`#GP`, autrement dit un diagnostic qui ne nomme pas l'adresse fautive.

**Les pages sont exprimées en log2.** `PageSize` est un exposant, pas unetaille : aucune ligne du sous-système ne suppose `PAGE_SIZE == 4096`, ce quilaisse la porte ouverte aux granules de 16 et 64 Kio d'AArch64.

**Les plages sont semi-ouvertes.** `Range` exclut sa borne haute. C'est le seulchoix qui rend l'adjacence exprimable sans arithmétique de ±1, et qui laisse uneplage vide se distinguer d'une plage d'un octet.

**Les attributs sont génériques.** `MemoryPermissions`, `MemoryType` et`Privilege` ne portent aucun bit matériel : c'est le backend de pagination quitraduit, et lui seul. `MemoryPermissions` n'offre d'ailleurs pas d'écriture
seule — aucune des trois architectures ne sait l'exprimer dans une entrée de
table ; elle est rendue par le compilateur, voir [§3.3.14](#mod-dma).


<a id="mod-lib"></a>

#### 3.3.4. La bibliothèque de base (`lib/`)

**Rôle.** Fournir les quelques types que tout le noyau emploie, dans desversions compatibles avec un environnement sans exceptions, sans allocationimplicite et sans bibliothèque standard.

**`Option<T>` — une valeur, ou rien, sans pointeur nul.** Un allocateur quiéchoue ne renvoie pas `nullptr` : il renvoie `NONE`. La différence est que lecompilateur oblige à traverser `IsSome()`, `Match()` ou `UnwrapOr()` avant
d'atteindre la valeur. Le stockage est une union anonyme : rien n'est construit
dans l'état vide, et `Option<T>` ne coûte donc pas plus qu'un `T` accompagné
d'un booléen.

**`Result<T, E>` — succès ou erreur, jamais un code de retour muet.** Laspécialisation `Result<void, E>` couvre les opérations qui ne rendent rien maispeuvent échouer, ce qui est le cas de la moitié du sous-système mémoire.
`MemoryResult<T>` et `MemoryStatus` en sont les deux formes employées partout.

> Le choix de ne pas utiliser d'exceptions n'est pas idéologique : le noyau est
> compilé avec `-fno-exceptions`, et le déroulement de pile exigerait des tables
> `.eh_frame` que les scripts d'édition de liens rejettent. Un `Result` rend
> l'échec visible dans la signature, ce qu'un code de retour entier ne fait pas.

**`Ref<T>` et `RefMut<T>` — des emprunts qui refusent les temporaires.** Leurconstructeur est supprimé pour les rvalues : lier une référence à un temporairequi meurt à la fin de l'instruction devient une erreur de compilation, et non un
pointeur pendouillant à découvrir six mois plus tard.

<a id="mod-lib-infaillible"></a>

##### `Vector` et `String` : le contrat d'infaillibilité

Ces deux conteneurs ne rapportent **aucun** échec. L'épuisement du tas arrête le
noyau, avec un message nommant le conteneur et la taille demandée. Le choix est
tranché, et il mérite d'être justifié plutôt que subi :

| Réponse possible à l'épuisement | Ce qu'elle coûte |
| --- | --- |
| Rendre `nullptr` sans le dire | l'appelant écrit à l'adresse zéro — c'est ce que faisait le code d'origine |
| Rendre un `Result` | chaque appelant doit le traiter, jusqu'au dernier |
| **Arrêter le noyau** | la panne devient un message précis, au bon endroit |

Un noyau sans mémoire virtuelle utilisateur et sans possibilité de tuer un
processus pour se soulager n'a pas de troisième voie : l'épuisement du tas y est
un état dont on ne revient pas. L'arrêt est la seule réponse à la fois honnête
et sûre.

> **Conséquence à assumer.** Un chemin de code qui doit *survivre
* à
> l'épuisement — l'écriture dans un fichier, qui doit pouvoir rapporter « plus de
> place » — ne peut pas s'appuyer sur ces conteneurs. Il lui faut `MemoryResult`
> et une gestion explicite. Ce n'est pas une lacune de `Vector` mais la limite de
> son contrat, et le [jalon 7](#todo-fs) devra la respecter.

**Ce que la réécriture a corrigé.** Le contrat d'infaillibilité n'était que lamoitié du problème ; les deux types portaient trois défauts qui n'attendaientqu'un appelant :

- **Une double libération à chaque affectation.** Tous deux déclaraient un
  constructeur de copie **sans** opérateur d'affectation. Le compilateur en
  fabriquait donc un qui recopiait le *pointeur
* : après `a = b`, les deux
  objets désignaient le même bloc, que leurs deux destructeurs rendaient. Le
  langage ne le signale pas — il se contente de déprécier la génération
  implicite.
- **Des éléments assignés par-dessus du vide.** `new T[n]` construisait `n`
  éléments par défaut, aussitôt écrasés par affectation. `T` devait donc être
  constructible par défaut, et chaque ajout faisait deux fois le travail. Le
  stockage est désormais brut, et chaque élément construit sur place par
  placement new — ce que le type témoin des tests, délibérément *non*
  constructible par défaut, vérifie.
- **Des destructeurs jamais appelés.** `pop_back` décrémentait un compteur, la
  destruction libérait le bloc sans détruire son contenu. Les tests comptent
  maintenant constructions et destructions, et exigent l'égalité.

S'y ajoutent le déplacement (le bloc change de propriétaire au lieu d'être
recopié), l'accès borné, et deux cas de figure qui semblent anodins mais ne le
sont pas : `s.append(s)` et `s = s.ToCStr()` désignent le tampon que l'opération
s'apprête à réallouer.

**Une chaîne vide n'alloue rien**, et `ToCStr()` ne rend jamais `nullptr` : une`String` peut donc être déclarée comme membre d'une structure sans toucher autas, et passée telle quelle à une fonction attendant une chaîne C sans test
préalable.


<a id="mod-sync"></a>

#### 3.3.5. La synchronisation (`memory/sync/`)

**Rôle.** Les primitives sur lesquelles reposera tout le reste dès qu'un secondcœur démarrera. Elles sont écrites et testées **avant** le SMP, précisément pourqu'elles ne soient pas improvisées le jour où elles deviendront critiques.

**`Atomic<T>` n'est pas `std::atomic`.** L'essentiel de `std::atomic` n'est pasune bibliothèque : c'est le compilateur qui émet les instructions, via lesbuiltins `__atomic_*`. Cette classe n'en est que la façade typée. Elle ajoute
une garantie que la version hôte ne donne pas :

> `__atomic_always_lock_free` est vérifié **à la compilation**. Un type trop
> large pour être traité atomiquement par l'architecture ne compile pas, au lieu
> de retomber silencieusement sur un verrou caché. Un tel verrou, employé dans
> un gestionnaire d'interruption, bloquerait le cœur contre lui-même.

**`Spinlock` en test-and-test-and-set.** La boucle d'attente lit avant de tenterd'écrire : tant que le verrou est pris, elle ne fait que lire une ligne de cachepartagée, sans la faire migrer d'un cœur à l'autre à chaque tour. `HAL::CPU::Relax()`
y émet `pause`, `yield` ou le hint Zihintpause selon l'architecture.

**`IrqSpinlock` retient l'état précédent.** Il masque les interruptions à laprise et restaure **exactement** l'état antérieur au relâchement — et non « lesréactive ». La nuance décide du sort de tout verrou pris dans une section déjà
critique : les réactiver de force y ouvrirait une fenêtre d'interruption que
l'appelant croyait fermée.

**`NullLock` à un coût nul.** Les allocateurs sont paramétrés par leur politiquede verrouillage ; une instance strictement locale à un cœur choisit `NullLock`,dont toutes les opérations sont vides et disparaissent à la compilation. C'est
ce qui permettra aux caches par cœur du SLUB de ne rien payer.


<a id="mod-pma"></a>

#### 3.3.6. Le gestionnaire de mémoire physique (`memory/pma/`)

**Rôle.** Distribuer et reprendre des trames de RAM. Il ne connaît ni processus,ni espaces d'adressage, ni permissions : uniquement des adresses physiques.
**Un contrat, pas une classe de base.** `PhysicalAllocator` est un ConceptC++20 : les couches supérieures sont *paramétrées
* par leur allocateur au lieude le joindre par un pointeur. Le choix est connu à la compilation, et il ne
reste aucun appel indirect sur le chemin le plus fréquenté du noyau.

**Trois allocateurs, trois compromis.**| | Allocation | Contiguïté | Coût mémoire |
| --- | --- | --- | --- |
| Bitmap | linéaire | recherche de plage | 1 bit / trame |
| Liste chaînée | constante | impossible | 0 (dans les métadonnées) |
| Binaire (buddy) | constante | garantie et alignée | 16 octets / trame |

Le binaire est celui du noyau ; les deux autres servent à l'amorçage, aux petites
configurations, et de référence indépendante pour vérifier le premier.

**L'astuce du compagnon.** Un bloc de 2^n trames alignées a ses n bits de poidsfaible nuls : basculer le bit n donne l'autre moitié du bloc de rang supérieur.Fusionner devient donc aussi rapide qu'allouer — un OU exclusif — au lieu
d'exiger une recherche.

> La numérotation est **absolue**, non relative au début de la plage gérée. C'est
> ce qui garantit qu'un bloc d'ordre n est réellement aligné sur 2^n trames dans
> l'espace physique, ce qu'exige un contrôleur DMA. Une numérotation relative
> n'obligerait à aligner que la plage, gaspillant jusqu'à 4 Mio à son début.

**Un seul balayage pour deux clients.** `ObstacleSet` et `ForEachGap`(`memory/pma/memory_map.hpp`) décrivent la carte comme une suite d'obstacles —image du noyau, firmware, framebuffer, mémoire déjà consommée — et énumèrent les
intervalles qui restent. L'allocateur d'amorçage et le gestionnaire s'en servent
tous les deux : deux balayages séparés auraient fini par diverger, et c'est
précisément sur cette divergence que se perdent des trames.

**Métadonnées.** Seize octets par trame — 0,4 % de la mémoire décrite. La tablecouvre l'intervalle des trames *utilisables*, et son indexation part de lapremière d'entre elles. Ce n'est pas un détail : sur la machine x86_64 de QEMU la
carte déclare une région réservée à `0xFD00000000`, soit 1 Tio d'étendue pour
128 Mio de RAM ; se dimensionner sur cette borne réserverait 4 Gio de métadonnées.
Sur ARM et RISC-V, où la RAM commence à 1 ou 2 Gio, une indexation partant de la
trame zéro gaspillerait des mégaoctets à décrire un trou.

**Zones.** Toute la mémoire n'est pas équivalente : un contrôleur ISA n'adresseque 24 bits, une carte PCI ancienne que 32. Les zones réservent les adressesbasses, rares, à ceux qui n'ont pas le choix. Le repli va toujours vers le bas —
de la mémoire ordinaire peut être servie depuis la zone DMA, jamais l'inverse.
Il n'y a pas de zone `HighMemory` : elle n'à de sens qu'en 32 bits.

**Contraintes.** Un alignement plus sévère que la taille du bloc demandé estsatisfait en servant un bloc *plus grand*, jamais en tirant au sort jusqu'àtomber juste. La libération retrouve l'ordre réellement alloué dans les
métadonnées : rendre l'ordre demandé perdrait la différence à jamais.

**Amorçage.** La dépendance est circulaire — le gestionnaire physique a besoin demémoire pour ses structures, le gestionnaire virtuel a besoin de trames pour sestables. Le `BootstrapAllocator` la rompt : il avance un curseur dans la plus
grande plage libre de la carte, ne recycle rien, puis se retire en rendant son
reliquat. La part qu'il a consommée rejoint les obstacles *avant
* tout versement :
un allocateur binaire ayant déjà fusionné ses blocs, il serait impossible de l'en
retrancher après coup.


<a id="mod-numa"></a>

#### 3.3.7. La topologie de proximité (`memory/pma/numa.hpp`)

**Rôle.** Répondre à trois questions, et rien de plus : à quel nœud appartientcette adresse physique, à quel nœud appartient ce processeur, et quels nœudsessayer — dans quel ordre — quand le nœud local est plein. L'allocation
elle-même reste l'affaire du [§3.3.6](#mod-pma), qui l'interroge.

**Le cas à un seul nœud n'est pas un cas particulier.** Une machine sans NUMAdéclare un nœud unique couvrant toute la RAM utilisable. C'est sa descriptionexacte, pas un repli : tout le reste du noyau suit alors le même chemin de code
que sur une machine à quatre sockets, et la recherche du nœud d'une adresse se
résout en une comparaison. Un cas particulier aurait coûté un branchement de
plus à chaque allocation, et une seconde occasion de se tromper.

**Le nœud d'une trame n'est stocké nulle part.** `PageMetadata` fait seizeoctets, vérifiés par un `static_assert`, et n'a pas de champ libre. L'élargircoûterait de la RAM proportionnellement à la RAM décrite — 0,4 % de plus pour un
seul octet — alors que le nœud se **recalcule** depuis l'adresse en parcourant
une poignée de plages. C'est exactement le compromis déjà retenu pour la zone,
retrouvée de la même façon lors d'une libération.

**Un allocateur binaire par couple (nœud, zone).** Le gestionnaire physiquedétenait `m_zones[ZONE_COUNT]` ; il détient maintenant`m_zones[MAX_NODES][ZONE_COUNT]`. Le versement des plages découpe d'abord par
nœud, puis par zone — et l'ordre importe :

> Une plage à cheval sur deux nœuds versée en bloc rendrait fausses toutes les
> réponses ultérieures de `NodeOf`, **sans le moindre symptôme visible** :
> l'allocation continuerait de rendre des adresses valides, simplement pas dans
> le bon nœud. C'est le genre de défaut qu'aucun test de correction ne trouve, et
> que seul un compteur par nœud révèle.

**Trois sources firmware, aucune en commun :**| | Nœuds mémoire | Affinité des cœurs | Distances |
| --- | --- | --- | --- |
| x86_64 | table `SRAT`, entrées *Memory Affinity
* | `SRAT`, entrées *Local APIC
* et *x2APIC
* | table `SLIT` |
| AArch64 | `numa-node-id` des nœuds `/memory@…` | `numa-node-id` des `/cpus/cpu@…` | `/distance-map` |
| RISC-V | idem | idem | idem |

Sur Device Tree, la lecture se fait en **deux passes**. Ce n'est pas une
négligence : rattacher un processeur à un nœud suppose que ce processeur soit
déjà déclaré, et rien dans le format ne garantit l'ordre des nœuds du blob. Deux
passes coûtent un parcours de plus à l'amorçage et évitent d'avoir à mémoriser
l'arbre.

**Les identifiants du firmware sont traduits, comme ceux des cœurs.** Un domaineACPI ou un `numa-node-id` n'est ni dense ni ordonné ; `NodeId` l'est. Ladémonstration est venue toute seule au premier essai sur AArch64 :

```
[NUMA] nœuds detectes : 2 (2 plage(s))
       nœud 0 (firmware 1)    63 Mio libres  distances : 10 20
       nœud 1 (firmware 0)    63 Mio libres  distances : 20 10
```

Le Device Tree y déclare le domaine 1 en premier. Sans traduction, le nœud
« zéro » du noyau aurait désigné une banque différente selon l'architecture.

**Quatre politiques, qui ne changent que l'ordre d'essai :**| Politique | Ordre des nœuds | Échec possible |
| --- | --- | --- |
| `Default` | le nœud du cœur courant, puis par distance croissante | seulement si tout est plein |
| `Bind` | le nœud demandé, **et lui seul** | oui, et c'est tout son objet |
| `Preferred` | le nœud demandé, puis les autres | seulement si tout est plein |
| `Interleave` | un nœud différent à chaque appel, puis repli normal | seulement si tout est plein |

`Bind` est la seule à interdire le repli : l'appelant a demandé ce nœud
précisément parce qu'aucun autre ne convient. Les trois autres se replient, car
une allocation qui échoue est toujours pire qu'une allocation éloignée.

L'ordre de repli est **trié par distance, pas par numéro**. Le tri est une
insertion sur au plus huit nœuds — stable, donc reproductible à distance égale.

**Les statistiques ne sont pas décoratives.** `LocalAllocations` et`RemoteAllocations` comptent les allocations servies par le nœud visé et par unautre. Sans elles, une politique de placement qui ne ferait rien du tout
rendrait exactement les mêmes adresses valides qu'une politique correcte : c'est
la seule mesure qui distingue les deux.

**Ce qui reste global.** Le compteur d'entrelacement est partagé par tous lescœurs. C'est sans conséquence tant qu'un seul s'exécute, mais il devra devenirper-CPU avec le [§3.4.8](#smp-8) — sans quoi chaque allocation entrelacée
deviendrait un point de contention entre tous les cœurs.

---


<a id="mod-paging"></a>

#### 3.3.8. Les backends de pagination (`arch/<arch>/paging.hpp`)

**Ce que les trois architectures partagent.** Beaucoup plus qu'il n'y paraît :toutes découpent l'adresse virtuelle en tranches de neuf bits indexant destables de 512 entrées, toutes autorisent une entrée à désigner soit la table du
niveau inférieur, soit directement un bloc de mémoire.

Ce qui diffère tient entièrement dans **l'encodage d'une entrée**. La logique de
parcours vit donc une seule fois, dans `PageTableWalker` — descente, création des
tables intermédiaires, choix de la plus grande page utilisable, mappage,
démappage, protection, traduction — et chaque backend ne fournit qu'un
descripteur de format d'une centaine de lignes.

Le contrat qui les relie, `HardwarePaging` (`memory/vmm/hardware_paging.hpp`),
est là encore un Concept et non une classe abstraite : l'architecture est connue
à la compilation, et une table virtuelle sur le chemin d'un défaut de page
n'apporterait qu'une indirection. `arch/current_paging.hpp` est le seul endroit
où une architecture est nommée, et le seul où le contrat est vérifié.

| | x86_64 | AArch64 | RISC-V Sv39 |
| --- | --- | --- | --- |
| Niveaux | 4 | 4 | 3 |
| Table ou bloc | bit PS (7) | bit 1, **de sens inversé au dernier niveau** | R/W/X tous nuls = table |
| Lecture | implicite, non désactivable | champ AP | bit R |
| Non-exécution | NX (63), **actif bas** | UXN et PXN, indépendants | bit X |
| Type de mémoire | PCD / PWT | index vers MAIR_EL1 | **aucun encodage** |
| Adresse | bits 12-51 | bits 12-47 | PPN aux bits 10-53 |
| Racine | CR3 | TTBR0_EL1 | `satp` |
| Invalidation | `invlpg` | `tlbi vaae1is` | `sfence.vma` |

Trois de ces différences méritent d'être signalées, car elles interdisent toute
généralisation hâtive :

- **Sur AArch64, le bit 1 change de sens selon le niveau.** À 1 il désigne une
  table aux niveaux 0 à 2, et une page au niveau 3 ; une entrée de dernier niveau
  qui l'aurait à zéro est simplement invalide.
- **Sur RISC-V, aucun bit ne distingue table et feuille.** C'est l'absence de
  permission qui le fait. Une page de garde — sans aucun droit — n'est donc pas
  représentable : elle doit rester absente.
- **Sur RISC-V, le type de mémoire n'est pas dans l'entrée.** Il découle du plan
  d'adressage physique de la plateforme. `MemoryType::Device` n'y a pas
  d'équivalent, et une relecture d'attributs ne peut pas le restituer.

**Vérification par lecture croisée.** Le test `paging.tables_reelles` interrogeles tables *actives*, bâties par l'assembleur d'amorçage et non par le backend.Lire correctement un format qu'on n'a pas écrit soi-même prouve que le décodage
est juste, et pas seulement symétrique de l'encodage — une erreur miroir
passerait inaperçue à travers un simple aller-retour.


<a id="mod-vmm"></a>

#### 3.3.9. Les espaces d'adressage (`memory/vmm/`)

**Ce qu'ils ajoutent au backend.** Le backend sait poser une traduction ; il nesait pas ce que *représente
* une plage, ni où en trouver une de libre, ni quipossède les trames qu'elle utilise. L'espace d'adressage tient ce registre — les
VMA — et offre une interface où l'appelant ne fournit plus d'adresse physique.

**Une VMA n'est pas une traduction.** Elle décrit une plage *logique
* : sesbornes, ses droits, et d'où vient son contenu. Les tables, elles, ne décriventque ce qui est mappé à l'instant présent. Cette différence porte tout le reste :
c'est parce qu'une zone existe sans que ses pages soient mappées qu'on pourra
réserver sans consommer, et parce qu'elle sait d'où vient son contenu qu'une
faute de page pourra le fabriquer.

**Le conteneur est un paramètre de type.** Les VMA sont aujourd'hui rangéesdans une table triée à recherche dichotomique, suffisante pour la dizaine dezones d'un espace noyau. Le jour où un espace utilisateur en comptera des
milliers, un arbre d'intervalles la remplacera sans qu'`AddressSpace` change
d'une ligne : c'est un paramètre de gabarit, pas une classe en dur.

**Qui possède quoi** — la question la plus facile à se tromper :| | Démappées | Libérées |
| --- | --- | --- |
| Tables de traduction | — | oui, à la destruction |
| Zone anonyme | oui | oui : les trames viennent du gestionnaire |
| Zone à support physique | oui | **non** : MMIO, framebuffer, tampon fourni |
| Zone de garde | rien à démapper | rien à libérer |

Rendre les trames d'une zone à support physique remettrait en circulation des
adresses qui ne viennent pas du gestionnaire — un framebuffer, par exemple. Ne
pas rendre celles d'une zone anonyme les perdrait. Chaque test d'espace
d'adressage vérifie donc le compte de trames libres avant et après : c'est ainsi
qu'une fuite ou une double libération se manifeste, et rien d'autre ne les
révélerait.

**Pages de garde.** Une zone marquée `Guard` réserve la plage sans rien ymapper : toute référence faute. Placée sous une pile, elle transforme undébordement silencieux — qui corromprait la structure voisine — en faute franche.

**Le TLB est traité à part** (`memory/vmm/tlb.hpp`). Il offre l'invalidationd'une adresse, d'une plage et d'un contexte entier, chacune renvoyée au backendqui sait l'exprimer — `invlpg`, `tlbi`, `sfence.vma`. Une quatrième opération est
déclarée mais vide : le *shootdown
* inter-cœurs. C'est un point d'extension
délibéré, dont le [§3.4.20](#smp-20) décrit le raccordement aux IPI.

> Tant qu'un seul cœur s'exécute, l'invalidation locale suffit et l'absence de
> shootdown ne se voit pas. Elle deviendra une faute de correction — et non une
> perte de performance — à la seconde où un second cœur partagera ces tables.


<a id="mod-fault"></a>

#### 3.3.10. Les fautes de page

Trois architectures, trois mécanismes sans rien de commun — et un seul
diagnostic :

| | Adresse | Nature de l'accès | Absence ou refus |
| --- | --- | --- | --- |
| x86_64 | `CR2` | bits 1 et 4 du code d'erreur | bit 0 : la page *était
* présente |
| AArch64 | `FAR_EL1` | classe d'exception et bit WnR | champ DFSC : `0b0001xx` ou `0b0011xx` |
| RISC-V | `stval` | `scause` 12, 13 ou 15 | **indiscernable** |

Le dernier cas mérite une note : `scause` vaut « faute de page » aussi bien pour
une traduction absente que pour un refus de droits. La seule façon de trancher
est de consulter les tables — ce que fait le backend, et qui est exact puisque la
faute vient d'être prise et que l'espace d'adressage n'a pas pu changer depuis.

Le gestionnaire nomme la **zone** concernée quand il y en à une, ce qui dit
beaucoup plus qu'une adresse : `pile-garde [0x…] --- (garde)` désigne un
débordement de pile, là où l'adresse seule n'aurait rien appris.


<a id="mod-jalon6"></a>

#### 3.3.11. La mémoire virtuelle paresseuse (`memory/vmm/`)

**Rôle.** Ne fabriquer une page qu'au moment où quelqu'un la réclame — et, quandplusieurs zones partagent la même trame, ne la dupliquer qu'à la premièreécriture. Les deux mécanismes reposent sur la même chose : une faute de page
n'est pas une erreur, c'est une **demande**.

**Une faute est d'abord une demande.** Le gestionnaire soumet chaque faute àl'espace d'adressage avant de conclure quoi que ce soit. Trois cas s'y résolventsans que personne ne le remarque — page paresseuse à peupler, page partagée à
dupliquer, page évincée à faire revenir. Ce n'est qu'après le refus de l'espace
que la faute redevient fatale, avec le diagnostic du [§3.3.10](#mod-fault).

> **La cause rapportée par le matériel ne décide de rien.** Le gestionnaire
> consulte l'état réel des tables. RISC-V ne distingue pas une page absente d'un
> droit refusé — s'y fier rendrait le comportement dépendant de l'architecture,
> et le Copy-on-Write ne fonctionnerait que sur deux machines sur trois. La cause
> ne sert donc qu'au diagnostic.

**Allocation paresseuse.** `VmaFlag::Populated` existait depuis le jalon 3 etpromettait exactement cela ; il est maintenant tenu. Son absence est la règle :une zone anonyme est déclarée, aucune trame n'est prise, et chaque page naît
quand on la touche. Réserver quatre mégaoctets ne coûte donc que l'entrée de
zone qui les décrit — ce que le test `mmap` vérifie en réservant 1024 pages puis
en n'en touchant que deux.

**Copy-on-Write.** `ShareAsCopyOnWrite` duplique une zone sans rien copier : lesdeux zones désignent les mêmes trames, mappées **en lecture seule des deuxcôtés**, et le compteur de références de chaque trame passe à deux. C'est le
mécanisme d'un `fork` — il ne copie rien, il partage tout et remet la copie à
plus tard, un plus tard qui n'arrive jamais pour les pages qui ne sont que lues.

Retirer le droit d'écriture des *tables
* sans le retirer de la *zone
* est
précisément ce qui distingue les deux notions ; c'est le rôle de
`VirtualMemoryArea::MappingAttributes()`.

À l'écriture, le compteur tranche :

| Détenteurs | Ce qui se passe | Pourquoi |
| --- | --- | --- |
| plusieurs | une trame neuve, copiée, et l'ancienne perd une référence | les autres doivent continuer à voir l'original |
| un seul | le droit d'écrire est simplement rendu | il n'y a plus personne à préserver |

Le second cas n'est pas une optimisation de détail. Sans lui, une page partagée
puis abandonnée par tous sauf un serait recopiée **à chaque écriture**,
indéfiniment.

**Éviction.** `memory/vmm/swap.hpp` définit ce qu'un périphérique d'échange doitsavoir faire : prendre une page et rendre un jeton, restituer la page contre cejeton, abandonner un jeton. Trois opérations, un Concept, aucune table virtuelle.

`NoSwap` est le backend par défaut et **refuse franchement** : AuraOS n'a ni
pilote de bloc ni système de fichiers, il n'y a donc nulle part où écrire une
page. Plutôt que de faire comme si, `Evict` rapporte `NotSupported`.

> Le mécanisme est néanmoins vérifié de bout en bout : les tests instancient un
> espace d'adressage avec un périphérique d'échange adossé à la RAM. Il ne prouve
> rien sur un vrai disque, mais il prouve tout ce que le VMM doit garantir — que
> le contenu part, que la trame est rendue, que la faute suivante le fait revenir
> intact, et que le jeton est restitué. Une abstraction non exercée n'est qu'une
> déclaration d'intention.

**Ce que les tests ont trouvé.** Deux défauts réels, dont un que la relecturen'aurait pas donné :
- **Une référence dans la table de zones ne survit pas à une insertion.**
  `ShareAsCopyOnWrite` retenait la zone source par référence, puis insérait la
  copie — ce qui décale les entrées pour préserver l'ordre. La référence
  désignait alors la *copie*, et le partage échouait sur une plage non mappée.
  La zone est désormais retenue par valeur, et retrouvée après l'insertion.
  L'avertissement est inscrit sur `StaticVmaTable` : il se reproduira.
- **Le compte de trames libres ne se lit pas au même endroit selon la question
  posée.** Un espace consomme ses tables dès sa création et les rend à sa
  destruction ; mesurer la consommation d'une zone exige donc une ligne de base
  *après
* `Initialise`, et vérifier l'absence de fuite une ligne de base  *avant*. Confondre les deux fait paraître une fuite là où il n'y a qu'une  racine de table.
**Ce qui manque encore.** Un vrai périphérique d'échange, et le support defichier projeté — tous deux suspendus au même préalable, un système de fichiers.Les deux branches existent et refusent explicitement, plutôt que de ne pas
exister.

---


<a id="mod-bascule"></a>

#### 3.3.12. Bascule des tables : une opération sans filet

Activer des tables incomplètes ne produit aucun message. Le processeur faute sur
l'instruction suivante, faute à nouveau en tentant de traiter cette faute, et la
machine redémarre en boucle — écran muet. Les nouvelles tables sont donc
éprouvées **avant** d'être activées, sur les adresses dont dépend la survie du
noyau : le code courant, ses données, la pile, la table des métadonnées. Une
seule sonde manquante annule la bascule et rapporte laquelle.


<a id="mod-heap"></a>

#### 3.3.13. Le tas du noyau (`memory/heap/`)

**Dix-sept classes de tailles.** De 8 à 2048 octets, resserrées sous 128 où seconcentrent les objets d'un noyau : une liste, un nœud d'arbre, un descripteurtiennent presque toujours dans cet intervalle. Une classe trop large gaspille à
chaque allocation ; trop de classes dispersent les objets sur trop de pages.

**Deux chemins.** Sous 2 Kio, la demande passe par le cache de slabs de saclasse : allocation et libération en temps constant. Au-delà — ou sil'alignement dépasse celui d'un objet — elle va droit au gestionnaire de pages.

**D'où viennent les pages.** Le tas ne connaît pas le gestionnaire physiquedirectement : il est paramétré par un Concept `PageSource`(`memory/heap/page_source.hpp`). C'est là que se branchera le cache par cœur du
SLUB, sans que le slab ni le tas n'aient à changer.

**Le chaînage vit dans les objets libres.** Un bloc libre n'a pas de contenu àpréserver : autant y ranger l'index du suivant. Allouer devient un dépilage,libérer un empilage, sans structure annexe.

**Retrouver le slab depuis l'objet.** À la libération, l'appelant ne fournitqu'un pointeur. Un slab occupant exactement une page alignée, masquer les douzebits de poids faible donne l'en-tête. C'est toute la raison pour laquelle un
slab ne fait qu'une page.

**Retrouver la taille sans en-tête.** `operator delete(void*)` existe sanstaille. Plutôt qu'un préfixe devant chaque bloc — seize octets perdus parallocation, et une occasion de corruption de plus — le tas consulte les
métadonnées de la trame : le drapeau `Slab` distingue les deux chemins, et
l'ordre du bloc y était déjà enregistré par l'allocateur binaire.

**Rétention d'un slab vide.** Chaque cache garde un slab entièrement libre aulieu de le rendre. Sans cela, une charge oscillant autour d'un seuil relâcheraitet reprendrait une page à chaque aller-retour. `Trim()` force la restitution.

> Ce comportement a fait échouer un de mes tests : la ligne de base était relevée
> avant que les slabs retenus par les tests précédents ne soient rendus. Le test
> avait tort, pas le tas — mais il aura fallu la vérification du compte de trames
> pour le voir.


<a id="mod-heap-new"></a>

##### Ce que `new` et `delete` ne font pas encore

`kernel/include/std/new` ne déclare aujourd'hui que le *placement new
* — celui
qui ne s'alloue rien et construit un objet à une adresse imposée. Les opérateurs
qui allouent réellement sont dans `kernel/src/core/memory.cpp`, et ils confient
**tout** au tas, quelle que soit la demande.C'est correct, et c'est grossier. Le noyau dispose maintenant de trois étages
d'allocation aux coûts très différents, et un seul est employé :

| Demande | Étage aujourd'hui | Étage qui conviendrait |
| --- | --- | --- |
| ≤ 2 Kio | slab de la classe de taille | le même — c'est son domaine |
| > 2 Kio, quelques pages | tas → pages | l'allocateur binaire directement, sans passer par le tas |
| Alignement > une page | tas, qui ne le garantit pas | `AllocatePages` avec la contrainte d'alignement |
| Sous 4 Gio (DMA) | impossible à exprimer | `PhysicalZone::DMA32` |
| Nœud de proximité choisi | impossible à exprimer | `NumaConstraints` |

Les deux dernières lignes sont les plus gênantes : depuis le
[§3.3.7](#mod-numa), le gestionnaire physique sait placer une allocation dans
une zone et dans un nœud, mais `new` n'a aucun moyen de le demander. Un pilote
qui a besoin d'un tampon joignable par un contrôleur 32 bits ne peut pas
l'obtenir avec `new` — il doit descendre au gestionnaire physique et perdre la
construction de l'objet.

L'étape à faire consiste donc à **choisir l'étage d'après la demande**, et à
ouvrir une porte pour les contraintes que la signature standard ne peut pas
porter :

```text
new(taille, alignement)
        │
        ├── petite et sans contrainte  → tas (slab)
        ├── grande ou sur-alignée      → allocateur binaire, ordre calculé
        └── new(taille, contraintes)   → zone et nœud choisis explicitement
```

La troisième forme est une surcharge de placement : elle porte un objet de
contraintes au lieu d'une adresse, et c'est le seul moyen d'exprimer « ce
tampon doit être joignable en 32 bits » sans quitter `new`. Il faudra alors la
surcharge de `delete` correspondante, sans quoi un constructeur qui échouerait
laisserait le bloc perdu.

> **L'ordre importe.** Cette étape doit venir **avant** le SLUB
> ([§3.4.31](#smp-deps)) : le cache par cœur s'insère dans le chemin des petites
> allocations, et le déplacer après reviendrait à réécrire deux fois
> l'aiguillage.

<a id="mod-dma"></a>

#### 3.3.14. Le DMA et les registres de périphériques (`memory/dma/`, `memory/mmio/`)

**Rôle.** Donner à un pilote de quoi parler à un périphérique : de la mémoireque celui-ci peut atteindre, et un accès discipliné à ses registres.
**Trois adresses pour un seul tampon.** Un tampon DMA porte son adressevirtuelle (celle du noyau), son adresse physique (celle de la RAM) et sonadresse *de bus
* — celle que le périphérique doit écrire. Sans IOMMU les deux
dernières coïncident, et c'est exactement le piège : les confondre marche, et ne
cesse de marcher que le jour où une IOMMU s'interpose. `DeviceAddress` est donc
un type distinct dès aujourd'hui, pour que ce jour-là aucun pilote ne soit à
reprendre.

**La cohérence des caches n'est pas la même partout.** C'est la différenced'architecture la plus dangereuse du sous-système, parce qu'elle ne se voit pas :
| | Cohérence DMA | Conséquence |
| --- | --- | --- |
| x86_64 | matérielle | les opérations d'entretien sont des non-opérations |
| AArch64 | non garantie | `dc cvac` avant, `dc ivac` après, sous peine de lire du périmé |
| RISC-V | dépend de la plateforme | Zicbom absent de QEMU `virt` ; on suppose cohérent et on le dit |

Un pilote écrit et testé sur x86_64 sans discipline de cache fonctionnera
parfaitement, puis échouera sur ARM de façon intermittente. D'où
`PrepareForDevice` et `CompleteFromDevice`, à appeler **toujours**, même là où
elles ne font rien.

**La contiguïté vient de l'allocateur binaire.** Un périphérique qui ne sait passuivre une liste de dispersion exige des trames physiquement consécutives : lebuddy les garantit déjà, alignées sur leur taille. Le plafond est de 4 Mio et le
module le dit franchement plutôt que d'échouer obscurément — au-delà, il faudra
une réserve dédiée constituée au démarrage.

**Le MMIO n'est pas de la mémoire.** `MapDevice()` impose `MemoryType::Device` :projeter des registres en mémoire normale autoriserait le processeur à fusionnerdeux écritures, à les réordonner ou à les rejouer — trois libertés qui, sur un
registre d'acquittement, se paient par une interruption perdue.

**L'écriture seule est appliquée par le compilateur.** Aucune des troisarchitectures ne sait exprimer « écriture sans lecture » dans une entrée detable de pages. `WriteOnly<T>` n'expose donc pas d'opérateur de lecture : la
garantie est de type, pas de matériel — et c'est dit comme tel, plutôt que
laissé croire au lecteur qu'une protection matérielle existe.


<a id="mod-test"></a>

#### 3.3.15. Le framework de tests (`test/framework.hpp`)

Chaque composant livré embarque ses tests, exécutés **au démarrage du noyau**, sur les trois architectures.

**Rôle.** Vérifier un composant dans les conditions réelles de son fonctionnement — même processeur, même MMU, même contrôleur d'interruptions — plutôt que sur une machine hôte au comportement différent.**Enregistrement.** Les scripts d'édition de liens du projet ne contiennent pas de `.init_array` : aucun constructeur statique n'est exécuté, et un objet global auto-inscrit ne fonctionnerait donc pas. `REGISTER_TEST` dépose à la place un descripteur constant dans une section dédiée `ktests`, que l'éditeur de liens concatène et borne par `__ktests_start` / `__ktests_end`. Le lanceur parcourt ce tableau : rien n'est alloué, rien n'est construit avant `kmain`.> L'alignement des descripteurs est forcé à 8 octets. Sans cela, le compilateur aligne la section sur 32 octets et l'éditeur de liens insère du bourrage entre les fragments issus de deux unités de compilation : le tableau serait alors parcouru de travers. Le lanceur vérifie d'ailleurs à l'exécution que la taille de la section est un multiple exact de celle d'un descripteur.

**Ordre d'exécution.** Un test appartient à une `Phase`, qui correspond à unpoint précis de la séquence de démarrage — un test du gestionnaire physique ne peut pas s'exécuter avant que celui-ci n'existe. À l'intérieur d'une phase, le champ `order` départage. Le tri porte sur `(phase, order, suite, name)` : l'ordre est donc déterministe et indépendant de l'ordre d'édition de liens des objets.
| Phase | Point de la séquence |
| --- | --- |
| `Core` | types, arithmétique, manipulation de bits — aucune dépendance |
| `Sync` | atomiques et verrous, une fois les interruptions actives |
| `Bootstrap`, `Pma`, `Vmm`, `Heap`, `Dma`, `Smp`, `Late` | après le sous-système correspondant |

**Écrire un test.**```cpp
REGISTER_TEST(bitmap, allocation_simple, aura::kernel::test::Phase::Pma, 10) {
    KTEST_ASSERT(bitmap.Initialise());          // interrompt le test si faux    KTEST_EXPECT_EQ(bitmap.FreeCount(), 128u);  // signale et poursuit}```

`KTEST_ASSERT_*` interrompt le test dès que la suite n'aurait plus de sens ;
`KTEST_EXPECT_*` poursuit, ce qui permet de récolter plusieurs erreurs d'un coup. Les comparaisons affichent les deux valeurs quand elles sont représentables sur 64 bits. Attention : la vérification est comptabilisée *avant
* l'évaluation des opérandes, ce qui se remarque uniquement si le test lit lui-même `ctx.Checks()`.

**Sortie et intégration.** Un échec s'annonce par `[FAILED]`, le mot que la cible `make test` recherche déjà : un test noyau en échec fait donc échouer la construction, sans aucune modification du Makefile. construction, sans aucune modification du Makefile.
```
Tests -- phase Core (10) :
  framework.enregistrement .................. OK  (2 verifications)
  bit.puissances_de_deux .................... OK  (15 verifications)
[FAILED] framework.comptage : ctx.Checks() == 3u -- gauche = 0x4, droite = 0x3  (self_test.cpp:35)
[TESTS] phase Core : 9/10 reussis
```

`make TESTS=0` retire les tests de l'image : le corps de chaque test reste
compilé — donc vérifié par le compilateur — mais n'est ni enregistré ni exécuté, et la section `ktests` est vide.


<a id="mod-std"></a>

#### 3.3.16. Pourquoi des en-têtes standard maison

La libstdc++ installée sur la machine de développement est compilée *pour cette machine
* : ses en-têtes ne sont pas utilisables en cross-compilation. Le projet compile donc avec `-nostdinc++` et fournit ses propres remplaçants sous `kernel/include/std/` : `<cstdint>`, `<cstddef>`, `<cstdarg>`, `<type_traits>`, `<utility>`, `<new>`, `<concepts>` et `<bit>`. Ils réexportent dans `std::` ce que le compilateur fournit déjà en *freestanding*, et s'appuient sur ses builtins pour ce que le langage seul ne permet pas d'exprimer.

Ce répertoire est le seul, avec `kernel/include/`, à figurer dans les chemins
d'inclusion : tout en-tête du noyau s'inclut par son chemin complet (`memory/pma/buddy.hpp`), ce qui évite qu'un fichier homonyme d'une autre architecture — trois `arch/<arch>/paging.hpp`, par exemple — ne soit résolu au hasard de l'ordre des `-I`.


<a id="mod-contrôleurs"></a>

#### 3.3.17. Les contrôleurs d'interruptions et les sources de temps

Les trois architectures portent chacune deux générations de contrôleur
d'interruptions et deux sources de temps de finesse très différente. Le noyau ne
se contentait jusqu'ici que des plus anciennes. Ce chapitre décrit le passage
aux secondes, et les deux défauts que ce passage a fait sortir de l'ombre.


##### Une seconde phase d'initialisation, et pourquoi elle est nécessaire

`HAL::Interrupt::Init` s'exécute très tôt : avant la pagination, puisque sans
gestionnaire de vecteurs aucune faute ne serait traitée. Or les contrôleurs
modernes du x86_64 — Local APIC à `0xFEE0'0000`, IO-APIC à `0xFEC0'0000` — vivent
bien au-delà du mégaoctet que l'espace du noyau projette à l'identique. Les
atteindre exige une projection explicite, donc un gestionnaire de mémoire
virtuelle, donc *après
* la pagination.

D'où `HAL::Interrupt::InitRouting`, appelée par `kmain` une fois le tas en
service et **avant** que la minuterie ne démasque sa ligne :

```text
Init            → IDT, PIC remappé et masqué        (avant la pagination)
   ↓
pagination, tas
   ↓
InitRouting     → Local APIC + IO-APIC, PIC éteint  (routage définitif)
   ↓
Timer::Init     → démasque l'IRQ 0, désormais auprès de l'IO-APIC
```

Sur AArch64 et RISC-V, le GIC et le PLIC tombent sous la limite de la fenêtre
identité : `InitRouting` n'y a rien à faire et se contente de réussir. La
fonction existe quand même sur les trois architectures — un contrat que deux
d'entre elles satisfont trivialement reste un contrat, et vaut mieux qu'un
`#ifdef` dans `kmain`.


##### x86_64 : de deux PIC à l'IO-APIC

Le couple de 8259A avait deux limites qu'aucun réglage ne lève : **seize lignes**
chaînage compris, et **un seul destinataire** — le cœur d'amorçage. Sur une
machine à quatre cœurs, trois ne recevaient jamais la moindre interruption de
périphérique.

L'IO-APIC lève les deux. Chaque ligne porte une entrée de redirection de
soixante-quatre bits qui dit vers quel vecteur et vers quel cœur elle part. Le
noyau y écrit par un couple *sélecteur / fenêtre
* — deux registres seulement sont
projetés — dont l'indivisibilité est garantie par un `IrqSpinlock` : deux cœurs
qui s'y prendraient en même temps liraient chacun le registre que l'autre vient
de sélectionner.

Le Local APIC, jusque-là propriété du réveil multi-cœur, est devenu un module à
part (`arch/x86_64/lapic.cpp`). Trois sous-systèmes s'en servent et aucun ne
possède les autres :

| Qui | Pour quoi |
| --- | --- |
| Réveil des cœurs (§3.4.4) | INIT-SIPI-SIPI, envoi des IPI |
| Minuterie par cœur (§3.4.15) | le timer intégré, sa calibration et son acquittement |
| Routage des périphériques | l'acquittement de toute ligne venue de l'IO-APIC |

Une projection unique, `Map()` idempotente, et une activation `EnableLocal()`
que **chaque cœur** doit exécuter : le bit d'activation est bancarisé, et celui
d'un cœur fraîchement réveillé est à zéro.

**GSI, et non IRQ.** Une ligne s'identifie par son *Global System Interrupt
* etnon par le numéro hérité du PC/AT. Les deux coïncident souvent — mais pas pourl'horloge : la MADT déclare une redirection de l'IRQ 0 vers la ligne globale 2,
et c'est le cas sur la quasi-totalité des machines. `Acpi::TranslateIrq` applique
ces redirections, en retenant aussi la polarité et le mode de déclenchement.

> **Le piège de la pré-configuration.** La première rédaction routait les seize
> lignes héritées d'avance, dans une boucle, pour garder `Unmask` trivial. C'était
> faux : l'IRQ 0 est redirigée vers la ligne globale 2, et l'IRQ 2 — la cascade du
> PIC, qui n'a plus aucun sens sous l'IO-APIC — y tombe aussi par identité. La
> seconde écriture écrasait la première. L'horloge délivrait alors le vecteur 34
> au lieu de 32 : un vecteur sans gestionnaire, donc **ignoré en silence**. Le
> noyau n'avait plus de tick et rien ne le disait.
>
> La redirection est désormais posée par `Unmask`, au moment où un pilote réclame
> sa ligne — et pour cette ligne seulement.


##### AArch64 : GICv2 et GICv3 dans le même pilote

| | GICv2 | GICv3 |
| --- | --- | --- |
| Interface CPU | bloc MMIO commun (GICC), bancarisé par cœur | **registres système** `ICC_*_EL1` |
| SGI et PPI | banques du distributeur | un *redistributeur
* MMIO par cœur (GICR) |
| Destinataire d'une SPI | masque de huit bits (`GICD_ITARGETSR`) | affinité sur 64 bits (`GICD_IROUTER`) |
| Nombre de cœurs | huit au plus | non borné en pratique |
| Envoi d'une SGI | écriture MMIO (`GICD_SGIR`) | écriture système (`ICC_SGI1R_EL1`) |

Le passage aux registres système n'est pas cosmétique : une écriture MMIO
traverse le bus et coûte des dizaines de cycles là où un `msr` en coûte
quelques-uns. Sur le chemin d'acquittement, emprunté à chaque interruption, la
différence se voit.

**Le choix se fait à l'exécution.** Le noyau n'a aucune raison de figer laversion à la compilation, et le distributeur se décrit lui-même : les bits 7 à 4de `GICD_PIDR2` donnent la révision de l'architecture. Une seule lecture décide
du backend, et l'interface publique de `aarch64::GIC` ne change pas d'un iota.

> **Le registre d'identification n'est pas au même endroit.** `GICD_PIDR2` se
> trouve au décalage `0xFE8` en v2 et `0xFFE8` en v3. Ce n'est pas un détail de
> spécification : le distributeur d'un GICv2 n'occupe que quatre kilo-octets, et
> lire `0xFFE8` en sort — QEMU répond par un *abort
* externe, que rien n'attrape
> si tôt dans le démarrage. On interroge donc l'adresse de la v2 d'abord, qui est
> sûre sur les deux ; celle de la v3 n'est lue que si la première n'a rien
> reconnu.

Deux points appellent une attention particulière en v3. Le **redistributeur** de
chaque cœur doit être réveillé — `GICR_WAKER.ProcessorSleep` effacé, puis
l'attente que le contrôleur confirme — faute de quoi aucune interruption ne lui
parvient, et rien ne le signale. Et le **routage par affinité** (`GICD_CTLR.ARE`)
doit être armé *avant
* l'activation du groupe, sinon `GICD_IROUTER` reste lettre
morte.

`make ARCH=aarch64 GIC=3` bâtit et teste la machine avec un GICv3 ; `GIC=2`, la
valeur par défaut, garde le v2. Les deux passent la totalité des tests, et la
ligne `controleur :` du journal d'amorçage dit laquelle sert réellement.


##### RISC-V : Sv48 à côté de Sv39

RISC-V définit plusieurs formats emboîtés — Sv39 (trois niveaux, 39 bits de
virtuel), Sv48 (quatre niveaux, 48 bits), Sv57 (cinq). Passer de l'un à l'autre
ne change **que** le nombre de niveaux et le champ MODE de `satp` : l'encodage
d'une entrée, les permissions et les tailles de page sont identiques.

Le choix se fait ici **à la compilation**, et non à l'exécution comme pour le
GIC. Ce n'est pas une inconséquence : le nombre de niveaux est un paramètre de
type du parcoureur de tables, comme le backend de pagination lui-même est un
paramètre de type d'`AddressSpace`. Le rendre variable exigerait une indirection
sur le chemin le plus chaud du sous-système mémoire, ce que la règle du projet
écarte ([§3.6.2](#fs-couches)). `make ARCH=riscv64 SV=48` bâtit la variante à
quatre niveaux.

Le champ MODE de `satp` est **WARL** : une valeur que le processeur ne reconnaît
pas n'est pas refusée, elle est écartée en silence. Un noyau bâti pour Sv48 sur
un cœur qui l'ignore continuerait donc à tourner *sans traduction
* — et, l'image
étant projetée à l'identique, sans le moindre symptôme jusqu'à la première page
qui ne serait pas à son adresse physique. `Activate` relit donc `satp` et panique
plutôt que de laisser courir.

> **Une numérotation de niveaux qui ne survivait pas au format.** Le backend
> déclarait `SupportsLeafAt(level) { return level == 0 || level == 1; }`, ce qui
> était juste en Sv39 seulement : les niveaux y sont comptés depuis la racine, et
> en ajouter un décale tout d'un cran. En Sv48 les pages de 2 Mio tombaient au
> niveau 2 et se retrouvaient refusées — un format de traduction plus large qui
> savait faire *moins
* de choses que l'étroit. La spécification est pourtant
> explicite : « any level of PTE may be a leaf PTE ». La fonction renvoie
> désormais `true`, sans regarder le niveau.


##### Une horloge monotone, sur les trois architectures

Le compteur de battements répond à « combien de ticks » ; il ne sait pas dater un
événement plus finement qu'à la milliseconde. Mesurer la durée d'une commutation,
horodater une trace, calculer un délai : rien de tout cela n'y tient.

Les trois architectures possèdent pourtant un compteur libre bien plus fin. La
HAL l'expose tel quel — sa valeur brute et sa cadence — et fait la conversion une
seule fois, dans un `inline` de l'en-tête :

| Architecture | Compteur | Résolution sur QEMU |
| --- | --- | --- |
| x86_64 | **HPET**, à défaut le compteur de battements | 10 ns |
| AArch64 | `CNTVCT_EL0` | 16 ns (62,5 MHz) |
| RISC-V 64 | CSR `time` | 100 ns (10 MHz) |

Le HPET est le seul qui demande un pilote : un bloc de registres à projeter, dont
l'adresse vient de la table ACPI du même nom, et une période exprimée en
**femtosecondes** dont on déduit la cadence. Le pilote met en service le compteurprincipal et rien d'autre — ses comparateurs, qui seraient le socle d'échéancespar fil, ne sont pas utilisés. Il prend soin d'effacer explicitement le bit de
*legacy replacement routing*, qui détournerait l'IRQ 0 vers ses proprescomparateurs et emporterait l'horloge murale avec lui.
La conversion en nanosecondes se fait en deux temps — quotient puis reste — et ce
n'est pas un raffinement : `compteur × 1 000 000 000` déborde soixante-quatre bits
en quelques minutes à peine sur un compteur de quelques dizaines de mégahertz.


##### Deux défauts que seules ces deux sources ont pu révéler

**1. Le PIT délivrait deux interruptions par période.** Le canal 0 étaitprogrammé en mode 3 — onde carrée : la sortie monte au début de la période etredescend à la moitié, soit *deux transitions*. Le 8259A n'en retenait qu'une ;
l'entrée de l'IO-APIC les voit toutes les deux. L'horloge murale avançait donc
exactement deux fois trop vite, et `SleepMs(50)` ne durait que vingt-cinq
millisecondes.

Rien ne le disait. Le tick restait parfaitement régulier, l'ordonnanceur
tournait, les cent quatre-vingt-cinq tests passaient. C'est le test de
concordance entre les deux sources de temps — le compteur de battements contre le
HPET, lus en parallèle — qui l'a fait apparaître, et lui seul aurait pu. Le canal
est désormais en mode 2, générateur de fréquence : une impulsion, une
transition, une interruption, quel que soit le contrôleur.

> C'est l'argument entier pour deux horloges indépendantes : **une horloge qui
> dérive ne se dénonce jamais toute seule.** Il faut une seconde, bâtie sur un
> autre principe, pour la contredire.

**2. Tous les cœurs partageaient une seule GDT et une seule TSS.** Défautantérieur à ce chapitre, mais que le travail sur les contrôleurs a mis enévidence : un démarrage sur trois s'arrêtait au réveil des cœurs secondaires,
tantôt par panique, tantôt par redémarrage silencieux.

`HAL::CPU::Init` est appelée par **chaque** cœur, et commençait par remettre la
table commune à zéro avant de la remplir. Pendant les quelques centaines de
cycles de cette fenêtre, la GDT que le cœur d'amorçage désignait par son GDTR ne
contenait que des descripteurs nuls : la moindre interruption y rechargeait un
sélecteur invalide, levait une faute de protection, échouait à la traiter, et la
machine redémarrait sans un mot. À quoi s'ajoutait une seconde impossibilité —
`ltr` marque le descripteur de TSS *occupé*, et un second `ltr` sur un
descripteur déjà occupé lève une faute de protection générale.

Une GDT, une TSS et une pile de double faute **par cœur** referment les deux. Le
tout vit en `.bss` : rien dans l'image, seulement à l'exécution.

> Le motif est celui du [§3.4.0.7](#smp-placement), sous un autre visage. Là il
> s'agissait de registres bancarisés qu'il fallait armer localement ; ici, de
> structures en mémoire que rien n'obligeait à partager — et que le code
> partageait par simple absence de décision.

**3. Le rechargement des sélecteurs effaçait la base per-CPU.** Corollaire duprécédent, trouvé en le corrigeant. La base que `Cpu::Current()` interroge vitdans le MSR `IA32_GS_BASE`, et *tout
* chargement de GS — y compris celui d'un
descripteur plat, quelques instructions après le `lgdt` — la remet à zéro. Un
cœur secondaire qui venait de la poser la perdait aussitôt, et `Cpu::Current()`
retombait pour toujours sur son repli : un parcours de table à chaque appel, là
où une lecture de registre était promise. Le défaut était **silencieux** — le
repli donne la bonne réponse. `GDT::Init` sauve donc la base et la repose.


<a id="mod-crc32"></a>

#### 3.3.18. La somme de contrôle CRC-32C (`lib/crc32.hpp`)

Un noyau a besoin d'une somme de contrôle bon marché : vérifier une table du
firmware, détecter la corruption d'un bloc, indexer une chaîne. Les trois
architectures savent en calculer une **dans le silicium**, et la différence avec
une boucle logicielle se compte en ordre de grandeur.


##### Le choix du polynôme, qui n'en est pas un

Ce module calcule le **CRC-32C**, dit de Castagnoli — et non le CRC-32 de
l'IEEE 802.3 que produisent gzip, PNG ou Ethernet. Les deux portent le même nom
d'usage et ne donnent pas les mêmes valeurs.

Ce n'est pas une préférence, c'est une contrainte :

| Architecture | Polynômes que le matériel sait faire |
| --- | --- |
| x86_64 (SSE 4.2) | **Castagnoli seulement** |
| AArch64 (ARMv8 CRC) | IEEE 802.3 *et
* Castagnoli |
| RISC-V (Zbc) | n'importe lequel — `clmul` est générique |

L'instruction `crc32` du SSE 4.2 ne connaît qu'un polynôme, câblé. Retenir
l'IEEE 802.3 reviendrait donc à renoncer à l'accélération sur x86_64,
c'est-à-dire à renoncer à l'objet même du module. Le CRC-32C n'y perd rien : ses
propriétés de détection sont meilleures sur les messages courts, et c'est lui
qu'emploient iSCSI, SCTP, ext4 et btrfs.


##### Deux niveaux de choix, et pourquoi ils ne sont pas au même endroit

Le module superpose deux décisions qu'il serait tentant de confondre :

```text
compilation   →  quelle famille de processeurs ?   arch/current_crc32.hpp
exécution     →  quelle génération de celle-ci ?   Crc32::IsAvailable()
```

La première est un `#if`, comme pour la pagination ou le contrôleur
d'interruptions : une image ne tourne de toute façon que sur une architecture.
La seconde ne peut pas l'être — le SSE 4.2 date de 2008, le jeu CRC d'ARMv8
n'est obligatoire qu'à partir d'ARMv8.1, et un noyau bâti pour une famille doit
tourner sur toutes ses générations. C'est le cinquième point de sélection
d'architecture du noyau, après `current.hpp`, `current_paging.hpp`,
`current_cache.hpp` et `current_smp.hpp`.

Le contrat qu'un backend doit remplir tient en trois fonctions — `IsAvailable`,
`Name`, `Update` — et il est délibérément minuscule : un backend ne décide de
rien, il répond « je sais faire » et consomme un tampon. L'ensemencement,
l'inversion finale et le choix restent au code générique. **C'est ce qui garantit
que les quatre chemins s'accordent.**

> Le découpage suit celui qu'emploie la [HAL Intel pour
> Zephyr](https://github.com/intel/hal-intel) : un backend matériel mince,> ignorant de l'OS, sous une couche d'intégration qui en fait quelque chose> d'utilisable. Aucun code n'en a été repris — la structure seule est commune,
> et c'est déjà celle des quatre autres points de sélection d'AuraOS.


##### Ce que chaque architecture apporte

**x86_64 — l'instruction `crc32`.** Elle prend un accumulateur dans un registregénéral et un opérande d'un à huit octets. Malgré son nom, elle n'appartient auSSE que par son bit de présence : elle ne touche aucun registre XMM. C'est ce
qui la rend utilisable ici, alors que le noyau compile avec `-mno-sse` et ne
sauve jamais l'état vectoriel à la commutation.

Elle est appelée en assembleur en ligne plutôt que par les intrinsèques
`_mm_crc32_u*` : celles-ci exigent `-msse4.2` sur l'unité de compilation
entière, ce qui autoriserait le compilateur à émettre de vraies instructions SSE
ailleurs dans le même fichier — et le noyau n'y survivrait pas. Détection par
`CPUID.1:ECX[20]`.

**AArch64 — les intrinsèques de l'ACLE.** `<arm_acle.h>` est un en-tête fournipar le *compilateur*, non par une bibliothèque C : il reste disponible enfreestanding, où `-nostdinc++` a écarté tout le reste. `__crc32cd` consomme huit
octets, `__crc32cb` un seul. L'extension n'est activée que sur la fonction qui
en a besoin, par `[[gnu::target("crc")]]` : le reste du noyau continue de ne
produire que des instructions du socle ARMv8.0. Détection par
`ID_AA64ISAR0_EL1.CRC32`.

**RISC-V — la construction, faute d'instruction.** C'est le cas intéressant :RISC-V **n'a pas d'instruction CRC**. L'extension Zbc offre `clmul`, lamultiplication sans retenue — le produit de deux polynômes sur GF(2). C'est la
brique, pas l'ouvrage.

Un CRC est un reste de division polynomiale, et la division se ramène à deux
multiplications quand on connaît d'avance le quotient de `x^64` par le
polynôme : c'est la **réduction de Barrett**. Le calcul se fait entièrement en
représentation réfléchie — celle où le CRC-32C vit déjà — sans jamais inverser
un mot, grâce à l'identité `clmul(rev(u), rev(v)) = rev(clmul(u, v))` : le
produit sans retenue commute avec l'inversion de bits.

Pour quatre octets, en notant `s` l'état mêlé aux données :

```text
q   = clmul(s, MU)   tronqué à 32 bits      MU   = 0xDEA713F1
crc = clmul(q, POLY) décalé de 32 bits      POLY = 0x105EC76F1
```

Deux multiplications par mot, là où la table demandait quatre lectures et quatre
décalages. Détection par la chaîne `riscv,isa` du Device Tree — RISC-V n'expose
aucun registre d'identification des extensions au mode superviseur, ce qui est
une différence de fond avec les deux autres, où une instruction suffit à
interroger le matériel lui-même.

À défaut de tout cela, une table de 256 entrées bâtie **à la compilation** : le
noyau n'exécute aucun constructeur statique, et une table calculée au démarrage
serait une dépendance d'initialisation de plus à ordonner.


##### Les constantes ne se relisent pas à l'œil

Une erreur d'un seul bit dans `MU` ou `POLY` donnerait un CRC faux — mais parfaitement **stable et reproductible**, donc invisible tant  qu'aucune seconde implémentation ne vient le contredire. C'est la forme de bogue la plus coûteuse : elle ne se manifeste que le jour où deux machines doivent s'entendre.

Les constantes ont donc été dérivées puis vérifiées contre une implémentation de référence *avant
* d'être écrites, et le test `crc32.somme_materielle_egale_la_table` refait cette vérification à chaque démarrage — **toutes les longueurs de 0 à 1024 octets**, mille vingt-cinq comparaisons, pour que chaque reliquat possible de la boucle large tombe juste.

Un second test ferme la porte qui restait entrouverte : si le module retombait en silence sur sa table, la comparaison précédente deviendrait creuse — elle opposerait le chemin logiciel à lui-même et passerait avec éclat.
`crc32.la_detection_est_suivie_d_effet` vérifie donc l'articulation et non le calcul : quand le backend dit savoir faire, le module doit l'employer.


##### Deux réglages d'émulation qu'il a fallu corriger

**Le modèle de processeur x86 par défaut de QEMU est trop ancien.** `qemu64` n'annonce pas le SSE 4.2, que tout x86_64 réel possède depuis 2008 : le noyau détectait correctement son absence et retombait — correctement — sur sa table.Le chemin matériel n'était donc jamais exercé par les tests, et un bogue s'y serait caché indéfiniment. La machine émulée demande désormais`-cpu qemu64,+sse4.2`.

**Le filtre de profondeur du Device Tree écartait les nœuds de cœur.** La lecture de `riscv,isa` avait été placée après une garde qui n'accepte que les enfants directs de la racine — or les cœurs vivent à `/cpus/cpu@0`, un niveau plus bas. La propriété n'était jamais vue, `HasZbc()` répondait toujours `false`, et le RISC-V restait lui aussi sur sa table. Le symptôme était exactement celui d'une machine sans Zbc : rien, dans le comportement du noyau, ne distinguait les deux.
<a id="mod-hal-x86"></a>

#### 3.3.19. Complément de la HAL x86_64, d'après la HAL Intel pour Zephyr

La [HAL Intel](https://github.com/intel/hal-intel) (BSD-3-Clause) a servi de grille de lecture pour repérer ce qui manquait ici. Elle n'a pas été copiée — son code ne s'appliquerait d'ailleurs pas.
##### Ce qu'elle est, et ce qui n'en transfère pas

Le dépôt vise l'**Integrated Sensor Hub** : un cœur x86 embarqué à l'intérieur des SoC Intel, sous Zephyr. Son `bsp_sedi` couvre les périphériques de ce SoC — DMA, GPIO, I2C, IPC, SPI, USART — dont **aucun n'existe sur une machine q35**, la cible d'AuraOS. Les recopier aurait produit du code inatteignable.

Deux choses en transfèrent réellement :

| Ce qui vient de la HAL Intel | Ce qu'AuraOS en fait |
| --- | --- |
| `sedi_driver_common.h` : capacités et cycle de vie uniformes, séparés du pilote | Un module qui **décrit** le matériel, distinct de ceux qui l'utilisent |
| `sedi_driver_rtc.h` : l'horloge temps réel comme brique de base de la HAL | Le manque fonctionnel le plus net d'AuraOS, comblé ici |

Le premier point est le plus utile. Dans la HAL Intel, un pilote ne devine pas
son matériel : il l'interroge par une interface séparée. AuraOS faisait
l'inverse — `CPUID` était appelée en trois endroits sans rapport, chacun avec sa
propre structure de retour et son propre bloc d'assembleur.


##### `cpuid.hpp` — décrire le processeur, une fois

Une capacité matérielle est une **propriété de la machine**, pas de son
consommateur. La découvrir trois fois, c'est s'exposer à ce que les trois
réponses divergent le jour où l'une des lectures se raffine.

Le module rassemble donc l'identité — fondeur, chaîne de modèle, famille,
modèle, révision, identifiant APIC — et dix-neuf capacités nommées, chacune
décrite par un triplet feuille / registre / bit.

**Il n'active rien.** Poser `CR4.OSXSAVE` parce que `XSAVE` est annoncé seraitune décision, et les décisions appartiennent à qui saura les défaire.
> **Le piège des feuilles hors bornes.** Interroger une feuille au-delà de ce
> que le processeur reconnaît n'a pas de réponse normalisée : Intel rend le
> contenu de la plus haute feuille valide, AMD et QEMU rendent des zéros. Une
> lecture naïve croirait donc, sur du matériel Intel, à des capacités
> parfaitement crédibles et sans aucun rapport. `Has` borne avant de lire.

> **Famille et modèle ne se recomposent pas pareil.** Les deux champs sont
> scindés en une base et une extension, héritage de l'époque où quatre bits
> suffisaient. La famille étendue **s'ajoute** à la base ; le modèle étendu se
> **concatène** en poids fort. Confondre les deux décale d'une génération
> entière de processeurs.


##### `msr.hpp` — les registres spécifiques au modèle

Le noyau en lisait déjà un — la base per-CPU — avec un bloc d'assembleur écrit à
la main et un numéro en constante locale. Trois choses s'y perdaient : le numéro
n'était nommé qu'à un endroit, la recomposition des deux moitiés de trente-deux
bits était réécrite à chaque usage, et rien ne disait que ces instructions sont
sérialisantes — donc à tenir hors des chemins chauds.

Les bits d'`IA32_EFER` restent déclarés par `arch_registers.hpp`, où ils
vivaient : les redéclarer ici en aurait fait deux sources de vérité pour la même
poignée de bits.


##### `HAL::Rtc` — la date, que rien d'autre ne donne

C'est le manque fonctionnel que la lecture de la HAL Intel a rendu évident. Le
noyau savait compter depuis son propre démarrage — `Ticks`, le compteur monotone
du [§3.3.17](#mod-controleurs) — et c'est tout. Il ne savait pas **quel jour on
est**, et aucun compteur libre ne le lui dirait : il faut une pile de sauvegarde
et un circuit qui tourne machine éteinte.

Sans cela, pas d'horodatage de fichier, pas de date de dernière modification,
pas de journal exploitable après coup — un manque que la couche de fichiers
finira par rencontrer.

| Architecture | Circuit | Ce qu'il rend |
| --- | --- | --- |
| x86_64 | MC146818 (« CMOS ») | six champs séparés, en BCD, via les ports 0x70/0x71 |
| AArch64 | PL031 | un registre : les secondes depuis l'époque |
| RISC-V 64 | Goldfish RTC | deux registres : les nanosecondes depuis l'époque |

Les deux derniers tiennent en trente lignes. Le x86 en demande cinq fois plus,
et ses deux pièges méritent d'être nommés :

**La fenêtre de mise à jour.** Le circuit rafraîchit ses registres une fois parseconde, et ils sont alors incohérents entre eux. Attendre la fin de la mise àjour ne suffit pas : elle peut survenir **entre** deux de nos six lectures, et
l'on obtiendrait 12:59:59 devenu 13:59:59 — une heure d'écart pour une seconde
écoulée. La parade est de lire deux fois de suite et d'exiger l'identité : deux
lectures identiques n'ont pas pu enjamber une mise à jour.

**Le codage BCD.** Chaque quartet porte un chiffre décimal, si bien que l'octet`0x59` vaut cinquante-neuf et non quatre-vingt-neuf. L'oublier ne se voit pastout de suite — les dix premières secondes de chaque minute sont identiques dans
les deux codages.

La conversion vers et depuis l'époque vit dans `src/core/rtc.cpp`, partagée par
les trois architectures : le x86 est le seul à livrer des champs séparés, les
deux autres rendent directement un temps depuis l'époque et n'ont besoin que de
la réciproque.


##### Ce que les tests ont attrapé

L'aller-retour entre les deux conversions est éprouvé sur un demi-siècle, par
pas d'un million de secondes — un nombre premier, donc mal aligné exprès, pour
ne pas tomber toujours au même endroit du mois. Mille huit cents comparaisons.

Le contrôle a d'ailleurs joué dans le sens inattendu : sur les neuf dates de
référence écrites à la main, **une était fausse** — un 29 février 1972 à midi,
auquel j'avais attribué la valeur du 1er mars à minuit. Le noyau calculait juste
et le test l'accusait à tort. Recalculer les neuf constantes contre une
implémentation indépendante a réglé la question, et c'est le bon réflexe : une
table de valeurs attendues écrite de mémoire n'est pas une référence.

Un second test vise ce qui trompe le plus : une horloge **figée**. Une lecture
qui échouerait à mi-chemin et rendrait toujours le même instant aurait toutes
les apparences du bon fonctionnement. On la confronte donc au compteur de
battements, source entièrement indépendante.

Enfin, les tests propres au x86 vivent sous `arch/x86_64/test_x86.cpp` et non
sous `src/test/` : le Makefile ne compile les sources d'une architecture que
pour elle, et l'absence de ce fichier des deux autres compilations tient lieu de
garde — aucun `#if` n'est nécessaire.


<a id="mod-audit-pair"></a>

#### 3.3.20. Six défauts trouvés par comparaison avec un noyau pair

Le noyau [x86_64-kernel de J. Bouron](https://github.com/JBouron/x86_64-kernel)couvre exactement le même terrain qu'AuraOS — ACPI, LAPIC et IO-APIC, IPI,pagination, ordonnanceur, tests intégrés — sur une seule architecture. Cela en
fait une grille de lecture précieuse : là où deux implémentations
indépendantes divergent, l'une des deux a tort.

Six défauts en sont sortis. Aucun ne se manifestait sous QEMU ; **c'est
précisément ce qui les rendait coûteux**.


##### 1. L'attente du réveil n'avait aucun rapport avec le temps

La spécification multiprocesseur d'Intel prescrit dix millisecondes entre l'INIT
et le SIPI. AuraOS comptait des instructions `pause` :

```text
ShortDelay(10)  →  10 000 tours de `pause`
```

Sur un processeur à trois gigahertz, un `pause` coûte quelques dizaines de
cycles : la boucle entière dure environ un dixième de milliseconde, soit **cent
fois moins que le délai requis**. Un cœur secondaire à qui l'on envoie le SIPI
avant qu'il n'ait fini de se réinitialiser l'ignore, et reste éteint sans un mot.

Cela passait sous émulation, où l'AP répond instantanément. Sur du matériel réel,
la machine aurait démarré avec un seul cœur, et le journal aurait annoncé
« aucune réponse, abandonné » sans que rien n'oriente vers la cause.

Le noyau dispose désormais d'une horloge monotone ([§3.3.17](#mod-controleurs)),
en service bien avant le réveil des cœurs. L'attente est mesurée.


##### 2. Le second SIPI pouvait réveiller un cœur deux fois

AuraOS envoyait deux SIPI, comme le prescrit la lettre de la spécification. Le
noyau pair note — après l'avoir manifestement rencontré — que le second peut
réveiller l'AP une seconde fois, et que cela « mène à toutes sortes de
problèmes, par exemple compter deux fois le même processeur ».

Le démarrage sérialisé d'AuraOS repose entièrement sur l'équation *un réveil =
un cœur
* : le cœur réveillé lit `g_starting` pour savoir quel `CpuLocal` lui
revient, puis incrémente le compteur des cœurs en ligne. Un double réveil ferait
compter deux fois le même processeur **et** rejouerait sur lui une
initialisation d'ordonnanceur qu'il a déjà faite — alors qu'il s'exécute déjà
dans son fil de repos.

Un seul SIPI est envoyé désormais. Si jamais il se perdait, la couche générique
le verrait : elle attend que le cœur se déclare en ligne, et le laisse hors
ligne sinon.


##### 3. Les contraintes du vecteur SIPI n'étaient vérifiées nulle part

Le SIPI ne transporte pas une adresse mais un **numéro de page sur huit bits** :
le cœur démarre à `vecteur << 12`. Trois contraintes en découlent, et aucune ne
produirait de message si elle était violée — un cœur mal adressé démarre
simplement ailleurs, et se tait.

| Contrainte | Pourquoi |
| --- | --- |
| Aligné sur une page | Les douze bits de poids faible n'existent pas dans le SIPI |
| Sous le premier mégaoctet | Huit bits de numéro de page, pas un de plus |
| Hors de la plage 0xA0–0xBF | Elle recouvre la mémoire vidéo du PC/AT |

La troisième ne figure **que** dans la spécification multiprocesseur, pas dans le
manuel Intel 64 — c'est le noyau pair qui la signale. Les trois sont maintenant
des `static_assert`, doublées d'un test qui survivrait à un déménagement du
trampoline dans un autre module.


##### 4. La calibration du timer APIC pouvait rendre une valeur plausible et fausse

Le timer est mesuré en le laissant décompter pendant une fenêtre connue. En mode
un coup, arrivé à zéro il s'arrête et y reste. Si la fenêtre dure plus longtemps
que le décompte, on lit donc zéro — et l'on en déduit que le timer a parcouru la
totalité de ses quatre milliards de pas.

Le décompte de rechargement calculé serait alors énorme : le timer de chaque cœur
secondaire serait armé pour des dizaines de secondes, et **la préemption y
disparaîtrait**. Sans erreur, sans message : le noyau aurait simplement l'air
lent. Le noyau pair panique dans ce cas ; AuraOS refuse la mesure, et le cœur
continue sans minuterie locale plutôt qu'avec une fausse.

Dans la foulée, la seconde boucle d'attente de cette même fonction s'est révélée
**non bornée** — alors que la première, dix lignes plus haut, l'était. Elles'exécute sur un cœur secondaire et interroge une horloge tenue par un *autre*cœur : si celui-ci cessait de battre, le secondaire y tournerait indéfiniment.


##### 5. La console pouvait figer la machine

Les trois pilotes d'UART attendaient que la file d'émission se vide, **sans
borne** :

```cpp
while ((IO::PortIn8(COM1 + UART_LINE_STATUS) & LINE_STATUS_TX_EMPTY) == 0) {
}
```

Un UART absent, mal initialisé, ou dont l'émulateur ne vide jamais la file
suffit à y bloquer le noyau pour toujours. Et c'est le pire endroit possible pour
une attente non bornée : **la console est le chemin du diagnostic**. Le noyau
perd du même coup la capacité de dire qu'il va mal, et la panne se présente comme
un gel inexplicable.

Les trois boucles sont bornées. Perdre un caractère est un moindre mal : la
sortie se dégrade, le noyau continue.


##### 6. Le compteur de battements échappait à la discipline du noyau

`g_ticks` était déclaré `volatile`. Il est pourtant écrit par le cœur d'amorçage
et lu par les autres — la calibration du timer par cœur s'en sert comme étalon,
depuis un cœur secondaire.

`volatile` ne dit rien de la cohérence entre processeurs. Il interdit au
compilateur de garder la valeur en registre, ce qui suffit à faire terminer les
boucles d'attente — c'est pourquoi cela fonctionnait — mais c'est formellement
une course, et surtout **une exception silencieuse à la règle que le noyau suit
partout ailleurs** : tout état partagé entre cœurs est un `memory::Atomic`.

Il l'est désormais, en ordre relâché : rien ne dépend de ce compteur pour publier
d'autres écritures, et il se compile vers la même instruction qu'avant.


##### Ce que l'exercice apprend

Les six défauts ont une forme commune : **ils produisent un comportement
plausible**. Un cœur qui ne démarre pas, une préemption qui disparaît, un
caractère perdu, une course qui ne se manifeste jamais — rien de tout cela ne
lève d'exception ni n'imprime de message. Ce sont exactement les défauts qu'un
test ne trouve pas, parce qu'il faudrait déjà les soupçonner pour l'écrire.

Une seconde implémentation, écrite par quelqu'un d'autre, en trouve plusieurs en
une lecture. C'est un usage de la comparaison qui vaut mieux que la recopie.


<a id="mod-console"></a>

#### 3.3.21. La console : UTF-8, cadres et séquences d'échappement

Le noyau écrit du français — « amorçage », « cœur », « détectés » — et voudrait
des cadres. Il le faisait jusqu'ici en envoyant des octets bruts à deux
périphériques qui n'ont **pas du tout les mêmes besoins**, et l'un des deux s'en
sortait par accident.


##### Le défaut, et pourquoi il ne se voyait qu'à moitié

Un terminal moderne comprend l'UTF-8 : les octets transmis tels quels par l'UART
s'y affichaient correctement depuis toujours. Le journal série était impeccable.

L'écran VGA, lui, est une matrice de cellules dont le générateur de caractères
n'est pas de l'ASCII mais la **page de code 437**, celle du PC d'origine. Chaque
caractère accentué y arrivait sous forme de ses deux octets UTF-8, écrits dans
deux cellules successives :

```text
UART :  amorçage          (correct depuis toujours)
VGA  :  amorÃ§age         (deux glyphes pour un caractère)
```

Personne ne regardait l'écran VGA — les tests lisent le port série. Le défaut
était donc à la fois permanent et invisible.


##### Deux natures de sortie, et une seule frontière

La correction ne consiste pas à traduire quelque part au passage, mais à
reconnaître que **le flux et la matrice sont deux choses différentes** :

| | **Flux** | **Matrice** |
| --- | --- | --- |
| Exemple | UART 16550, PL011, NS16550A | écran VGA texte 80×25 |
| Modèle | des octets qui défilent | des cellules adressables |
| Qui interprète | le terminal à l'autre bout | **le noyau lui-même** |
| Disponibilité | les trois architectures | x86_64 seulement |

La HAL expose désormais les deux, et ne tranche pas. Un moteur de terminal
partagé (`kernel/src/core/terminal.cpp`) décode et interprète **une fois**, puis
alimente chaque sortie dans les termes qu'elle comprend :

```text
octets ─┬──────────────────────────────► flux, intacts
        │
        └─► UTF-8 ─► ANSI ─► curseur ──► matrice, cellule par cellule
```

Transmettre les octets bruts au terminal n'est pas un pis-aller : c'est le
meilleur rendu possible. Il gère le défilement, l'historique, le
redimensionnement, les 256 couleurs — tout ce que le noyau ne fera jamais.


##### Le décodeur est incrémental, et strict

Incrémental parce que `Printf` émet son résultat par morceaux : un « é » peut
voir son premier octet partir dans un appel et le second dans le suivant. Un
décodeur exigeant la séquence entière couperait le caractère en deux.

Strict parce qu'il refuse les **surlongueurs** — la même valeur écrite sur plus
d'octets que nécessaire — et les demi-substituts. C'est la faille classique des
décodeurs permissifs : deux écritures pour un même caractère font échouer toute
comparaison, et une séquence mal formée acceptée produit un point de code
arbitraire dont personne ne remonterait jusqu'à l'octet fautif.


##### Les séquences d'échappement

| Séquence | Effet |
| --- | --- |
| `ESC [ n A/B/C/D` | curseur haut / bas / droite / gauche |
| `ESC [ r ; c H` (ou `f`) | position absolue |
| `ESC [ n G` | colonne absolue |
| `ESC [ n J` | effacer l'écran (fin, début, tout) |
| `ESC [ n K` | effacer la ligne (fin, début, tout) |
| `ESC [ n ; … m` | couleurs, gras, inversion, remise à zéro |
| `ESC [ s` / `ESC [ u` | sauver / restaurer la position |
| `ESC [ ? … h/l` | modes privés DEC — consommés, sans effet |
| `ESC c` | remise à zéro complète |

**Toute séquence non reconnue est consommée et ignorée.** C'est la propriété quicompte : une séquence inconnue qui s'imprimerait laisserait des `[0;1;33m` entravers de l'écran, et rendrait la sortie moins lisible que si l'on n'avait rien
tenté.

Les couleurs demandent une traduction que rien ne laisse deviner : **les codes
ANSI ne suivent pas l'ordre du VGA**. ANSI compte noir, rouge, vert, jaune,
bleu ; le VGA noir, bleu, vert, cyan, rouge. Les transmettre sans permuter
donnerait un terminal aux couleurs inversées par rapport à l'écran.


##### Ce que la page 437 sait faire, et ce qu'il lui manque

Elle couvre tout le français — é è à ç ù â ê î ô û ë ï ü ö ÿ, majuscules
comprises — **et un jeu complet de traits de cadre**. C'est l'une des rares
choses qu'elle fait mieux que l'ASCII : un cadre en `+---+` se lit toujours
comme un pis-aller.

Il lui manque **l'e dans l'o**, qu'aucun PC n'a jamais eu, et que le noyau
emploie partout : « cœur ».

##### Dessiner l'e dans l'o

Le générateur de caractères VGA n'est pas une ROM : en mode texte, chaque
cellule porte un numéro, et le matériel va chercher la forme correspondante dans
une **table de glyphes en RAM** — le plan 2 de la mémoire vidéo, où le BIOS a
recopié la page 437. Qui dit RAM dit réinscriptible ; c'est le principe des
polices PSF de la console Linux.

`arch/x86_64/vga_font.cpp` en fait un usage minimal : deux glyphes 8×16, « œ »
et « Œ », dessinés dans deux positions que rien dans le noyau n'utilise.

| Position | Glyphe d'origine | Remplacé par |
| --- | --- | --- |
| 0x9E | ₧ (peseta, abolie en 2002) | œ |
| 0xA9 | ⌐ (négation inversée) | Œ |

Les formes suivent la grille de la police d'origine — minuscule sur les lignes
5 à 11 comme son « o », majuscule sur les lignes 2 à 11 comme son « O » —
faute de quoi le glyphe sauterait aux yeux au milieu d'un mot. Huit points de
large pour deux lettres, c'est étroit : la panse du « o » et celle du « e »
partagent leur trait central, comme dans une ligature.

Le prix est un basculement du matériel. Le plan 2 n'est pas accessible en mode
texte : il faut reprogrammer le séquenceur et le contrôleur graphique pour le
projeter à 0xA0000, écrire, puis **tout restaurer** — les valeurs d'origine sont
relues, pas supposées. Une restauration oubliée laisserait l'écran projeté sur
la table de glyphes, et chaque caractère écrit ensuite corromprait une lettre.
Pendant l'opération, la mémoire de texte n'est plus projetée : les
interruptions sont masquées, et l'installation a lieu une seule fois, à
l'amorçage, avant que le moindre autre cœur n'existe.

**L'installation se vérifie en relisant.** Une carte qui ignorerait laréécriture afficherait encore une peseta à la place de « œ », et le noyaucroirait avoir réussi. En cas d'écart, la traduction vers la page 437 rend
« inconnu », et le moteur retombe sur son substitut en deux lettres — « coeur »
se lit, « cur » ou « c?ur » non. C'est le moteur et non la HAL qui choisit ce
substitut, et la répartition n'est pas arbitraire : **lui seul peut dépenser
deux cellules pour un point de code**.


##### Les erreurs : où `Result` sert, et où il nuirait

Une console est un cas particulier — c'est le chemin par lequel on rapporte les
erreurs des autres. Une écriture qui échoue **n'a nulle part où le dire**.

L'API se sépare donc en deux registres :

- **Ce dont l'appelant peut faire quelque chose** rend un
  `ConsoleResult<T>` : mise en service, positionnement du curseur, tracé,
  dimensions. Un cadre qui déborde de l'écran est une erreur de programmation,
  et le dire tôt vaut mieux que dessiner de travers.

- **L'écriture de diagnostic** — `Print`, `Printf`, `Status` — reste `void`.
  Elle est appelée à plus de cent endroits, souvent depuis des chemins de
  panique. `Result` étant `[[nodiscard]]`, la faire rendre un résultat aurait
  exigé un `(void)` à chacun de ces endroits : du bruit, et aucune sûreté. Ce
  qui a échoué reste consultable par `LastError()`.

Neuf valeurs, chacune correspondant à une **décision différente** de
l'appelant et non à une nuance de diagnostic : `NoOutput`, `NotInitialised`,
`NoTextMatrix`, `OutOfBounds`, `InvalidArgument`, `InvalidUtf8`,
`MalformedSequence`, `UnsupportedGlyph`, `TransmitTimeout`.

La distinction entre `NoTextMatrix` et `OutOfBounds` illustre le principe : une
machine sans écran texte refuse *toute
* position, et le dire « hors bornes »
laisserait croire qu'une autre position aurait marché.


##### Ce que les tests vérifient

Les tests de rendu lisent **la mémoire vidéo elle-même**, à 0xB8000 : c'est la
seule façon de savoir ce que le matériel voit, et non ce que le noyau croit lui
avoir envoyé. Ils vérifient que « éàçùôê » occupe six cellules portant les
positions 0x82, 0x85, 0x87, 0x97, 0x93 et 0x88 de la page 437 ; que « cœur »
en occupe quatre, l'e dans l'o à la position 0x9E ; que la table de glyphes
relue dans le plan 2 porte bien les formes dessinées, et que le texte s'écrit
encore au bon endroit après le basculement ; que les angles d'un cadre double sont bien ╔ ╗ ╚ ╝ ; et qu'un
titre se centre **en comptant les caractères et non les octets** — les compter
en octets décalerait le titre d'une cellule par accent, et le cadre paraîtrait
bancal sans qu'on sache pourquoi.

Les tests indépendants de l'architecture éprouvent le contrat : que `Size` et
`MoveTo` s'accordent sur l'existence d'un écran, que chaque valeur d'erreur ait
un message, et surtout qu'**aucune entrée ne fasse trébucher le moteur** — une
séquence tronquée, un octet de continuation orphelin, une surlongueur, un
paramètre à onze chiffres. Le test se termine en écrivant une phrase et en
vérifiant qu'elle sort : rester coincé dans un état d'échappement rendrait la
console muette pour le reste de la vie du système.

Un dernier test tient la contrepartie, et elle est indispensable : une entrée
**valide** ne doit signaler aucune erreur. Sans lui, un moteur qui se plaindraitde tout passerait le test de robustesse sans qu'on s'en aperçoive.

<a id="mod-iommu"></a>

#### 3.3.22. L'IOMMU — phase 1 : l'audit avant la première ligne de code

Ce chapitre relate l'**audit** qui précède l'implémentation de l'IOMMU. Il est
écrit avant elle, et volontairement : ce qu'on croit savoir d'un dépôt avant de
l'avoir relu est presque toujours faux sur un point qui coûte cher plus tard.

##### Ce que le noyau possède déjà, et qu'il ne faut surtout pas réécrire

L'audit a cherché, pour chaque besoin d'une IOMMU, s'il existait déjà une
réponse dans le dépôt. La récolte est meilleure qu'attendu.

| Besoin | Ce qui existe | Fichier |
| --- | --- | --- |
| Lire et écrire des registres | `MmioRegion`, `Register`, `ReadOnly`, `WriteOnly` | `memory/mmio/mmio_mapping.hpp` |
| Projeter les registres d'une unité | `MapDevice`, type `Device` imposé | `memory/mmio/mmio_mapping.hpp` |
| Tables à plusieurs niveaux | `PageTableWalker<Format>` | `memory/vmm/page_table_walker.hpp` |
| Trames pour les tables de traduction | `PhysicalMemoryManager` | `memory/pma/zone.hpp` |
| Exclusion mutuelle sous interruption | `IrqSpinlock`, `LockGuard` | `memory/sync/` |
| Adresses non confondables | `PhysicalAddress`, `DeviceAddress` | `memory/core/address.hpp` |
| Erreurs sans exceptions | `MemoryResult<T>`, `MemoryStatus` | `memory/core/memory_error.hpp` |
| Tables ACPI | recherche par signature (RSDT/XSDT) | `arch/x86_64/acpi.cpp` |
| Device Tree | parcours par visiteur | `kernel/device_tree.hpp` |
| Vidange des caches | `arch::Cache` | `arch/<arch>/cache.hpp` |

Le plus précieux de la liste est `PageTableWalker`. Il ne connaît rien du format
des entrées : il descend, crée les tables manquantes, choisit la plus grande
page utilisable, et délègue chaque manipulation de bit à un descripteur
`Format`. Or les tables de second niveau d'Intel VT-d, les tables hôtes
d'AMD-Vi et les tables stage-1 d'ARM ont toutes la même *géométrie
* que celles
du processeur — index de neuf bits, tables de 512 entrées de huit octets — et
ne diffèrent que par l'encodage. C'est exactement la frontière que le
parcoureur a déjà tracée.

Il faudra cependant l'élargir sur deux points. Il est écrit pour des
`VirtualAddress` et des `MemoryAttributes` ; une IOMMU manipule des
`DeviceAddress` et des droits qui ignorent l'exécution. Paramétrer ces deux
types — avec les valeurs actuelles par défaut — est une modification additive
qui ne touche aucun appelant existant. L'alternative, convertir les adresses à
la frontière, reviendrait à jeter la distinction de types au moment précis où
elle protège le plus.

##### Ce qui manque, et qu'il faudra donc écrire

Quatre manques, dont un beaucoup plus lourd que les autres.

**Il n'y a aucun bus PCI.** La recherche est sans appel : `PCI` n'apparaît dansle dépôt que dans des commentaires. Ni énumération, ni espace de configuration,ni BDF, ni BAR. Cela n'avait jusqu'ici aucune importance — la HAL câble en dur
les quelques périphériques qu'elle connaît. Mais une IOMMU ne traduit pas « la
mémoire » : elle traduit les accès **d'un périphérique donné**, désigné par son
identifiant sur le bus. Sans énumérateur PCI, on ne sait pas à quoi appliquer
quoi, et l'IOMMU n'a rien à isoler. Le bus PCI n'est donc pas une dépendance
annexe de ce jalon : c'en est le préalable.

**Les tables ACPI de remappage sont absentes du lecteur.** `FindTable` saitchercher n'importe quelle signature, mais reste dans l'espace de noms anonymed'`acpi.cpp`, et seules `APIC`, `SRAT`, `SLIT` et `HPET` sont analysées. Il faut
y ajouter `DMAR`, `IVRS` et `MCFG`. Le point délicat n'est pas l'analyse mais
le **moment** : les tables ne sont lues qu'une fois, pendant `EarlyInit`, tant
que l'identité des premiers gigaoctets tient encore, et l'adresse du RSDP n'est
pas conservée. La convention du dépôt est claire — l'IO-APIC et le HPET
enregistrent tôt une description dans un tableau statique borné, et projettent
tard. Les nouvelles tables suivront la même règle.

**Les codes d'erreur ne couvrent pas le matériel.** `MemoryError` a été conçupour un gestionnaire mémoire, où rien ne tombe en panne. Une IOMMU introduitdes échecs qui n'ont aucun équivalent : un registre qui n'acquitte pas, une
file de commandes pleine, un périphérique inconnu, une unité absente. Cinq
valeurs manquent, et l'ajout est purement additif.

**Le contrat `IommuBackend` actuel ne peut pas porter l'objectif.** Il expose`Map(PhysicalAddress, size)` et rend une `DeviceAddress` choisie par lebackend. Trois choses lui manquent, et aucune n'est cosmétique : il ne dit pas
*pour quel périphérique
* la traduction vaut — donc il ne sait pas isoler ; ilne porte aucun droit — donc tout mappage est implicitement en lecture etécriture ; et il prend **une** plage physique — donc il ne sait pas présenter
une plage contiguë au-dessus de pages dispersées, qui est précisément la raison
d'être d'une IOMMU pour un pilote.

##### Ce que la machine d'essai sait réellement émuler

Un audit qui se contenterait de citer des spécifications laisserait la
vérification pour plus tard, c'est-à-dire trop tard. QEMU 8.2.2 a donc été
interrogé directement, et sa mémoire invitée relue après amorçage.

| Architecture | Unité | Verdict |
| --- | --- | --- |
| x86_64 | Intel VT-d (`-machine q35 -device intel-iommu`) | **émulée** |
| x86_64 | AMD-Vi (`-machine q35 -device amd-iommu`) | **émulée** |
| aarch64 | ARM SMMUv3 (`-machine virt,iommu=smmuv3`) | **émulée** |
| riscv64 | RISC-V IOMMU | **absente de QEMU 8.2** |

Les valeurs relevées ne sont pas déduites : elles proviennent d'un vidage de la
mémoire de l'invité, décodé table par table.

- **DMAR** — une unité DRHD, registres à `0xFED90000`, segment PCI 0, largeur
  d'adresse hôte **39 bits**, `INCLUDE_PCI_ALL` à zéro et sept portées de
  périphériques explicites. Les 39 bits comptent : ils imposent trois niveaux de
  traduction, et non quatre.
- **IVRS** — un IVHD de type `0x10`, registres à `0xFED80000`, adresses
  physiques sur 40 bits, l'unité elle-même à l'adresse PCI `00:03.0`.
- **MCFG** — fenêtre ECAM à `0xB0000000`, bus 0 à 255.
- **SMMUv3** — nœud `smmuv3@9050000` de 128 Kio, quatre interruptions SPI
  (`eventq`, `priq`, `cmdq-sync`, `gerror`), et sur le pont PCIe un
  `iommu-map` qui associe l'identité des RID 0 à 0xFFFF aux StreamID.

Deux enseignements en découlent, tous deux structurants.

Le premier est que **VT-d exige la machine `q35`**, alors que le dépôt démarre
aujourd'hui sur la machine `pc` par défaut. Le risque était réel : q35 change le
jeu de contrôleurs, la disposition ACPI et le pont hôte. Il a été levé avant
toute décision, en démarrant l'image existante sur q35 — le noyau y amorce et
passe ses 227 tests, sans la moindre modification.

Le second est que **le backend RISC-V ne pourra pas être exercé ici**. Ni
`riscv-iommu-pci` ni `riscv-iommu-sys` n'existent avant QEMU 9.1, et la machine
`virt` n'offre aucune option d'IOMMU. Le code sera écrit d'après la
spécification et compilé sur les trois architectures, mais il ne sera pas prouvé
par l'exécution. Il figurera comme tel dans les limites : *non vérifié*, et non
*supporté*.##### Effacement de type : pourquoi une table d'opérations, et pas un `variant`

Le dépôt a jusqu'ici toujours choisi le Concept plutôt que la fonction
virtuelle, et pour une bonne raison : `HardwarePaging` est résolu à la
compilation parce qu'un noyau ne tourne que sur une architecture à la fois.

**Cette raison ne vaut plus ici.** Un même binaire x86_64 démarre indifféremmentsur une machine Intel et sur une machine AMD ; le choix entre VT-d et AMD-Vi nese fait pas à la compilation mais à l'amorçage, en lisant les tables. Il faut
donc une indirection. Trois formes étaient en concurrence.

`std::variant` est écarté d'abord parce qu'il n'existe pas — les en-têtes
autonomes du dépôt n'en fournissent aucun — ensuite parce qu'il dimensionnerait
l'objet sur le plus gros des backends, et enfin parce que le noyau **n'exécute
aucun constructeur statique** : un `variant` de portée fichier ne serait jamais
construit.

L'interface virtuelle bute sur ce même écueil, et plus durement. Un objet global
de classe dérivée n'a son pointeur de table virtuelle installé que par son
constructeur ; sans `.init_array`, il resterait indéterminé. Le contourner
demanderait un `placement new` dans un tampon brut, ce que le dépôt sait faire,
mais on aurait alors reconstruit une table d'opérations en la déguisant.

Reste la **table d'opérations explicite**, retenue pour trois propriétés que les
deux autres n'ont pas :

1. elle est `constexpr`, donc placée en `.rodata` par l'éditeur de liens, sans
   aucune initialisation à l'exécution — ce qui règle le problème des
   constructeurs statiques au lieu de le contourner ;
2. étant en mémoire morte, elle ne peut pas être détournée par une écriture
   errante. Pour un sous-système dont la raison d'être est de contenir les accès
   directs à la mémoire, ce n'est pas un détail d'implémentation ;
3. le coût d'un appel indirect est sans commune mesure avec celui d'un mappage,
   qui comporte au minimum une écriture MMIO et l'attente d'un acquittement
   matériel.

Le contrat `IommuBackend` est conservé comme **Concept**, et la table est
fabriquée mécaniquement à partir de lui. Les erreurs de signature restent donc
prises à la compilation, et le dispatch reste au choix du matériel : les deux
mécanismes travaillent ensemble plutôt que l'un contre l'autre.

##### Les risques, nommés avant d'y entrer

| Risque | Pourquoi il compte | Ce qui le contient |
| --- | --- | --- |
| Le passage à `q35` casse l'amorçage x86 | Toute la chaîne de test en dépend | Déjà vérifié : 227 tests verts sur q35 avant toute modification |
| Les tables VT-d ressemblent à celles du processeur sans l'être | Bit 0 y vaut *Read*, pas *Present
* ; il n'y a ni bit *User
* ni bit *NX
* | Format distinct, jamais de réemploi des entrées du processeur |
| Une invalidation considérée comme faite trop tôt | Le périphérique continue de lire l'ancienne traduction, sans le moindre signal | Attente explicite de l'acquittement, et délai de garde borné |
| Dépendance circulaire allocation → DMA → IOMMU → allocation | Blocage à l'amorçage, difficile à diagnostiquer | Les tables de traduction viennent du gestionnaire physique, jamais du tas ni de l'allocateur DMA |
| Une fenêtre de DMA non protégé au démarrage | C'est la faille classique des IOMMU | Circonstance atténuante réelle : aucun pilote capable de DMA n'existe encore. À documenter, pas à masquer |
| Le backend RISC-V invérifiable | Du code non exécuté est du code faux jusqu'à preuve du contraire | Annoncé comme non vérifié ; jamais compté comme supporté |
| `MAX_ORDER` limite les allocations contiguës à 4 Mio | Un grand tampon échoue aujourd'hui | C'est justement ce que l'IOMMU lève, en dispersant les pages — sans toucher à cette limite |

##### L'ordre des opérations, et pourquoi celui-là

L'amorçage impose ses contraintes, et elles se lisent directement dans `kmain` :
les tables ACPI ne sont lisibles que très tôt, la projection des registres exige
que l'espace d'adressage du noyau existe, et l'énumération PCI par ECAM exige la
même chose. D'où la séquence retenue :

```text
EarlyInit          relève DMAR / IVRS / MCFG dans des descripteurs statiques
   |
Mémoire physique   fournit les trames des tables de traduction
   |
Espace noyau       rend MapDevice utilisable
   |
Tas                (déjà en place)
   |
PCI                énumère segments, ponts et fonctions
   |
IOMMU              projette, lit les capacités, construit, active
   |
Domaine par défaut aucun accès accordé tant qu'aucun pilote n'en demande
   |
DMA                DmaBuffer sait alors disperser ses pages
```

Une phase de test `Iommu` existe déjà dans le cadre de tests, insérée entre
`Dma` et `Smp` ; elle attend seulement d'être exécutée par `kmain`.

#### 3.3.23. L'IOMMU — phase 2 : l'abstraction générique

L'audit a conclu que le contrat du jalon 5 ne pouvait pas porter l'objectif. Il
exposait `Map(PhysicalAddress, taille)` et rendait une `DeviceAddress` choisie
par le backend. Trois choses lui manquaient, et aucune n'était cosmétique : il
ne disait pas **pour quel périphérique** la traduction valait, il ne portait
**aucun droit**, et il prenait **une seule** plage physique. Soit, trèsexactement, aucun des trois objectifs du jalon.
Cette phase le remplace. Elle ne contient encore aucun registre matériel :
c'est la charpente sur laquelle les quatre backends viendront se poser.

##### Le vocabulaire, et ce qu'il empêche d'écrire

`memory/dma/iommu_types.hpp` ne connaît aucun matériel. Il ne porte que ce dont
les quatre backends ont besoin pour se parler — et chaque type y est choisi pour
rendre une erreur **impossible à écrire** plutôt que détectable après coup.

`DmaPermissions` n'a que deux bits, et pas d'exécution. Aucune des quatre unités
ne sait exprimer un droit d'exécution pour un périphérique, et un contrôleur DMA
n'exécute rien ; ajouter la valeur « pour la symétrie » obligerait chaque backend
à la refuser, ce qui est pire que ne pas l'avoir. Sa valeur par défaut est
`None` : une structure de droits construite sans y penser n'accorde rien.

`DmaDirection` quitte l'allocateur DMA pour ce fichier. Ce déplacement n'est pas
un rangement : le sens du transfert ne détermine pas seulement l'entretien de
cache, il détermine aussi **les droits minimaux**. `PermissionsFor` les en
déduit, et c'est le principe du moindre privilège rendu mécanique — un tampon
que le périphérique se contente de lire ne peut plus lui être accordé en
écriture par distraction, puisque personne n'écrit les droits à la main.

`DeviceStream` est le nombre que le matériel lit sur le bus. Les quatre
architectures l'appellent différemment — *source id
* chez Intel, *device id*
chez AMD et sur RISC-V, *StreamID
* chez ARM — mais toutes désignent la même
chose : un index dans une table. Le segment PCI est porté à part, parce qu'il ne
fait partie d'aucun de ces nombres et qu'une machine à plusieurs domaines PCI
héberge deux périphériques de même BDF sous deux unités différentes.

`ScatterList` est une vue **non possédante** sur une liste de morceaux
physiques. Non possédante délibérément : une IOMMU qui la copierait devrait
l'allouer, et une allocation sur le chemin d'allocation DMA est exactement le
cycle que la section 29 du cahier des charges demande d'éviter.

##### La table d'opérations, et l'`.rodata`

Le reste du noyau résout ses backends à la compilation. `HardwarePaging` est un
Concept parce qu'une image ne tourne que sur une architecture. **Cette raison ne
vaut pas pour l'IOMMU** : un même binaire x86_64 démarre sur une machine Intel
comme sur une machine AMD, et le choix se fait à l'amorçage, en lisant les
tables du firmware.

La table `IommuOps` est un agrégat de pointeurs de fonctions. Déclarée
`constexpr`, elle est posée en `.rodata` par l'éditeur de liens et n'exige
aucune initialisation à l'exécution — ce qui règle le problème des constructeurs
statiques au lieu de le contourner, là où une classe à fonctions virtuelles
aurait laissé son pointeur de table indéterminé. Et parce qu'elle est en mémoire
morte, une écriture errante ne peut pas la détourner. Pour un sous-système dont
la raison d'être est de contenir les accès directs à la mémoire, ce n'est pas un
détail d'implémentation.

Le Concept `IommuBackend` n'est pas abandonné pour autant : il vérifie les
signatures à la compilation, et `MakeOps<T>()` fabrique la table à partir de
lui. Un backend qui oublierait une opération ne compile pas, et aucune case ne
peut rester nulle par distraction. Les deux mécanismes se complètent au lieu de
s'exclure.

##### Trois niveaux, parce que le matériel en impose trois

```text
Périphérique  ->  Groupe  ->  Domaine  ->  Tables  ->  Mémoire physique
```

Le **domaine** est l'unité d'isolation : un jeu de tables, et rien d'autre n'y
est visible. Le **groupe** existe parce que le matériel ne permet pas toujours
d'isoler deux périphériques l'un de l'autre — deux fonctions derrière un pont
qui ne sait pas étiqueter les requêtes émettent des accès indiscernables, et les
séparer en deux domaines donnerait l'illusion d'une isolation qui n'existe pas.

Un domaine naît **vide**. Aucune adresse n'y est traduite tant qu'un pilote n'a
rien demandé, et une adresse non traduite est refusée par le matériel. C'est
l'inverse exact de la situation sans IOMMU, où tout est permis, et c'est ce que
le cahier des charges appelle *deny by default*.

Le domaine zéro est celui où tombe tout périphérique qu'aucun pilote n'a
réclamé. Il reste vide, et le gestionnaire **refuse de le détruire** : le
détruire laisserait ces périphériques sans domaine, c'est-à-dire sans isolation.

##### L'allocateur d'adresses de périphérique

C'est la pièce qui rend possible le DMA sur mémoire fragmentée. Le pilote
demande une plage *contiguë*, l'allocateur la lui donne dans l'espace du
périphérique, et les tables la font correspondre à des trames dispersées
n'importe où.

Premier ajustement sur une liste bornée de fragments libres, gardée triée, avec
fusion des voisins à la libération. Trois décisions méritent d'être dites :

- **La première page n'est jamais distribuée.** Une adresse de périphérique
  nulle doit rester reconnaissable comme invalide, exactement comme un pointeur
  nul ; si elle était servie, « pas encore alloué » et « alloué tout en bas »
  deviendraient indiscernables.
- **Le calcul se fait sur les bornes**, jamais sur `début + taille`. Une demande
  démesurée déborderait l'entier et paraîtrait tenir dans le fragment.
- **La fenêtre par défaut commence à quatre gigaoctets.** Beaucoup de
  plateformes projettent sous cette limite des fenêtres réservées — MSI, mémoire
  du firmware — et une adresse de périphérique qui y tomberait serait
  interceptée avant d'atteindre l'IOMMU.

Quand la liste de fragments est pleine, la plage rendue est perdue plutôt
qu'écrasée sur une autre : distribuer deux fois la même adresse casserait
l'isolation, alors que perdre quelques pages d'un espace qui se compte en
téraoctets ne casse rien, et la prochaine allocation échouera franchement par
`NoSpace`.

##### Ce que la couche générique refuse avant même d'appeler le matériel

Cinq vérifications, et chacune ferme une porte précise :

| Refus | Ce qu'accepter aurait produit |
| --- | --- |
| Taille nulle | Une entrée de table consommée pour rien |
| Adresse de périphérique non alignée | Le reste de la page rendu visible, sans que personne l'ait accordé |
| Longueur non multiple d'une page | Idem, à l'autre bout de la plage |
| Adresse physique non alignée | Une traduction décalée, donc une corruption silencieuse |
| Droits vides | Un mappage qui n'ouvre rien : toujours une erreur d'appel, jamais une intention |

Le mappage dispersé, lui, porte une garantie supplémentaire : en cas d'échec à
mi-parcours, **ce qui a déjà été posé est retiré**. Un mappage partiel laisserait
le périphérique atteindre le début d'un tampon dont l'appelant croit, lui, qu'il
n'existe pas.

Et l'invalidation suit immédiatement le démappage, sans jamais être différée.
Entre le retrait d'une traduction et son invalidation, le matériel continue de
servir l'ancienne depuis son cache : c'est exactement la fenêtre par laquelle un
périphérique écrirait dans une trame déjà redistribuée à quelqu'un d'autre.

##### Règles de verrouillage

Chaque domaine porte son propre `IrqSpinlock`, pris par toute opération qui
touche ses tables ou son allocateur d'adresses. Le grain est le domaine et non
l'unité : deux domaines se mappent en parallèle sans se gêner, ce qui est le cas
fréquent. Les structures partagées par toute une unité — table racine, Device
Table, file de commandes — seront protégées par le backend, sous son propre
verrou.

Un verrou de domaine n'est **jamais** pris en tenant un verrou de backend :
l'ordre est toujours domaine puis backend, ce qui exclut l'interblocage.

##### `NoIommu` ne prétend pas isoler

Le repli mérite d'être décrit pour ce qu'il est. Il **n'isole rien** : `Map` ne
pose aucune traduction puisqu'il n'y a pas de table, et un périphérique atteint
toute la mémoire qu'on ait appelé `Map` ou non. C'est la situation d'une machine
sans IOMMU, pas une approximation de sécurité.

Il refuse en revanche tout ce qui n'est pas l'identité. Lui demander de traduire
`0xDEAD0000` vers une trame rend une erreur, et non un succès sans effet : un
pilote qui croirait avoir obtenu une traduction ferait écrire son contrôleur
ailleurs.

##### L'ordre dans `kmain`

L'IOMMU s'initialise **avant** l'allocateur DMA, et non après. C'est lui qui
demandera des adresses de périphérique, et il ne peut pas les demander à une
unité qui n'existe pas encore. L'ordre inverse ouvrirait en outre une fenêtre —
courte, mais réelle — pendant laquelle des tampons seraient distribués sans
traduction.

##### Une honnêteté sur l'allocateur DMA

`DmaAllocator::Allocate` ne sait pas encore servir une IOMMU active, et le dit :
avec une unité présente, il rend `NotSupported`. La raison est qu'il lui manque
une information qu'il n'a pas — **l'identité du périphérique demandeur**, sans
laquelle on ne peut choisir ni domaine ni adresse. Elle viendra avec
l'énumération PCI.

Rendre l'adresse physique déguisée en adresse de périphérique aurait été le
raccourci facile ; une IOMMU active refuserait de toute façon de la traduire, et
la panne se manifesterait dans le pilote plutôt qu'ici. L'échec franc est
préférable. Le chemin sans IOMMU, lui, est inchangé et reste couvert par les
tests du jalon 5.

##### Tests

Dix-neuf tests en phase `Iommu`, tous **indépendants du matériel** : ils passent
à l'identique sur les trois architectures, et le jour où un backend s'interpose,
un échec ici désignera la couche générique et non le pilote.

| Ce qui est vérifié | Pourquoi cela compte |
| --- | --- |
| Composition des droits, et `Covers` | La question n'est pas symétrique ; l'écrire à l'envers donnerait une IOMMU qui laisse tout passer |
| Droits déduits du sens | Vérifie que le moindre privilège est mécanique et non déclaratif |
| Encodage du BDF | Une erreur d'un bit route les accès d'un périphérique vers les tables d'un autre |
| Allocation, alignement, épuisement, débordement | Deux allocations vivantes ne doivent jamais se recouvrir |
| Fusion dans le désordre | Un allocateur qui ne refusionne pas se fragmente jusqu'à refuser ce qu'il pourrait servir |
| L'adresse nulle n'est jamais servie | Sans quoi « non alloué » et « alloué tout en bas » se confondent |
| Domaine de repli vide et indestructible | C'est la fermeture par défaut ; elle n'a de valeur que si rien n'y est mappé |
| Un périphérique n'a qu'un domaine | Le matériel ne garde qu'une association ; réussir en silence simulerait une isolation absente |
| Destruction refusée si habité | Détacher à la place du pilote masquerait son oubli |
| Demandes mal formées | Cinq portes fermées avant même d'atteindre le matériel |
| Les fautes se comptent sans paniquer | Paniquer offrirait à n'importe quelle carte fautive le moyen d'arrêter la machine |

Résultat : **246/246** sur x86_64, **228/228** sur AArch64 et RISC-V, dont 19 en
phase `Iommu` sur chacune.

##### Ce qui reste à faire, et ce qui a été reporté

La généralisation de `PageTableWalker` à un type d'adresse et d'attributs
paramétrés était prévue dans cette phase. Elle est **reportée à la phase 4**.
L'audit a établi que le raccord est faisable — trois points de couplage
seulement, tous contournables par des valeurs par défaut qui ne changeraient
aucun fichier existant. Mais la forme exacte du raccord ne se saura qu'avec son
premier consommateur réel : Intel VT-d compte trois niveaux de traduction sur la
machine d'essai, et sa racine passe par une table de contexte qui n'a pas
d'équivalent côté processeur. Modifier spéculativement le fichier le plus
partagé du sous-système mémoire, pour un raccord dont on ignore encore la forme,
serait un risque pris sans contrepartie.

#### 3.3.24. L'IOMMU — phase 3 : le bus PCI

L'audit avait conclu que le bus PCI n'était pas une dépendance annexe du jalon
mais son préalable : une IOMMU ne traduit pas « la mémoire », elle traduit les
accès **d'un périphérique désigné**, et sans énumérateur il n'y a rien à
isoler. Cette phase le construit.

Elle s'inspire du noyau Linux 7.2.7 — de ses algorithmes, non de son code : le
protocole d'accès à l'espace de configuration et celui de dimensionnement des
fenêtres sont dictés par le matériel, et il n'existe pas deux façons de les
écrire. Ce qui a été repris de Linux, ce sont les **précautions** : celles
qu'on n'imagine qu'après s'être fait mordre.

##### Sonder plutôt qu'énumérer

Le bus ne se déclare pas. On demande son identifiant constructeur à chaque
emplacement possible, et l'absence de réponse — le pont hôte rend alors
`0xFFFF`, faute de quelqu'un pour tirer les lignes de données vers le bas —
signifie qu'il n'y a personne. Un énumérateur qui ne teste pas cette valeur
retient trente-deux fois huit fonctions imaginaires par bus.

Une optimisation vaut d'être dite parce qu'elle est aussi une règle du
matériel : si la **fonction zéro** d'un emplacement ne répond pas, les sept
autres ne peuvent pas exister. Le parcours s'arrête donc là, ce qui divise par
huit le temps d'énumération d'un bus creux — et ils le sont presque tous.

##### Deux mécanismes, et pourquoi il faut les deux

| Mécanisme | Où | Portée |
| --- | --- | --- |
| Ports 0xCF8 / 0xCFC | x86_64 seulement | 256 octets |
| ECAM projeté en mémoire | partout | 4096 octets |

Les 256 premiers octets suffisent à tout le PCI historique. Les suivants portent
les capacités étendues du PCIe — dont ATS et PASID, que l'IOMMU voudra lire.

Les deux sont nécessaires, et la machine QEMU par défaut le prouve : son pont
hôte i440FX ne déclare **aucune** table MCFG. Sans le recours aux ports, le
noyau n'y verrait aucun périphérique alors qu'elle en expose six. À l'inverse,
ni ARM ni RISC-V n'ont d'espace d'E/S séparé : l'ECAM y est le seul chemin.

Le choix se fait à l'exécution, comme pour l'IOMMU — mais ici par un simple
commutateur, et non par une table d'opérations. Il n'y a que deux cas, ils
tiennent en quelques lignes chacun, et le chemin n'est parcouru qu'à
l'énumération : la table n'apporterait qu'une indirection.

##### Deux pièges d'accès, tous deux silencieux

**Le couple de ports est un état global.** Écrire l'adresse en 0xCF8 puis lirela donnée en 0xCFC n'est pas atomique : un second cœur, ou une interruption surle même cœur, qui s'intercalerait ferait lire le registre de quelqu'un d'autre.
D'où un `IrqSpinlock` — et non un `Spinlock` : un gestionnaire d'interruption
qui toucherait au PCI s'interbloquerait avec lui-même. L'ECAM n'en a pas besoin,
chaque registre y ayant sa propre adresse.

**Un accès doit être aligné sur sa propre largeur.** Lire un mot de 32 bits à undécalage impair ne rend pas des octets décalés : le pont hôte ignore les bitsbas de l'adresse, et la valeur rendue est celle du registre aligné qui précède.
L'erreur est donc parfaitement silencieuse, et c'est pourquoi elle est refusée.

Une lecture refusée rend `NONE`, jamais `0xFFFF`. Les deux se confondraient —
`0xFFFF` est aussi ce que répond un emplacement vide — et l'appelant ne saurait
pas s'il a posé une mauvaise question ou reçu une réponse honnête.

##### Dimensionner une fenêtre est une opération destructive

La taille d'un BAR ne se lit nulle part : elle se **déduit**. On écrit des uns
partout dans le registre ; le périphérique remet à zéro les bits qu'il ne décode
pas ; le plus bas bit resté à un donne la granularité, donc la taille.

```text
écrire 0xFFFFFFFF  ->  relire  ->  masquer  ->  taille = bit le plus bas
```

Le détail qui compte : **le décodage doit être coupé pendant l'opération**.
Entre l'écriture des uns et la restauration, le périphérique décode une fenêtre
qui n'est pas la sienne — et recouvre ce qui s'y trouve, mémoire d'un autre
périphérique ou RAM. C'est la précaution que la spécification impose, que Linux
prend dans `pci_read_bases`, et qu'on omet volontiers parce que son absence ne
se voit presque jamais.

Un test la vérifie a posteriori, de la seule façon possible : relire chaque BAR
après l'énumération et le comparer à ce qui a été enregistré. Si la restauration
avait échoué, le registre porterait encore les uns.

##### Descendre les ponts sans y tourner en rond

Un pont déclare la tranche de bus qui se trouve derrière lui, et le parcours est
récursif. Deux garde-fous l'encadrent, et ils ne sont pas redondants : la
**profondeur** borne la récursion, la **marque de visite** empêche qu'unfirmware déclarant un cycle de numéros de bus ne fasse tourner l'amorçageindéfiniment — sans erreur, sans message, simplement une machine qui ne démarre
plus.

Un détail d'implémentation mérite mention : le pointeur rendu par le sondage est
recopié immédiatement avant toute descente. Un sondage ultérieur fait grandir le
tableau, et rien ne garantit que l'ancien pointeur reste valide.

##### Ce que le firmware seul peut dire

L'adresse de la fenêtre ECAM ne se devine pas. Elle se lit dans la table `MCFG`
sur x86_64, et dans le nœud `pci-host-ecam-generic` du Device Tree ailleurs.

Ces informations ne sont lisibles que très tôt, pendant `EarlyInit`, à un moment
où ni l'espace d'adressage du noyau ni le tas n'existent. Elles sont donc
relevées dans un tableau statique — exactement comme les IO-APIC et le HPET — et
la projection n'a lieu que plus tard. `hal/pci.hpp` porte ce registre, partagé
par les trois architectures parce que seule la *source
* diffère.

Le registre refuse deux déclarations pour un même segment : un firmware peut
lister son pont dans plusieurs tables, et deux fenêtres pour le même bus feraient
énumérer chaque périphérique en double. Il tronque aussi la tranche de bus à ce
que la fenêtre peut contenir — un mébioctet par bus — car un firmware qui
annoncerait 256 bus dans 16 Mio ferait lire, pour les bus hauts, de la mémoire
qui ne lui appartient pas.

##### Deux défauts préexistants, révélés par cette phase

**Sur AArch64, `TCR_EL1.IPS` était câblé à 36 bits.** Ce champ borne la *sortie*de la traduction : une entrée de table désignant une adresse physique au-delàproduit une « faute de taille d'adresse », et non une faute de page ordinaire.
Le piège est qu'il ne se manifeste qu'au premier accès à une adresse haute — une
machine dont toute la RAM tient sous 64 Gio fonctionne parfaitement jusqu'à ce
qu'on projette un registre plus haut. La fenêtre ECAM de la machine `virt` est à
**256 Gio** : la première lecture a fait paniquer le noyau.Le champ est maintenant déduit de `ID_AA64MMFR0_EL1.PARange`, qui emploie le
même encodage, et plafonné à 48 bits : au-delà, le format des entrées change et
annoncer une capacité qu'on ne sait pas encoder produirait des traductions
silencieusement fausses. Le fichier `arch/aarch64/memory.hpp` annonçait déjà 48
bits d'adresse physique ; la MMU en était configurée pour 36. Les deux
concordent désormais.

**Le lanceur de tests débordait sa capacité en silence.** Il trie dans untableau de 256 entrées et se contentait d'avertir au-delà. Les douze tests PCIont fait franchir la limite : deux tests ont cessé de tourner, `make test`
continuait de réussir, et seule une ligne jaune au milieu du journal le disait.
La capacité est passée à 512, mais surtout elle est **exposée** et vérifiée par
un test du cadre lui-même : le débordement est désormais une panne franche.

##### Ce que la découverte trouve

Le test de découverte matérielle affiche ce qu'il a lu, sans le juger. Sur les
trois plateformes :

| Machine | Accès | Trouvé |
| --- | --- | --- |
| QEMU `pc` (i440FX) | ports | 6 fonctions : pont hôte, pont ISA, IDE, ACPI, VGA, e1000 |
| QEMU `q35` | ECAM | 6 fonctions : pont hôte, VGA, e1000e, LPC, SATA, SMBus |
| ARM `virt` | ECAM | 2 fonctions : pont hôte, virtio-net |
| RISC-V `virt` | ECAM | 1 fonction : pont hôte |

Le relevé sur `q35` se recoupe exactement avec les portées de périphériques
déclarées par la table `DMAR` décodée pendant l'audit — `00:00.0`, `00:01.0`,
`00:02.0`, `00:1f.0`, `00:1f.2`, `00:1f.3`. Deux chemins indépendants, la même
liste : c'est la meilleure vérification disponible à ce stade.

##### Une limite, et elle est réelle

Sur la machine `virt` d'ARM, les BAR du contrôleur virtio sont dimensionnés
correctement — 32 octets de ports, 4 Kio, 16 Kio préchargeables — mais leur
**base est nulle**. Aucun firmware n'a placé ces fenêtres : le noyau est chargédirectement, sans EDK2, et rien n'a attribué d'adresses.
Le noyau ne les attribue pas non plus. Un allocateur de ressources PCI — qui
choisirait les adresses, les programmerait et tiendrait compte des fenêtres de
translation des ponts — est un morceau à part entière, et aucun pilote n'en a
encore besoin. La limite est donc laissée telle quelle et inscrite dans la TODO,
plutôt que masquée par une attribution approximative.

##### Pas d'allocation, et le bit maître de bus n'est pas donné

Les fonctions trouvées vont dans un tableau statique. L'énumération a lieu avant
l'IOMMU, qui est elle-même un sous-système mémoire : faire dépendre la
découverte du tas créerait exactement le genre de cycle que la section 29 du
cahier des charges demande d'éviter. Un compteur distinct retient ce qui a été
**vu**, et un écart avec ce qui a été **retenu** signale un tableau trop petit —ce qu'il vaut mieux savoir que de croire la machine plus petite qu'elle n'est.
Enfin, l'énumération ne pose jamais le bit maître de bus. Aucun contrôleur ne
transfère quoi que ce soit sans lui, et le poser sur tout ce qu'on découvre
reviendrait à autoriser le DMA à des périphériques dont aucun pilote ne
s'occupe — c'est-à-dire précisément ce que l'IOMMU cherche à empêcher.
`EnableBusMaster` existe, séparément, et c'est au pilote de le demander.

#### 3.3.25. L'IOMMU — phase 4 : Intel VT-d et AMD-Vi

Deux constructeurs, un seul binaire, et deux façons radicalement différentes de
faire la même chose. C'est la phase où l'abstraction de la phase 2 est mise à
l'épreuve : si la table d'opérations était mal découpée, elle se serait vue ici.

Comme pour le bus PCI, l'inspiration vient de Linux 7.2.7 — de ses algorithmes
et de ses précautions, non de son code. Les registres, les bits et les formats
d'entrée sont ceux des spécifications ; ce que Linux apporte, ce sont les
séquences : dans quel ordre écrire, et quoi attendre avant de considérer une
opération faite.

##### Ce que le matériel interpose

```text
Intel VT-d                          AMD-Vi
----------                          ------
BDF                                 BDF
 |                                   |
 v                                   v
Table racine   (par bus)            Device Table  (65536 entrees, 2 Mio)
 |                                   |
 v                                   |
Table de contexte (par fonction)     |
 |                                   |
 v                                   v
Tables de second niveau (3 ou 4)    Tables hotes (4 niveaux)
 |                                   |
 v                                   v
Memoire physique                    Memoire physique
```

##### Le piège des tables qui se ressemblent

Les tables de second niveau de VT-d ont la même géométrie que celles du
processeur : index de neuf bits, tables de 512 entrées de huit octets. C'est
exactement ce qui rend la confusion tentante — et coûteuse.

| Bit | Processeur | VT-d second niveau | AMD-Vi hôte |
| --- | --- | --- | --- |
| 0 | Present | **Read** | Present |
| 1 | Writable | **Write** | ignoré |
| 2 | User | réservé | ignoré |
| 11:9 | — | — | **numéro du niveau désigné** |
| 61 | — | — | **Read** |
| 62 | — | — | **Write** |
| 63 | No-Execute | réservé | ignoré |

VT-d **n'a pas de bit de présence** : une entrée vaut par les droits qu'elle
accorde, et nulle elle n'en accorde aucun — c'est ainsi qu'elle est absente.
Réutiliser le format du processeur poserait *Present
* là où le matériel lit
*Read*, et *Writable
* là où il lit *Write
* : cela marcherait par accident pourune page en lecture-écriture, et **accorderait l'écriture à toute page censéeêtre en lecture seule**. Un test le vérifie explicitement.

AMD, lui, a bien un bit de présence, mais place ses droits en bits 61 et 62, et
surtout inscrit dans chaque entrée **le numéro du niveau qu'elle désigne**. Une
entrée qui le porterait faux ferait descendre le matériel d'un cran de trop, et
la traduction tomberait sur de la mémoire quelconque.

##### Le parcoureur généralisé, enfin

La phase 2 avait reporté la généralisation de `PageTableWalker`, faute de
consommateur réel pour en dessiner le raccord. Le voici, et il a tranché quatre
points qu'on n'aurait pas devinés :

1. **le type d'adresse** — `DeviceAddress`, et non `VirtualAddress` ;
2. **le type d'attributs** — `DmaPermissions`, qui n'a ni exécution, ni
   privilège, ni portée globale ;
3. **la validité d'une adresse** — le contrôle de forme canonique n'a de sens
   que pour le processeur ; il rejetterait toutes les adresses hautes, qui sont
   pourtant les seules que l'allocateur distribue ;
4. **le niveau d'une table intermédiaire** — qu'AMD inscrit dans l'entrée.

Les quatre sont des points d'extension à valeur par défaut : **aucun des trois
backends d'architecture n'a changé d'une ligne**. Le report était donc le bon
choix — deviner ces quatre points en phase 2 aurait demandé de connaître AMD-Vi.

En contrepartie, chaque backend se réduit à un descripteur de format d'une
centaine de lignes, et hérite gratuitement de la descente, de la création des
tables intermédiaires et du parcours de plages — tous déjà couverts par les
tests de pagination du jalon 3.

##### Le nombre de niveaux ne peut pas être fixé à la compilation

VT-d annonce un AGAW dont découle le nombre de niveaux. La machine d'essai
annonce 39 bits, soit **trois** niveaux, là où une machine réelle en annonce le
plus souvent 48, soit quatre. Le format est donc un patron paramétré par son
nombre de niveaux, le backend instancie les deux, et choisit à l'amorçage.

Le choix retenu est le **plus petit** AGAW annoncé qui couvre la largeur que
l'unité sait adresser. Prendre le plus grand gaspillerait un niveau de table à
chaque traduction ; prendre un AGAW non annoncé ferait rapporter chaque entrée
comme malformée.

##### Invalider, et attendre vraiment

C'est le point où une IOMMU se trompe silencieusement. Entre le retrait d'une
traduction et son invalidation, le matériel continue de servir l'ancienne depuis
son cache : c'est la fenêtre par laquelle un périphérique écrit dans une trame
déjà redistribuée à quelqu'un d'autre.

Les deux constructeurs l'expriment différemment, et c'est la différence la plus
structurante entre les deux backends :

| | Intel VT-d | AMD-Vi |
| --- | --- | --- |
| Publication | écriture d'un registre | commande dans un anneau de 512 entrées |
| Achèvement | **le matériel efface le bit qu'on a posé** | **le matériel écrit une valeur convenue en mémoire** |
| Attente | relecture du registre | relecture d'un sémaphore en RAM |

Dans les deux cas, l'attente est bornée : une unité qui ne répond pas en une
milliseconde est en panne, pas lente, et l'échec remonte comme `Timeout` plutôt
que de figer l'amorçage sans le moindre message.

Une conséquence de conception mérite d'être dite. Le parcoureur appelle
`InvalidatePage` une fois par entrée modifiée ; sur ces deux matériels, une
invalidation coûte une écriture **et un acquittement**. La faire par page
rendrait un démappage de quelques mébioctets interminable. Les deux formats la
laissent donc vide, et c'est le domaine qui invalide la plage entière une seule
fois, juste après — voir `IommuDomain::UnmapLocked`.

##### Fermeture par défaut, obtenue sans rien écrire

Chez Intel, une table racine nulle ne désigne aucune table de contexte : aucun
périphérique ne traduit, donc aucun n'accède. Chez AMD, une entrée de Device
Table dont le bit de validité est à zéro fait refuser le périphérique. Dans les
deux cas, **l'état initial est le refus**, et il s'obtient en mettant la table à
zéro.

Un périphérique qu'aucune unité ne couvre est refusé au rattachement, et ce
n'est pas un défaut : prétendre l'avoir isolé alors que le matériel ne filtre
rien serait exactement le mensonge que la fermeture par défaut interdit. Les
deux constructeurs ne délimitent d'ailleurs pas leurs unités de la même façon —
Intel déclare des portées de périphériques, AMD donne à chaque unité un segment
entier — et le test négatif porte donc sur un **segment** que le firmware n'a
jamais déclaré, seul critère valable pour les deux.

##### `DmaBuffer` traduit pour de bon

Avec une unité active, `Dma().Allocate()` ne rend plus l'adresse physique
déguisée : il réserve une adresse dans un domaine, y pose la traduction, et rend
une adresse de périphérique qui n'a **aucun rapport** avec celle du bus mémoire.
Un test le constate directement :

```text
Device()   = 0x0000000100000000
Physical() = 0x0000000007f34000
```

C'est la justification rétrospective du type `DeviceAddress`, introduit au
jalon 5 alors qu'aucune machine n'avait d'IOMMU : un pilote qui aurait confondu
les deux écrirait aujourd'hui ailleurs.

Les droits ne sont pas choisis par l'appelant mais **déduits du sens du
transfert** : un tampon que le périphérique se contente de lire ne lui est pas
accessible en écriture.

Enfin, les tampons du noyau atterrissent dans un domaine **dédié**, et non dans
le domaine de repli. Celui-ci doit rester vide : c'est là qu'atterrit un
périphérique qu'aucun pilote n'a réclamé, et s'il y trouvait les tampons du
noyau, il pourrait les lire.

##### La mémoire fragmentée paraît contiguë

C'est l'objectif du cahier des charges, et il est vérifié : quatre trames
allouées séparément, posées bout à bout dans l'espace du périphérique.

```text
Physique  0x0043a000   0x0043c000   0x00440000   0x0044e000
              |            |            |            |
Peripherique  0x100000000  0x100001000  0x100002000  0x100003000
```

Le test relit chaque traduction, vérifie qu'elle rend la bonne trame, et —
surtout — que **la page suivant le quatrième morceau n'en porte aucune**.

##### Un piège de compteur

`CAP.ND` code le nombre de domaines par un exposant : la valeur six signifie
65536, qui ne tient pas sur seize bits. Tronquer donnait **zéro** — et un
gestionnaire convaincu de ne disposer d'aucun domaine, alors qu'il en avait
soixante-cinq mille. Le compteur est désormais plafonné.

##### Ce qui est prouvé, et ce qui ne peut pas l'être

Les tests vérifient que les tables de traduction ne portent rien pour une
adresse non mappée, et que ce sont bien ces tables que l'unité consulte —
puisque c'est leur adresse qui a été écrite dans son registre racine et que
l'activation a été acquittée.

Ils **ne peuvent pas** observer le matériel refuser un accès réel : le noyau n'a
aucun pilote capable d'émettre un accès direct à la mémoire. C'est une limite de
ce qui est vérifiable aujourd'hui, pas une lacune des tables, et elle disparaîtra
avec le premier pilote.

##### Résultats

Les tests VT-d et AMD-Vi s'abstiennent quand aucune unité n'est présente : ils
ne sont donc verts par défaut que parce qu'ils ne tournent pas. Les exercer
demande une machine `q35` :

```bash
qemu-system-x86_64 -machine q35 -device intel-iommu -m 128 -smp 4 \
    -cdrom build/iso/AuraOS-x86_64.iso -display none -serial stdio
# et la meme chose avec -device amd-iommu
```

| Plateforme | Unité | Résultat |
| --- | --- | --- |
| QEMU `pc` | aucune | 266/266 |
| QEMU `q35 -device intel-iommu` | Intel VT-d, 39 bits, 3 niveaux | 265/265 |
| QEMU `q35 -device amd-iommu` | AMD-Vi, 40 bits, 4 niveaux | 265/265 |
| AArch64, RISC-V | aucune | 241/241 |

Les portées relevées dans la `DMAR` recoupent exactement l'énumération PCI de la
phase 3, qui recoupait elle-même la table décodée pendant l'audit. Trois chemins
indépendants, la même liste.

##### Limites

- **Le remappage des interruptions n'est pas implémenté.** La `DMAR` de la
  machine d'essai l'annonce ; le noyau ne s'en sert pas, faute de MSI routés.
- **Les superpages sont refusées** sur les deux backends. Leur encodage diffère —
  un bit chez Intel, une suite d'entrées identiques chez AMD — et une entrée mal
  formée fait échouer la plage entière. Les refuser toutes est le choix sûr.
- **Une seule géométrie par machine.** Deux unités d'AGAW différents exigeraient
  un jeu de tables par unité ; la seconde est refusée plutôt que servie avec des
  tables qu'elle lirait de travers.
- **Les portées de profondeur supérieure à un** — un périphérique derrière
  plusieurs ponts — sont relevées mais leur BDF final n'est pas résolu : il
  faudrait pour cela lire la topologie du bus. Aucune machine émulée n'en
  produit.

<a id="ch-smp"></a>

### 3.4. Conception du sous-système SMP

Ce chapitre porte la conception du multi-cœur : ce que chaque étape doit faire,
pourquoi, et ce qui en est déjà écrit. Les cases à cocher correspondantes sont
en [§1.1.6](#todo-smp) ; on ne les trouvera pas ici, pour qu'un seul endroit fasse
autorité sur l'état d'avancement.

Cette étape constitue le socle le plus critique de l'OS. Le passage d'un système mono-cœur à un système SMP (Symmetric MultiProcessing) introduit la vraie concurrence. Une erreur ici se traduit par des Heisenbugs (bugs aléatoires invisibles au débogage) : corruptions mémoire, deadlocks, ou variables lues depuis le mauvais cœur.

L'objectif est de construire une infrastructure **SMP (Symmetric MultiProcessing) cross-architecture** permettant au noyau de :


* détecter les processeurs/cœurs disponibles ;
* démarrer les cœurs secondaires (barrières mémoire) ;
* identifier le cœur actuellement exécuté ;
* fournir une pile et des données privées à chaque cœur ;
* fournir un accès en temps constant et sans verrou aux données locales de chaque cœur (PerCpu).
* envoyer des interruptions inter-processeurs (IPI) ;
* arrêter ou mettre en veille un cœur ;
* synchroniser plusieurs cœurs ;
* exécuter un thread différent sur chaque cœur ;
* préparer le futur ordonnanceur SMP ;
* fournir les primitives nécessaires au STUB et au système de threading.Le principe fondamental est le même que pour la MMU :

> **Le kernel générique décrit ce qu'il veut faire ; le backend d'architecture décrit comment le processeur le fait.**

Le code commun ne doit donc jamais connaître directement `APIC`, `PSCI`, `SBI`, `ICR`, `MPIDR_EL1`, `mhartid`, etc.


<a id="smp-livre"></a>

#### 3.4.0. Ce qui est écrit, et ce que le démarrage a révélé

**Les quatre cœurs démarrent sur les trois architectures.** `make test` l'exigedésormais : le marqueur `[SMP] cœurs en ligne : 4/4` fait partie des quatrecontrôles de la cible, à côté du marqueur de fin d'amorçage, de l'absence de
`[FAILED]` et du compte de nœuds NUMA.

##### Les trois backends, et leur asymétrie

| | Mécanisme | Ce qu'il a fallu écrire |
| --- | --- | --- |
| RISC-V | `sbi_hart_start`, extension HSM | vingt instructions d'entrée |
| AArch64 | PSCI `CPU_ON` par `hvc` ou `smc` | autant, plus la lecture du conduit |
| x86_64 | INIT-SIPI-SIPI par le Local APIC | **un trampoline 16 bits complet** |

L'écart n'est pas anecdotique. Sur les deux premières, un firmware résident sait
allumer un cœur et le fait arriver dans un état exploitable. Sur x86_64, le cœur
démarre comme au premier instant d'un PC de 1981 : mode réel 16 bits, sans
pagination, sans GDT, **à une adresse sous le premier mégaoctet** — le vecteur
d'un SIPI étant un numéro de page sur huit bits. Le trampoline doit refaire tout
le chemin de `boot.asm`, et il doit être recopié dans une page basse puisque le
noyau, lui, est chargé bien au-dessus.

> **Le conduit PSCI ne se devine pas.** Émettre `smc` là où le firmware attend
> `hvc` ne produit pas d'erreur : l'instruction part vers un niveau d'exception
> qui n'existe pas, et la machine s'arrête. Il est lu dans la propriété `method`
> du nœud `/psci` du Device Tree, et `Prepare()` refuse de démarrer quoi que ce
> soit tant qu'il est inconnu.

##### Les cœurs démarrent un à un

Le cœur d'amorçage en réveille un, attend qu'il se déclare en ligne, puis passe
au suivant. C'est plus lent qu'un réveil en masse, et c'est le bon choix : le
cœur qui démarre doit savoir quel `CpuLocal` lui revient, et un démarrage
sérialisé rend cette désignation triviale au lieu d'exiger un protocole
d'attribution entre cœurs qui n'ont encore aucun moyen de communiquer.

Un cœur qui ne répond pas dans le délai imparti est abandonné, pas attendu : une
machine amputée d'un cœur vaut mieux qu'une machine bloquée au démarrage.

<a id="smp-défauts"></a>

#### 3.4.0.1. Trois défauts que seule l'exécution multi-cœur pouvait révéler

Aucun des trois ne se voit à la lecture. Les trois se sont manifestés à des
endroits sans rapport avec leur cause — ce qui est la signature du domaine.

**1. L'initialisation d'un cœur secondaire effaçait la table des gestionnaires.**`Interrupt::Init()` remet à zéro `g_handlers`, qui est **globale**. Appelée par
un cœur secondaire, elle effaçait les gestionnaires que le cœur d'amorçage avait
installés — dont celui des fautes de page. Le symptôme est survenu bien plus
tard, dans un test de mémoire paresseuse : une faute parfaitement légitime
devenue soudain fatale.

Le contrat distingue maintenant deux opérations :

| | Portée | Contenu |
| --- | --- | --- |
| `Interrupt::Init()` | **une fois**, cœur d'amorçage | table des gestionnaires, PIC, distributeur GIC |
| `Interrupt::InitLocal()` | **chaque cœur** | IDTR, interface CPU du GIC, contexte PLIC, masques locaux |

La ligne de partage est nette : ce qui est unique dans la machine contre ce qui
est bancarisé par cœur.

**2. Les registres qui décrivent la traduction sont propres à chaque cœur.**Les *tables
* de pages sont communes ; `MAIR_EL1` et `TCR_EL1` ne le sont pas — un
cœur réveillé les a à zéro. Allumer la MMU dans cet état ne produit aucun
message : le cœur faute sur l'instruction suivante, faute à nouveau en tentant de
la traiter, et disparaît. Les trois cœurs secondaires d'AArch64 étaient
« abandonnés faute de réponse » sans autre indice.

`SecondaryEntry` appelle donc `PrepareTranslation()` avant d'activer les tables.
RISC-V n'était pas concerné — `satp` porte tout —, ce qui explique qu'il ait
fonctionné du premier coup et masqué le problème.

**3. La page du trampoline n'était pas réservée.**Son adresse est imposée par le matériel et tombe en pleine RAM utilisable. Le
gestionnaire physique pouvait donc la distribuer, et la recopie du trampoline
écrasait ce qui s'y trouvait. Le défaut n'est apparu qu'après un `make clean` :
avec une autre disposition, une autre victime.

> Ce troisième cas mérite une note de méthode. Le premier essai **fonctionnait**.
> Ce n'est qu'une reconstruction complète, changeant l'ordre des allocations,
> qui l'a fait tomber. Un test qui passe une fois ne prouve rien sur ce genre de
> défaut ; seule la réservation explicite le ferme.

<a id="smp-preuve"></a>

#### 3.4.0.2. Ce que les tests prouvent réellement

Compter des états ne démontre rien : un drapeau se positionne tout seul. Les cinq
tests de la phase `Smp` font donc **exécuter du code** aux cœurs secondaires, par
une primitive `RunOnSecondaries` qui leur confie un travail et attend qu'ils
l'aient terminé.

| Test | Ce qu'il établit |
| --- | --- |
| `tous_les_coeurs_repondent` | chaque cœur marque **sa** case avec **son** identifiant matériel : deux cœurs partageant un `CpuLocal` laisseraient un trou |
| `increment_atomique_concurrent` | quatre-vingt mille incréments atomiques répartis sur les cœurs, somme exacte |
| `spinlock_sous_contention` | un compteur **non** atomique protégé par un `Spinlock` : seule une exclusion réelle rend le résultat juste |
| `chaque_coeur_a_sa_pile` | deux piles ne se recouvrent jamais |
| `le_registre_per_cpu_designe_le_bon_coeur` | le registre et la table donnent la même réponse |

Le test du `Spinlock` mérite d'être signalé : il existait depuis le jalon 1 et
n'avait **jamais** été éprouvé sous contention véritable — seulement simulé sur
un seul cœur. C'est la première fois que plusieurs cœurs se le disputent
réellement.

##### `Cpu::Current()` tient enfin sa promesse

La première rédaction parcourait la table de topologie en comparant les
identifiants matériels, avec une note annonçant son remplacement. C'est fait : le
registre per-CPU — `GS_BASE`, `TPIDR_EL1`, `tp` — est armé par chaque cœur à son
réveil, et par le cœur d'amorçage à la construction de la table. La résolution
coûte une lecture de registre, quel que soit le nombre de cœurs. Le parcours
subsiste en repli, pour l'intervalle où le registre n'est pas encore armé.

<a id="smp-ipi-livre"></a>

#### 3.4.0.4. Les IPI et le *shootdown*, et les deux courses qu'ils ont révélées

##### Une raison, pas un message

Un IPI ne transporte rien : il dit seulement qu'il y a quelque chose à faire, et
de quelle nature. Les données voyagent par la mémoire partagée et sont publiées
**avant** l'envoi. Les raisons en attente sont donc un champ de bits atomique parcœur, et non une file.
Ce n'est pas une simplification. Une raison se **fusionne** : recevoir deux fois
« invalide ton tampon » revient à le recevoir une fois. Une file, elle,
déborderait sous un cœur lent, et exigerait une allocation là où l'on se trouve
dans un gestionnaire d'interruption.

| | Mécanisme | Acquittement |
| --- | --- | --- |
| x86_64 | ICR du Local APIC, vecteur 0xF0 | EOI **après** traitement |
| AArch64 | SGI 0 par `GICD_SGIR` | par la voie normale du GIC |
| RISC-V | `sbi_send_ipi`, extension « sPI » | `sip.SSIP` effacé **en premier** |

L'ordre de l'acquittement diffère, et pour de bonnes raisons dans les deux cas.
Sur RISC-V, `SSIP` reste armé tant qu'on ne l'efface pas : le hart reprendrait
l'interruption en boucle sans jamais exécuter la suite. Sur x86_64 c'est
l'inverse : écrire EOI avant le traitement autoriserait un second IPI à
s'imbriquer dans le premier.

<a id="smp-deadlock"></a>

##### L'interblocage qu'il fallait voir venir

Le *shootdown
* impose que l'émetteur **attende** les accusés. Sans cette attente,
la fonction ne garantirait rien : recycler une trame pendant qu'un autre cœur la
traduit encore, c'est lui donner le droit d'écrire dans ce qui sera bientôt autre
chose.

Or un cœur qui attend un verrou le fait les interruptions **masquées** — c'est ce
que fait `IrqSpinlock`. Il ne répond alors à aucun IPI. Le cycle est immédiat :

```text
cœur A : tient le verrou de l'espace d'adressage, attend l'accusé de B
cœur B : attend ce même verrou, interruptions masquées, ne répond pas
         ↓
    aucun des deux ne cède
```

La boucle d'attente des verrous appelle donc `ServiceIpi` par un crochet
(`memory::SetSpinHook`) : **un cœur qui patiente traite ce qu'on lui demande.**
Le cycle est fermé là, et nulle part ailleurs. Le crochet vaut `nullptr` tant
qu'un seul cœur s'exécute, et l'opération se réduit alors exactement à ce
qu'elle était.

##### Deux courses, trouvées par les tests et non par la relecture

**1. L'émetteur s'accusait réception à lui-même.**En attendant, l'émetteur appelle `Serve()` — pour ne pas ignorer les demandes des
autres. Mais il traitait aussi **la sienne**, et incrémentait le compteur
d'accusés. L'attente se terminait donc avec un accusé de moins que de cœurs
distants : l'appelant reprenait la main en croyant tout le monde servi, alors
qu'un cœur ne l'était pas, et recyclait des trames encore traduites ailleurs.

L'émetteur se marque désormais comme ayant déjà servi la génération, **avant** de
la publier. Le test l'a vu comme un écart de comptage — quatre invalidations
distantes là où trois cœurs distants existent.

**2. Deux voies servaient la même demande sur un même cœur.**`Serve()` entre par le gestionnaire d'IPI *et
* par le crochet des boucles
d'attente. Une interruption tombant au milieu d'un `Serve()` déjà commencé
trouvait l'ancienne marque, refaisait le travail — et **accusait deux fois**.
Même conséquence que la première course, par un autre chemin.

La génération est donc **revendiquée** par un `CompareExchange` avant d'agir, et
non marquée après : une seule des deux voies l'emporte, l'autre se retire.

> Ce second défaut ne s'est manifesté **que sur AArch64**, et **que dans le test
> de contention** — celui qui fait marteler un verrou par les cœurs secondaires
> pendant que le cœur d'amorçage invalide. Il n'apparaissait ni sur x86_64 ni sur
> RISC-V, et jamais sur les quatre autres tests. C'est la définition même d'un
> Heisenbug, et c'est aussi la démonstration qu'un test de concurrence doit
> créer la contention au lieu d'espérer la rencontrer.

##### Ce que les cinq tests établissent

| Test | Ce qu'il prouve |
| --- | --- |
| `ipi.atteint_les_autres_coeurs` | chaque cœur distant exécute l'action demandée |
| `ipi.une_raison_se_fusionne` | trois envois donnent entre un et trois traitements, jamais zéro |
| `shootdown.les_autres_coeurs_invalident` | exactement un service par cœur distant |
| `shootdown.l_emetteur_attend_reellement` | dix invalidations donnent dix services par cœur — sans attente, elles se recouvriraient |
| `shootdown.survit_a_la_contention_sur_verrou` | vingt invalidations aboutissent alors que les autres cœurs se disputent un verrou, interruptions masquées |

Le dernier est celui qui compte : c'est exactement la situation qui bloquerait
sans le crochet, et c'est lui qui a fait tomber la seconde course.

---


<a id="smp-sched-livre"></a>

#### 3.4.0.6. L'ordonnanceur et les fils

**Le noyau exécute désormais plusieurs fils.** Ils s'alternent, respectent leurspriorités, se terminent proprement, et le fil de repos reprend la main quand lafile se vide. Neuf tests l'établissent, dont la preuve d'équité du tourniquet.

##### `PerCpu<T>` : ce qui n'a pas à être partagé

Une variable partagée impose un verrou, ou au moins une opération atomique. Une
variable *par cœur
* n'impose rien. C'est le socle de tout ce qui suit — file
d'ordonnancement, compteur de préemption, statistiques.

Chaque case est **alignée sur une ligne de cache**. Sans cela, deux cœurs
mettant à jour leurs compteurs respectifs se disputeraient la même ligne :
un ralentissement que rien dans le code ne laisse deviner, et qui n'apparaît
qu'au profilage.

`CpuLocal` a perdu son pointeur d'ordonnanceur au passage : celui-ci vit dans un
`PerCpu<Scheduler>` indexé par le même identifiant logique. Deux façons
d'atteindre le même objet, c'est une occasion de désaccord — et rien d'autre.

##### Les six états, et non quatre

Le découpage initial en retenait quatre ; le [§3.4.12](#smp-12) en déclarait six.
La divergence, signalée lors de la relecture, est tranchée en faveur des six :

- **`Created`** distingue un fil construit d'un fil prêt. Sans lui, un fil dont
  la pile n'est pas encore prête serait indiscernable d'un fil qui attend son
  tour — et l'ordonnanceur pourrait l'élire.
- **`Sleeping`** distingue une attente à échéance d'une attente sur événement. Ce
  n'est pas ce qui bloque le fil qui diffère, mais **ce qui le réveille**.

Les transitions sont vérifiées, et une transition interdite est **fatale**, pas
ignorée : un fil qui passerait de `Terminated` à `Ready` serait réélu alors que
sa pile a été rendue, et la corruption n'aurait plus aucun rapport visible avec
sa cause.

##### La politique est un Concept, pas une table virtuelle

Conformément à la règle du [§3.6.2](#fs-couches) : le choix est connu à la
compilation, et `OnTick` est le chemin le plus chaud du système. `PriorityRoundRobin`
est donc un paramètre de type de `LocalScheduler`, comme le backend de pagination
l'est d'`AddressSpace`.

Les files sont **intrusives** — le chaînage vit dans le fil. La politique
n'alloue donc rien, ce qui la rend utilisable depuis un contexte d'interruption,
et évite qu'un manque de mémoire empêche de remettre en file un fil qui vient de
rendre la main.

> **Ce que la politique ne fait pas, délibérément.** Aucun vieillissement : un
> fil de priorité basse peut ne jamais s'exécuter si un fil urgent reste prêt en
> permanence. C'est le comportement attendu d'une politique à priorités fixes, et
> le corriger demande de mesurer, pas de deviner. Mieux vaut l'écrire que le
> laisser découvrir à l'usage.

##### Le tick ne commute rien

Le gestionnaire de tick s'exécute au milieu d'une interruption, avec une pile
partiellement déroulée. Il se contente de décrémenter le quantum et de lever un
drapeau ; la bascule attend `Reschedule()`, en un point sûr. Commuter depuis
l'interruption laisserait un cadre à demi défait, et l'erreur ne se verrait qu'à
la centième commutation.

##### Le défaut que les tests ont trouvé

Un fil qui rend la main alors qu'il est le seul candidat est **réélu
lui-même**. L'élection l'avait fait passer par la file, donc par l'état `Ready` ;
la première version ne le remettait pas à `Running` en repartant, puisqu'aucune
commutation n'avait lieu.

Conséquence : à l'élection suivante, l'ordonnanceur ne le voyait plus comme
« en cours d'exécution » et cessait de le remettre en file. Le fil continuait de
s'exécuter mais n'était plus jamais réélu. Le test l'a vu comme un compteur
s'arrêtant **à deux tours sur cinquante** — un symptôme sans aucun rapport
apparent avec sa cause.

##### Le fil de repos ne se termine jamais

Un cœur dont le fil de repos rendrait la main n'aurait plus aucune pile sur
laquelle revenir. Il ne se contente pas d'attendre : il sert les demandes des
autres cœurs — invalidation de TLB, travail confié — puis rend la main dès qu'un
fil redevient prêt. Un cœur au repos reste utile.

##### Un fil ne libère pas la pile sur laquelle il s'exécute

`Exit()` marque le fil terminé et bascule ailleurs, sans rien rendre. C'est
`Reap()`, appelé plus tard depuis un **autre** fil, qui reprend les piles. Les
séparer n'est pas un raffinement : libérer sa propre pile puis continuer à s'en
servir jusqu'à la commutation est une corruption garantie.

---


<a id="smp-placement"></a>

#### 3.4.0.7. Les fils s'exécutent sur les cœurs secondaires

C'est l'aboutissement du chapitre : `SpawnOn(cpu, ...)` crée un fil, le range
dans la file du cœur visé, et le prévient. Le test place un fil sur chaque cœur
secondaire et vérifie que **chacun s'est exécuté sur le cœur demandé** — pas
ailleurs, et pas sur le cœur d'amorçage.

##### Les cœurs secondaires entrent dans leur ordonnanceur

Ils tournaient jusqu'ici dans une boucle d'attente ; ils entrent maintenant dans
leur fil de repos. Le cœur s'exécute sur la pile où il se trouve, qui devient de
fait le contexte de ce fil : la première fois qu'un autre fil lui rendra la main,
c'est là qu'il reviendra.

Le fil de repos garde ses trois devoirs : servir les IPI, traiter le travail
qu'on lui confie, et rendre la main dès qu'un fil devient prêt. Il ne s'endort
qu'une fois ces trois choses faites.

##### Trois défauts, tous du même genre

Ce passage a coûté trois corrections, et les trois relèvent du même oubli : **un
état propre au cœur, initialisé une seule fois.**

**1. Le Local APIC de chaque cœur restait éteint.** Ses registres sontbancarisés : tous les cœurs les voient à la même adresse, mais chacun voit lessiens. `Prepare()` n'activait que celui du cœur d'amorçage.

Le défaut était **invisible** tant que les cœurs secondaires interrogeaient les
IPI à la main dans leur boucle d'attente : le travail se faisait par
interrogation, jamais par interruption. Il n'est apparu qu'en les faisant dormir
sur `hlt`, où seule une vraie interruption peut réveiller un cœur. L'activation
est donc passée dans `InitialiseIpi()`, que chaque cœur appelle.

> C'est le troisième état par cœur oublié après `MAIR_EL1`/`TCR_EL1` et la table
> des gestionnaires d'interruption. Le motif est assez net pour servir de règle :
> **tout ce qui est bancarisé doit être armé dans le chemin d'initialisation
> locale, jamais dans celui du cœur d'amorçage.**

**2. Publier du travail ne réveille personne.** Tant que les cœurs tournaient enboucle, poser une valeur en mémoire suffisait à ce qu'ils la voient. Un cœurendormi, lui, ne regarde rien. `RunOnSecondaries` et `SpawnOn` envoient donc un
IPI après avoir publié — c'est précisément ce à quoi ces interruptions servent.

**3. « En ligne » arrivait trop tôt.** Le cœur se déclarait prêt avant d'avoircréé son fil de repos — donc avant d'avoir pris les quatre pages de sa pile. Lecœur d'amorçage reprenait la main et poursuivait ; un test de mémoire, un instant
plus tard, trouvait douze pages manquantes et les attribuait à une fuite qui
n'existait pas.

Un cœur ne se déclare désormais en ligne qu'**entièrement** initialisé. C'est
aussi plus honnête : « en ligne » doit vouloir dire « utilisable ».

##### Un test qui attendait la mauvaise chose

Le test de placement guettait les marqueurs écrits par les fils. Or un fil écrit
son marqueur *avant
* d'appeler `Exit` — il lui reste à basculer. Sur x86_64 et
RISC-V, la commutation était assez rapide pour que la suite passe ; sur AArch64,
non, et `Reap` ne trouvait rien à reprendre.

Le test attend maintenant les **terminaisons** et non les marqueurs. La leçon
vaut d'être retenue : dans un test de concurrence, attendre un effet visible de
loin n'équivaut pas à attendre que l'opération soit finie.

##### Ce qui reste

`Spawn` sans cœur désigné place toujours sur le cœur appelant : il n'y a pas
encore d'équilibrage (§3.4.19), et donc aucun choix à faire. L'affinité est
stricte — un cœur, pas un masque — parce que c'est tout ce dont le placement a
besoin ; l'élargir demandera la migration (§3.4.18).

La préemption d'un fil placé sur un cœur secondaire, elle, est venue juste
après, et fait l'objet du [§3.4.0.9](#smp-timer-livre) : chaque cœur arme
désormais sa propre minuterie, et la bascule a lieu en sortie d'interruption.
Un fil qui ne rend jamais la main n'y monopolise plus son cœur.

---


<a id="smp-reste"></a>

#### 3.4.0.8. Ce qui n'est pas fait

| Étape | État |
| --- | --- |
| Migration (§3.4.18) | rien — l'affinité est fixée à la création |
| Équilibrage de charge (§3.4.19) | rien — `Spawn` sans cœur désigné reste sur place |
| ASID / PCID (§9 bis) | le *shootdown
* purge encore le tampon entier |
| SLUB (§3.4.31) | `PerCpu<T>` existe, le cache par cœur peut être écrit |

La **minuterie par cœur** (§3.4.15) et la **préemption réelle** (§3.4.16) ne
figurent plus ici : elles ont été faites, et sont décrites au
[§3.4.0.9](#smp-timer-livre).

**La prochaine marche est la migration.** L'affinité est aujourd'hui fixée à lacréation d'un fil ; la desserrer — déplacer un fil d'un cœur surchargé vers uncœur au repos — suppose d'arrêter le fil, de le retirer d'une file, de l'insérer
dans une autre et de prévenir le cœur d'arrivée. Tout est en place pour le faire
sauf le geste lui-même.

---


<a id="smp-timer-livre"></a>

#### 3.4.0.9. La minuterie par cœur, et la préemption réelle

Un fil placé sur un cœur secondaire y tournait, mais rien ne l'en délogeait :
le tick n'existait que sur le cœur d'amorçage, et la bascule n'était déclenchée
que par un `Yield()` explicite. Deux manques, comblés ensemble.

##### Une minuterie par cœur

`HAL::Timer` distingue désormais deux rôles :

| Rôle | Surface | Qui l'entretient |
| --- | --- | --- |
| Horloge murale | `Ticks`, `UptimeMs`, `SleepMs`, `SetHandler` | le seul cœur d'amorçage |
| Préemption | `SetLocalHandler` — un rappel appelé sur **chaque** cœur, à chaque battement de *sa
* minuterie | tous |

`Init` établit la base de temps commune et arme la minuterie du cœur
d'amorçage. `InitLocal`, appelé par chaque cœur secondaire à son arrivée, arme
la sienne sur cette même base. Le rappel de préemption est posé une fois, avant
tout démarrage de cœur secondaire ; chacun le lit tel quel, la barrière du
réveil suffisant à le rendre visible.

Le détail dépend de l'architecture :

| Architecture | Ce qu'`InitLocal` arme | Support de l'échéance |
| --- | --- | --- |
| AArch64 | `CNTV_CVAL_EL0` + `CNTV_CTL_EL0`, PPI 27 démasqué au GIC | `CNTV_CVAL_EL0` lui-même : bancarisé, il retient la dernière échéance, aucun état partagé |
| RISC-V 64 | `SBI SetTimer` pour le hart, `sie.STIE` déjà posé | un tableau d'échéances indexé par l'identifiant **logique** du hart — `mtimecmp` n'est pas relisible en mode superviseur |
| x86_64 | timer du Local APIC : LVT Timer périodique, diviseur, décompte initial | le rechargement automatique du mode périodique |

Sur AArch64 et RISC-V, une seule minuterie, déjà bancarisée : il ne restait qu'à
l'armer sur chaque cœur au lieu du seul cœur d'amorçage. Sur x86_64, le PIT
8254 est un périphérique unique câblé sur l'IRQ 0 du PIC — seul le cœur
d'amorçage le reçoit. Il fallait le **timer du Local APIC**, qui lui est
intégré à chaque cœur. Sa fréquence d'entrée n'est écrite nulle part : le
premier cœur secondaire qui en a besoin la **mesure**, en laissant le timer
décompter pendant un nombre connu de battements de l'horloge murale — celle du
cœur d'amorçage, déjà en marche et visible de tous. Le décompte obtenu est
réutilisé par les autres cœurs : la cadence est celle du bus, commune à toute
la puce. Le cœur d'amorçage, lui, garde le PIT pour l'horloge murale.

> Une première version calibrait contre le canal 2 du PIT et son bit de porte
> du haut-parleur. L'émulation de ce bit est capricieuse : la boucle
> d'attente ne se terminait pas, et trois cœurs bloqués dedans dépassaient le
> délai des tests. Mesurer contre un compteur qui tourne déjà — `Ticks()` — est
> plus simple et ne dépend d'aucun registre exotique.

##### La bascule en sortie d'interruption

Armer la minuterie ne suffit pas : le gestionnaire de tick ne commute rien, il
lève un drapeau. Tant que ce drapeau n'était consulté que par `Yield()`, un fil
qui ne cédait jamais la main n'était jamais délogé.

`aura::kernel::sched::OnInterruptReturn()` est le point de bascule. Chaque répartiteur d'interruption l'appelle en **fin** de traitement d'une interruption matérielle, la pile prête à être déroulée. Il ne fait quelque chose que si un tick a réellement demandé un réordonnancement, et seulement si la préemption est permise sur ce cœur. La commutation elle-même a lieu les interruptions masquées, sur la pile du fil interrompu ; au prochain retour vers ce fil, l'exécution reprend au
même point et la séquence de retour d'interruption se déroule normalement.

##### Trois défauts, encore du même genre

**1. Un fil neuf démarrait les interruptions masquées.** Sur x86_64, `popfq` restaure un `RFLAGS` initial qui porte `IF` : un fil neuf a toujours les interruptions ouvertes. Sur AArch64 et RISC-V, la commutation de contexte ne touche ni `DAIF` ni `sstatus.SIE`. Un fil élu **depuis le répartiteur d'interruption** — donc masqué — héritait de cet état : il s'exécutait interruptions coupées et ne pouvait plus jamais être préempté. Une boucle sans point de cession y figeait le cœur. Le trampoline de démarrage des deux architectures ouvre maintenant les interruptions avant d'appeler le corps du fil, alignant leur comportement sur celui du x86_64.> C'est exactement le motif des trois défauts du [§3.4.0.7](#smp-placement) : un état, ici l'état d'interruption, correct sur un chemin (la cession volontaire, depuis un contexte où les interruptions sont ouvertes) et faux sur l'autre (la préemption, depuis un contexte où elles sont coupées).

**2. Le cœur au repos faisait osciller le drapeau de réordonnancement.** Le fil de repos passait par la politique d'ordonnancement comme un fil ordinaire : son quantum s'épuisait, le drapeau se levait, `OnInterruptReturn` le consommait en le réélisant lui-même — sans effet utile, mais en rendant le drapeau d'un cœur inoccupé impossible à observer de l'extérieur. Le fil de repos ne consomme désormais pas de quantum : il ne rend la main que lorsqu'un vrai fil devient prêt.**3. Le verrou de la réserve de fils devenait préemptible.** `g_pool_lock` était un `Spinlock` ordinaire. Pris par du code de fil — `Spawn`, `Reap` — il pouvait maintenant être interrompu par un tick qui commuterait vers un fil qui le reprendrait aussitôt. Il est devenu un `IrqSpinlock` : masquer lesinterruptions le temps de la section critique ferme cette fenêtre.
##### Ce que les tests prouvent

Deux tests s'ajoutent à la phase `Smp` :

- **`la_minuterie_des_secondaires_bat`** — le compteur de ticks de l'ordonnanceur d'un cœur secondaire au repos avance : sa minuterie bat.
- **`un_fil_non_cooperatif_est_preempte`** — deux fils sur un même cœur secondaire, dont aucun n'appelle jamais `Yield`. La victime progresse quand même jusqu'au bout, le vorace tourne en parallèle, et le compteur de commutations du cœur augmente : la minuterie partage réellement le cœur entre eux.

Les tests d'ordonnancement qui inspectaient la file juste après y avoir rangé un lot de fils ont dû être placés sous un garde suspendant la préemption : sans lui, un tick pouvait élire l'un des fils avant que le test n'ait fini son installation. C'est la même leçon qu'au [§3.4.0.7](#smp-placement) — un test de concurrence ne doit rien supposer de stable qui ne le soit pas.

---


<a id="smp-état"></a>

#### État d'avancement du SMP

| Étapes | État | Ce qui existe dans le noyau |
| --- | --- | --- |
| 3.4.1 – 3.4.2 | **fait** | `cpu/cpu_id.hpp`, `cpu/cpu_local.hpp`, `cpu/topology.hpp`, lecture MADT et Device Tree |
| 3.4.3 – 3.4.7 | **fait** | `cpu/smp.hpp`, `arch
/*/
smp.hpp`, `arch/current_smp.hpp`, trampoline x86_64, PSCI, SBI HSM — **quatre cœurs en ligne sur les trois architectures** |
| 3.4.8 | **partiel** | le registre per-CPU est armé et `Cpu::Current()` s'y appuie ; `PerCpu<T>` reste à écrire |
| 3.4.21 | **fait** | `HAL::CPU::Relax()` existe depuis le jalon 1 |
| 3.4.9 | **fait** | `cpu/ipi.hpp` — champ de bits par cœur, trois backends (ICR, SGI, `sbi_send_ipi`) |
| 3.4.20 | **fait** | `cpu/shootdown.hpp` — invalidation distante **avec attente des accusés**, et le crochet qui empêche l'interblocage |
| 3.4.8 (suite) | **fait** | `cpu/per_cpu.hpp` — une case par cœur, alignée sur une ligne de cache |
| 3.4.10 – 3.4.14 | **fait** | `sched/` — préemption imbriquée, `Thread` et ses six états, fil de repos, `LocalScheduler`, tourniquet à priorités |
| 3.4.15 | **fait** | `HAL::Timer::InitLocal` — minuterie par cœur : comparateur bancarisé sur ARM et RISC-V, timer du Local APIC calibré sur x86_64. Voir [§3.4.0.9](#smp-timer-livre) |
| 3.4.16 – 3.4.17 | **fait** | IPI de réordonnancement, bascule en sortie d'interruption (`OnInterruptReturn`), affinité stricte, `SpawnOn` — un fil non coopératif est réellement préempté sur le cœur visé |
| 3.4.18 – 3.4.19, 3.4.23, 3.4.27 – 3.4.30 | à faire | migration, équilibrage, STUB, deux tests |

Le détail de ce qui a été écrit, et des trois défauts que seule l'exécution multi-cœur a révélés, est en [§3.4.0](#smp-livre).

Autrement dit : le noyau démarre aujourd'hui **tous** les cœurs de la machine, leur donne à chacun une pile et une identité, et sait leur faire exécuter du code. Ce qui manque est au-dessus : de quoi leur confier du *travail utile
* — les IPI, la préemption et l'ordonnanceur. La description de la topologie elle-même est en [§3.3.2](#mod-cpu).

---


<a id="smp-1"></a>

#### 3.4.1. Définir le modèle abstrait d'un CPU

Les identifiants matériels (APIC ID, MPIDR, hartid) ne sont ni continus, ni prévisibles (ex: les APIC IDs peuvent être 0, 2, 4, 8). S'ils sont utilisés comme index de tableau, ils corrompront la mémoire.

- **Créer `CpuId`** dans un module `cpu/` — **pas** dans `memory/core/`.
  L'identité d'un processeur n'est pas un concept mémoire, et l'y ranger brouillerait une séparation de couches jusqu'ici tenue.

  Un `CpuId` doit représenter de manière abstraite l'identité logique d'un processeur. C'est un identifiant logique continu (0, 1, 2, 3...) généré par le noyau.

  Exemple conceptuel :

  ```cpp
  class CpuId {
  public:
      constexpr explicit CpuId(uint32_t value);

      constexpr uint32_t Value() const;
  };
  ```

  Ne pas utiliser directement :


  * APIC ID x86 ;
  * MPIDR ARM ;
  * hart ID RISC-V ;  dans les couches génériques.

  Le backend transforme l'identifiant matériel en identifiant logique utilisé par le kernel.

- **Définir `CpuLocal`**

  Chaque CPU doit posséder un état logiciel indépendant :

  > Nommé `CpuLocal` et non `CpuState` : ce dernier désignait aussi l'énumération `Offline` / `Starting` / `Online` / `Stopping` / `Halted` juste en dessous. Deux entités homonymes dans le même module se confondraient à la première relecture ; l'énumération devient `CpuStatus`.

  ```text
  CpuLocal
  ├── CpuId
  ├── état Online/Offline
  ├── pointeur vers la pile noyau
  ├── pointeur vers le thread courant
  ├── pointeur vers le thread idle
  ├── scheduler local
  ├── données per-CPU
  └── statistiques
  ```

  Exemple :

  ```cpp
  enum class CpuStatus {
      Offline,
      Starting,
      Online,
      Stopping,
      Halted
  };
  ```

  L'état doit permettre de synchroniser proprement le boot des cœurs secondaires.

- Créer `CpuTopology` : Un registre global qui mappe les IDs matériels vers les CpuId logiques.
  

---


<a id="smp-2"></a>

#### 3.4.2. Détecter les processeurs disponibles

- **Étendre `BootInfo` afin de représenter les CPU disponibles.**

  La HAL doit pouvoir fournir une liste abstraite :

  ```text
  CPU 0 → Boot CPU
  CPU 1 → Secondary
  CPU 2 → Secondary
  CPU 3 → Secondary
  ...
  ```

- **Créer une abstraction `CpuTopology`.**

  Elle doit permettre de connaître :

  ```cpp
  CpuTopology::Count()
  CpuTopology::BootCpu()
  CpuTopology::GetCpu(index)
  CpuTopology::OnlineCount()
  ```

- **Ne pas supposer que les identifiants matériels sont continus.**

  Exemple :

  ```text
  x86 APIC IDs : 0, 2, 4, 8
  ARM MPIDR    : valeurs hiérarchiques
  RISC-V hart : 0, 1, 4, 7
  ```

  Le kernel doit utiliser un index logique :

  ```text
  LogicalCpu 0 → HardwareCpu A
  LogicalCpu 1 → HardwareCpu B
  ...
  ```

- **Tests** — 9 tests en phase `Smp` ; 111 au total, verts sur les trois architectures. Ils portent sur l'invariant `CpuId(0) = cœur d'amorçage`, la densité de la numérotation, l'unicité des identifiants matériels, la réversibilité de la traduction et le rejet des identifiants hors bornes.

- **`make test` contrôle la détection.** La cible exige que le nombre de cœurs annoncés par le noyau soit exactement celui passé à QEMU (`CPUS`, 4 par défaut). Vérifié en désaccordant volontairement les deux nombres — voir [§5.7](#build-test).

> **Ce que l'étape a fait apparaître.** Deux défauts dormants, tous deux invisibles tant qu'on ne lisait qu'un seul cœur : le lecteur de Device Tree n'utilisait que les cellules d'adresse de la racine, alors que `/cpus` déclare les siennes ; et `CoreId()` ne renvoyait sur AArch64 que `MPIDR_EL1.Aff0`, ce qui aurait confondu deux cœurs de clusters différents. Le détail est en [§3.3.2](#mod-cpu).

---


<a id="smp-3"></a>

#### 3.4.3. Créer le backend `SmpBackend`

- **Créer un Concept `SmpBackend`.**

  Le contrat doit fournir au minimum :

  ```cpp
  template<typename T>
  concept SmpBackend = requires {
      T::Initialize();
      T::CurrentHardwareId();
      T::StartCpu(HardwareCpuId, PhysicalAddress entry, VirtualAddress stack_top);
      T::StopCpu(HardwareCpuId);
      T::SendIpi(HardwareCpuId, IpiReason);
  };
  ```

  Les signatures exactes doivent utiliser les types forts du kernel.

  > **Correction du contrat.** La première rédaction confiait aussi au backend un `CpuCount()` et un `CurrentCpu()`. C'est une erreur de découpage : depuis le [§3.4.2](#smp-2), le nombre de cœurs appartient à `CpuTopology`, seule détentrice traduction matériel → logique. Un backend qui les exposerait également créerait une seconde source de vérité, et les deux divergeraient le jour où le firmware déclarerait un cœur inutilisable. Le backend ne parle donc que d'identifiants **matériels** ; la traduction reste à la topologie, et `Cpu::Current()` au registre per-CPU du [§3.4.8](#smp-8).

- Implémenter les backends spécifiques :

  - x86_64 : Local APIC (Séquence INIT-SIPI-SIPI). Le trampoline doit être en 16-bits (Real Mode) puis repasser en 64-bits.

  - AArch64 : Appel SMC/HVC via PSCI (CPU_ON).

  - RISC-V64 : Appel ecall via OpenSBI (extension HSM, sbi_hart_start).

- **Créer un point de sélection unique :**

  ```text
  arch/current_smp.hpp
  ```

  Ce fichier doit être l'unique endroit où le code générique sélectionne :

  ```text
  x86_64
  aarch64
  riscv64
  ```

- **Interdire les `#ifdef ARCH_*` dans le SMP générique.**

  Les différences doivent rester dans :

  ```text
  arch/x86_64/
  arch/aarch64/
  arch/riscv64/
  ```

---


<a id="smp-4"></a>

#### 3.4.4. Démarrer le cœur secondaire x86_64

- **Implémenter le Local APIC.**

  Remplacer progressivement le PIC comme mécanisme principal des interruptions SMP.

- **Implémenter l'initialisation du Local APIC.**

  Le backend doit gérer notamment :

  ```text
  APIC ID
  APIC base
  LVT
  Timer
  ICR
  EOI
  ```

- **Énumération des processeurs — déjà faite au [§3.4.2](#smp-2).** La MADT est lue depuis le RSDP que le chargeur recopie, et l'adresse du Local APIC en est extraite et conservée. Il ne reste qu'à s'en servir.

- **Implémenter la séquence INIT/SIPI.**

  Le CPU BSP doit pouvoir :

  ```text
  BSP
   │
   ├── INIT
   │
   ├── SIPI
   │
   └── SIPI si nécessaire
         ↓
      AP démarre
  ```

- **Créer un trampoline SMP x86_64.**

  Le trampoline doit être minimal et indépendant du kernel C++ complexe.

  > **Deux contraintes matérielles à connaître avant de l'écrire.** Le vecteur d'un SIPI est un numéro de page sur huit bits : l'adresse de démarrage vaut `vecteur << 12` et ne peut donc **pas dépasser 1 Mio**. Le cœur secondaire y démarre en **mode réel 16 bits**, sans pagination ni GDT — le trampoline doit refaire lui-même tout le chemin qu'a parcouru `boot.asm`.
  >
  > Or `InitialiseKernelSpace` projette aujourd'hui `[0, DEVICE_LIMIT)` — le premier mégaoctet — avec `Attributes::DeviceRegisters`, soit `MemoryPermissions::ReadWrite` : **non exécutable**. En l'état, le trampoline ne pourrait pas s'exécuter là où le matériel impose de le placer.
  >
  > Il faudra donc réserver une page basse, y recopier le trampoline au démarrage, et la mapper en mémoire normale exécutable. C'est une modification du plan d'adressage du noyau, à prévoir dans le jalon, et non un détail d'implémentation du pilote.

  Il doit notamment :

  ```text
  - entrer dans l'état CPU attendu
  - charger la GDT nécessaire
  - charger la pile du CPU
  - initialiser les registres nécessaires
  - établir le contexte CPU-local
  - appeler le bootstrap C++
  ```

- **Ne pas faire démarrer directement un AP dans `kmain()`.**

  Le code doit passer par une abstraction générique :

  ```cpp
  Smp::StartCpu(cpu_id, entry_point, context);
  ```

---


<a id="smp-5"></a>

#### 3.4.5. Démarrer le cœur secondaire AArch64

- **Créer le backend PSCI.**

  AArch64 doit utiliser PSCI lorsque la plateforme le fournit.

- **Implémenter `CPU_ON`.**

  Le BSP doit pouvoir demander au firmware :

  ```text
  CPU_ON(target_cpu, entry_point, context)
  ```

- **Créer le trampoline ARM64.**

  Il doit initialiser :

  ```text
  SP
  TPIDR_EL1
  contexte CPU-local
  état d'exception
  ```

  avant d'appeler le code C++ générique.

- **Vérifier le contexte MMU du CPU secondaire.**

  Tous les CPU doivent rejoindre le kernel avec un espace d'adressage cohérent.

- **Documenter les barrières nécessaires lors du démarrage.**

  Le BSP doit publier les données de démarrage avant de demander au CPU secondaire de les consommer.

---


<a id="smp-6"></a>

#### 3.4.6. Démarrer les harts secondaires RISC-V64

- **Implémenter le backend SBI HSM.**

  Utiliser :

  ```text
  sbi_hart_start()
  ```

  pour réveiller les harts secondaires.

- **Créer le trampoline RISC-V64.**

  Il doit récupérer :

  ```text
  hartid
  contexte de démarrage
  stack
  page table
  ```

- **Initialiser `tp` avec les données CPU-locales.**

  Le registre `tp` peut servir de base efficace pour accéder aux données per-CPU.

- **Vérifier l'état de `satp` et du TLB.**

  Le hart secondaire doit rejoindre le kernel avec un contexte MMU valide.

---


<a id="smp-7"></a>

#### 3.4.7. Initialisation commune d'un CPU secondaire

- **Créer `Cpu::EarlyInit()` générique.**

- **Créer `Cpu::SecondaryInit()` générique.**

  Séquence souhaitée :

  ```text
  CPU démarre
      ↓
  trampoline architecture-specific
      ↓
  stack CPU-local
      ↓
  identification CPU
      ↓
  initialisation CPU-local
      ↓
  GDT / exception state / CSR / registres
      ↓
  MMU
      ↓
  interrupt controller
      ↓
  timer local
      ↓
  scheduler local
      ↓
  CPU → Online
  ```

- **Créer une barrière de synchronisation BSP/AP.**

  Le BSP doit pouvoir attendre :

  ```cpp
  while (OnlineCount() != ExpectedCpuCount()) {
      Cpu::Relax();
  }
  ```

  sans dépendre d'un mutex bloquant.

---


<a id="smp-8"></a>

#### 3.4.8. Données per-CPU

- **Créer un système `PerCpu<T>`.**

  Le but est de pouvoir déclarer :

  ```cpp
  PerCpu<Scheduler> scheduler;
  PerCpu<Thread*> current_thread;
  PerCpu<CpuStats> statistics;
  ```

  avec une instance différente par CPU.

- **Compléter `CpuLocal`, créée au [§3.4.1](#smp-1).**

  La structure existe et porte déjà identité, état, pile noyau, fil courant, fil de repos, ordonnanceur local et statistiques. Il lui manque les deux compteurs qu'exigera la préemption :

  ```text
  CpuLocal
  ├── CpuId
  ├── current_thread
  ├── idle_thread
  ├── scheduler
  ├── interrupt nesting
  ├── preemption counter
  ├── kernel stack
  └── architecture-specific data
  ```

- **Fournir `Cpu::Current()` sans indirection globale coûteuse.**

  Utiliser le mécanisme adapté à chaque architecture :

  ```text
  x86_64 → GS base / MSR
  AArch64 → TPIDR_EL1
  RISC-V → tp
  ```

  Le code générique ne doit cependant jamais connaître ces registres.

- **Créer un backend `PerCpuBackend`.**

---


<a id="smp-9"></a>

#### 3.4.9. Interruptions inter-processeurs (IPI)

Les IPI constituent le mécanisme fondamental permettant aux CPU de communiquer rapidement entre eux.

- **Créer une abstraction générique `Ipi`.**

  Exemple :

  ```cpp
  enum class IpiReason {
      Reschedule,
      TlbShootdown,
      Stop,
      Wakeup,
      Debug
  };
  ```

- **Créer :**

  ```cpp
  SendIpi(CpuId cpu, IpiReason reason);
  SendIpiAll(IpiReason reason);
  SendIpiOthers(IpiReason reason);
  ```

- **Backend x86_64 :**

  ```text
  Local APIC ICR
  ```

- **Backend AArch64 :**

  ```text
  GIC SGI
  ```

- **Backend RISC-V64 :**

  utiliser le mécanisme d'IPI fourni par la plateforme/SBI ou par l'extension matérielle disponible.

- **Ajouter un handler générique IPI.**

  Le dispatcher doit transformer :

  ```text
  interruption matérielle
        ↓
  raison IPI
        ↓
  action kernel
  ```

---


<a id="smp-10"></a>

#### 3.4.10. Préemption

Avant l'ordonnanceur, créer les primitives nécessaires à la préemption.

- **Créer un compteur `preempt_disable`.**

  Exemple :

  ```cpp
  Cpu::DisablePreemption();
  Cpu::EnablePreemption();
  ```

- **La préemption doit être CPU-local.**

- **Empêcher un thread de migrer pendant certaines sections critiques.**

- **Créer :**

  ```cpp
  Cpu::PreemptionEnabled()
  ```

- **Définir précisément les interactions :**

  ```text
  Interrupts
  Spinlocks
  Preemption
  Scheduler
  ```

  afin d'éviter les deadlocks.

---


<a id="smp-11"></a>

#### 3.4.11. Extension de `HAL::Thread`

L'interface `HAL::Thread` existe déjà et représente actuellement le contexte matériel nécessaire à la commutation de contexte.

- **Séparer `ThreadContext` et `Thread`.**

  `ThreadContext` représente uniquement l'état CPU :

  ```text
  registers
  stack pointer
  instruction pointer
  flags/status
  architecture state
  ```

  `Thread` représente l'objet kernel complet :

  ```text
  Thread
  ├── ThreadId
  ├── état
  ├── priorité
  ├── stack
  ├── contexte
  ├── AddressSpace
  ├── CPU préféré
  └── CPU actuel
  ```

- **Conserver le contexte architecture-specific dans :**

  ```text
  arch/<arch>/thread_context.hpp
  ```

- **Ne pas exposer les registres matériels à l'ordonnanceur.**

---


<a id="smp-12"></a>

#### 3.4.12. États d'un thread

- **Créer une machine d'état générique.**

  Exemple :

  ```cpp
  enum class ThreadState {
      Created,
      Ready,
      Running,
      Blocked,
      Sleeping,
      Terminated
  };
  ```

- **Définir les transitions autorisées.**

  Exemple :

  ```text
  Created → Ready
  Ready → Running
  Running → Ready
  Running → Blocked
  Blocked → Ready
  Running → Terminated
  ```

- **Interdire les transitions invalides par des assertions/debug checks.**

---


<a id="smp-13"></a>

#### 3.4.13. Thread Idle par CPU

- **Créer un thread `idle` pour chaque CPU.**

  Il ne doit jamais y avoir de CPU sans tâche exécutable.

- **Créer :**

  ```text
  idle_cpu0
  idle_cpu1
  idle_cpu2
  ...
  ```

- **L'Idle Thread doit utiliser l'instruction d'attente adaptée à l'architecture.**

  Exemples :

  ```text
  x86_64 → HLT / PAUSE selon le contexte
  AArch64 → WFI
  RISC-V → mécanisme d'attente approprié
  ```

- **L'Idle Thread ne doit pas être considéré comme une tâche utilisateur normale.**

---


<a id="smp-14"></a>

#### 3.4.14. Scheduler local

Avant de créer un scheduler global, implémenter un scheduler local par CPU.

> Le découpage détaillé de cette étape — politiques, files par priorité, fil de repos, point de bascule — est en [§1.1.6](#todo-sched), avec les trois décisions qu'il reste à trancher : Concept ou table virtuelle, le jeu d'états retenu, et ce que « sans verrou global » recouvre exactement.

- **Créer :**

  ```text
  Scheduler
  ```

- **Chaque CPU possède son propre scheduler.**

  ```text
  CPU0 → Scheduler0
  CPU1 → Scheduler1
  CPU2 → Scheduler2
  CPU3 → Scheduler3
  ```

- **Créer une runqueue locale.**

  Elle contient les threads prêts à s'exécuter sur le CPU.

- **Première implémentation : round-robin.**

  Objectif :

  ```text
  Thread A
      ↓
  timer tick
      ↓
  Thread B
      ↓
  timer tick
      ↓
  Thread C
  ```

- **La runqueue doit être protégée par un mécanisme adapté au SMP.**

  Si elle est strictement CPU-local, son accès peut être beaucoup moins coûteux qu'une queue globale.

---


<a id="smp-15"></a>

#### 3.4.15. Timer par CPU

> **Fait.** `HAL::Timer` sépare l'horloge murale — tenue par le seul cœur d'amorçage — de la minuterie de préemption, armée sur chaque cœur par `HAL::Timer::InitLocal`. Comparateur bancarisé sur AArch64 (`CNTV_*_EL0`) et RISC-V (`SBI SetTimer` par hart) ; timer du Local APIC sur x86_64, sa cadence mesurée une fois contre l'horloge murale puis réutilisée par tous les cœurs. Le récit est au [§3.4.0.9](#smp-timer-livre) ; ce qui suit est le cahier des charges d'origine.

- **Transformer le timer en véritable timer local SMP.**

  Le timer global ne doit pas être utilisé comme unique source de préemption.

- **x86_64 :** utiliser le mécanisme de timer local APIC ou une source équivalente.

- **AArch64 :** le Generic Timer est **déjà** par cœur. `CNTV_CVAL_EL0` et `CNTV_CTL_EL0` sont des registres bancarisés : chaque cœur programme le sien, et `kernel/src/arch/aarch64/timer.cpp` les emploie depuis le portage initial. Il ne reste qu'à donner à chaque cœur son propre gestionnaire de tick.

- **RISC-V64 :** `sbi_set_timer` agit **déjà** sur le hart appelant, et le CSR `time` lui est propre. Même remarque que ci-dessus.

> Seul le PIT du x86_64 est réellement global, et c'est donc la seule architecture pour laquelle ce point représente un vrai portage — vers le timer de l'APIC local. Traiter les trois comme équivalentes surestimerait le travail des deux tiers.

- **Créer :**

  ```cpp
  CpuTimer::SetDeadline(...)
  CpuTimer::Cancel()
  ```

- **Un timer peut déclencher :**

  ```text
  interruption
      ↓
  scheduler_tick()
      ↓
  besoin de reschedule ?
      ↓
  scheduler
  ```

---


<a id="smp-16"></a>

#### 3.4.16. Demande de rescheduling

- **Ajouter un indicateur CPU-local :**

  ```cpp
  need_reschedule
  ```

- **Le timer positionne cet indicateur.**

- **Le scheduler effectue la commutation à un point sûr.**

- **Ajouter un IPI `Reschedule`.**

  Lorsqu'un CPU doit réveiller un thread ou modifier l'état d'un thread actuellement exécuté sur un autre CPU :

  ```text
  CPU0
    │
    ├── thread devient Ready
    │
    ├── CPU1 possède le meilleur CPU
    │
    └── SendIpi(CPU1, Reschedule)
                     ↓
                  CPU1
                     ↓
                scheduler
  ```

---


<a id="smp-17"></a>

#### 3.4.17. Affinité CPU

- **Ajouter une affinité CPU aux threads.**

  Exemple :

  ```cpp
  CpuMask affinity;
  ```

- **Supporter :**

  ```text
  CPU unique
  ensemble de CPUs
  tous les CPUs
  ```

- **Le scheduler ne doit exécuter un thread que sur un CPU autorisé.**

- **Préparer les futures API :**

  ```cpp
  SetAffinity(thread, mask);
  GetAffinity(thread);
  ```

---


<a id="smp-18"></a>

#### 3.4.18. Migration des threads

- **Permettre à un thread Ready de migrer entre CPUs.**

  Exemple :

  ```text
  CPU0
    ↓
  thread Ready
    ↓
  migration
    ↓
  CPU2 runqueue
  ```

- **Interdire la migration d'un thread actuellement Running sans mécanisme explicite de préemption/commutation.**

- **Protéger les opérations de migration par des locks compatibles SMP.**

- **Prévoir les règles d'ordre des locks.**

  Les migrations sont une source importante de deadlocks ; définir une convention globale avant d'ajouter un load balancing complexe.

---


<a id="smp-19"></a>

#### 3.4.19. Load balancing

Une fois le scheduler local fonctionnel :

- **Mesurer la charge de chaque CPU.**

- **Ajouter un compteur de threads Ready par CPU.**

- **Créer un mécanisme de migration périodique.**

- **Implémenter un load balancing simple.**

  Exemple :

  ```text
  CPU0 : 8 threads
  CPU1 : 1 thread
  CPU2 : 2 threads
  CPU3 : 1 thread

          ↓

  migration

          ↓

  CPU0 : 4
  CPU1 : 3
  CPU2 : 3
  CPU3 : 2
  ```

- **Ne pas implémenter immédiatement un algorithme complexe.**

  Commencer avec un équilibrage périodique simple puis optimiser après mesure.

---


<a id="smp-20"></a>

#### 3.4.20. TLB Shootdown SMP

Le mécanisme de TLB du VMM possède déjà un point d'extension prévu pour le shootdown inter-cœurs.

- **Connecter `TlbManager::Shootdown()` au système IPI.**

- Lorsqu'un CPU modifie une table de pages :

  ```text
  CPU0
    │
    ├── modification page table
    │
    ├── SendIpi(CPU1, TlbShootdown)
    ├── SendIpi(CPU2, TlbShootdown)
    │
    └── attente éventuelle des ACK
  ```

- **Créer un mécanisme d'ACK.**

- **Éviter les invalidations inutiles.**

- **Supporter :**

  ```text
  invalidation d'une adresse
  invalidation d'une plage
  invalidation d'un contexte
  ```

- **Définir précisément les barrières mémoire nécessaires avant/après la publication des nouvelles tables.**

---


<a id="smp-21"></a>

#### 3.4.21. Primitive générique `Cpu::Relax()`

Le système possède déjà un mécanisme utilisé par les spinlocks via `HAL::CPU::Relax()`.

- **Les trois backends existent déjà** et sont employés par les verrous
  depuis le jalon 1 :

  ```text
  x86_64  → PAUSE
  AArch64 → YIELD
  RISC-V  → hint Zihintpause, encodé de façon à rester un `fence` inoffensif
            sur les cœurs qui ne l'implémentent pas
  ```

- Il ne reste qu'à documenter `HAL::CPU::Relax()` comme primitive publique, et à l'employer dans les nouvelles boucles d'attente SMP.

- **Cette primitive doit être utilisable par :**

  ```text
  spinlocks
  attente SMP
  scheduler
  idle
  synchronisation bootstrap
  ```

---


<a id="smp-22"></a>

#### 3.4.22. Synchronisation SMP avancée

- Vérifier que `Atomic<T>` fonctionne réellement sur plusieurs cœurs.

- Ajouter des tests de concurrence.

- Tester :

  ```text
  atomic increment
  compare_exchange
  memory ordering
  acquire/release
  fences
  ```

- **Créer des tests SMP qui exécutent réellement plusieurs CPU.**

  Exemple :

  ```text
  CPU0 ─┐
  CPU1 ─┤
  CPU2 ─┼── increment atomique
  CPU3 ─┘
  ```

  puis vérifier la valeur finale.

- Tester les spinlocks sous forte contention.

- Tester les cas :

  ```text
  lock + interrupt
  lock + preemption
  lock + scheduler
  lock + IPI
  ```

---


<a id="smp-23"></a>

#### 3.4.23. STUB

Le STUB doit être construit au-dessus de l'infrastructure SMP et ne doit pas contenir de logique spécifique à une architecture.

- **Définir précisément le rôle du STUB.**

  Le STUB doit être le composant minimal permettant de :

  ```text
  démarrer un CPU
       ↓
  établir son environnement minimal
       ↓
  enregistrer son CpuLocal
       ↓
  appeler le kernel
  ```

- **Créer une interface :**

  ```cpp
  Stub::Start()
  Stub::SecondaryEntry()
  ```

- **Séparer le trampoline assembleur du STUB C++.**

  ```text
  boot.S
    ↓
  trampoline
    ↓
  stub_entry()
    ↓
  Cpu::SecondaryInit()
    ↓
  Scheduler
  ```

- **Le trampoline ne doit faire que le minimum nécessaire.**

- **Tout ce qui peut être fait en C++ doit sortir du trampoline assembleur.**

---


<a id="smp-24"></a>

#### 3.4.24. Architecture du contexte d'exécution

Définir clairement la séparation suivante :

```text
CPU
 │
 ├── CpuLocal
 │
 ├── Scheduler
 │
 ├── Current Thread
 │       │
 │       ├── ThreadContext
 │       ├── Kernel Stack
 │       └── AddressSpace
 │
 └── Interrupt Context
```

- **Un `ThreadContext` représente uniquement le contexte sauvegardable.**

- **Un `InterruptContext` représente l'état sauvegardé lors d'une interruption.**

- **Ne pas mélanger les deux.**

- Documenter quels registres sont :


  * caller-saved ;
  * callee-saved ;
  * sauvegardés par l'exception ;
  * sauvegardés par le scheduler ;
  * sauvegardés par le trampoline.---


<a id="smp-25"></a>

#### 3.4.25. Première commutation de thread

- Créer deux threads kernel statiques.

- Les placer dans la runqueue.

- Démarrer le scheduler.

- Vérifier :

  ```text
  Thread A
      ↓
  Thread B
      ↓
  Thread A
      ↓
  Thread B
  ```

- Ajouter un compteur par thread :

  ```cpp
  volatile / atomic execution_counter
  ```

- Vérifier que chaque thread progresse.

---


<a id="smp-26"></a>

#### 3.4.26. Première exécution multi-cœur

Une fois les CPU secondaires opérationnels :

- Créer au moins un thread par CPU.

- Vérifier que :

  ```text
  CPU0 → Thread0
  CPU1 → Thread1
  CPU2 → Thread2
  CPU3 → Thread3
  ```

- Afficher périodiquement :

  ```text
  [SMP] CPU 0 online
  [SMP] CPU 1 online
  [SMP] CPU 2 online
  [SMP] CPU 3 online

  [SCHED] CPU0 running Thread0
  [SCHED] CPU1 running Thread1
  [SCHED] CPU2 running Thread2
  [SCHED] CPU3 running Thread3
  ```

- Vérifier que le système reste stable sous interruptions simultanées.

---


<a id="smp-27"></a>

#### 3.4.27. Tests SMP obligatoires

Ajouter des tests dans la phase :

```cpp
aura::kernel::test::Phase::Smp
```

Le framework possède déjà une phase `Smp`, ce qui permet de conserver la même stratégie de tests embarqués que pour `Core`, `Pma`, `Vmm` et `Heap`.

Tests minimum :

- Détection du nombre de CPU.
- BSP correctement identifié.
- Tous les CPU secondaires démarrent.
- Chaque CPU possède un `CpuLocal` différent.
- `Cpu::Current()` retourne le bon CPU.
- Chaque CPU possède une pile distincte.
- Chaque CPU possède un Idle Thread.
- IPI CPU → CPU.
- IPI broadcast.
- IPI reschedule.
- Atomic increment concurrent.
- Spinlock concurrent.
- Création simultanée de threads.
- Exécution simultanée de threads.
- Commutation de contexte.
- Migration de thread.
- TLB shootdown.
- Arrêt propre d'un CPU secondaire.

---


<a id="smp-28"></a>

#### 3.4.28. Critère de validation du chapitre

> **L'environnement de test est en place, et la moitié du contrôle aussi.**
> `make test` émule quatre cœurs (`CPUS=4` par défaut) et vérifie depuis le [§3.4.2](#smp-2) que le noyau en *reconnaît
* bien quatre : une détection muette échoue désormais. Ce qu'il ne vérifie pas encore, c'est que les quatre passent effectivement **en ligne** — il n'existe aucun mécanisme de démarrage avant [§3.4.4](#smp-4). La seconde moitié du contrôle (`OnlineCount() == CPUS`) sera ajoutée avec lui ; d'ici là, un cœur secondaire qui refuserait de démarrer passerait encore inaperçu.

Le chapitre est considéré comme terminé lorsque le noyau démarre sous QEMU sur les trois architectures et affiche quelque chose de proche de :

```text
[SMP] processeurs detectes : 4 (4 demarrable(s))
      CPU 0   materiel 0x0         en ligne  (amorçage)
      CPU 1   materiel 0x1         hors ligne
      CPU 2   materiel 0x2         hors ligne
      CPU 3   materiel 0x3         hors ligne

[SMP] demarrage du CPU 1 ... OK
[SMP] demarrage du CPU 2 ... OK
[SMP] demarrage du CPU 3 ... OK

[SMP] cœurs en ligne : 4/4

[SCHED] scheduler initialized
[SCHED] CPU 0 -> idle
[SCHED] CPU 1 -> idle
[SCHED] CPU 2 -> idle
[SCHED] CPU 3 -> idle

[SCHED] thread 1 -> CPU 0
[SCHED] thread 2 -> CPU 1
[SCHED] thread 3 -> CPU 2
[SCHED] thread 4 -> CPU 3

[SMP] IPI test ............ OK
[SMP] atomic test .......... OK
[SMP] spinlock test ........ OK
[SMP] context switch ....... OK
```

Le kernel doit rester stable après plusieurs milliers de commutations et interruptions.

---


<a id="smp-29"></a>

#### 3.4.29. Ordre strict d'implémentation

Pour éviter de créer des dépendances circulaires, respecter cet ordre :

```text
1. CpuId
       ↓
2. CpuTopology
       ↓
3. CpuLocal (la structure)   ← voir la note (1/2)
       ↓
4. SmpBackend
       ↓
5. démarrage des CPU secondaires + registre per-CPU
       ↓
6. IPI
       ↓
7. TLB shootdown             ← voir la note (2/2)
       ↓
8. timer local
       ↓
9. préemption
       ↓
10. ThreadContext
       ↓
11. Thread
       ↓
12. Idle Thread
       ↓
13. Scheduler local
       ↓
14. context switch
       ↓
15. round-robin
       ↓
16. reschedule IPI
       ↓
17. migration
       ↓
18. load balancing
       ↓
19. SLUB / caches per-CPU
```

Ne pas implémenter le load balancing avant d'avoir une commutation de contexte fiable.

Ne pas implémenter le SLUB avant que `PerCpu` et le SMP fonctionnent correctement.

Ne pas implémenter le TLB shootdown avant que les IPI soient fiables — mais ne pas le repousser au-delà non plus.

> **Correction d'ordre (1/2) — la structure `CpuLocal` avant le démarrage.**
> Elle figurait initialement en cinquième position, *après
* le réveil des cœurs secondaires. C'est impossible : un cœur qui démarre a besoin d'une pile, et cette pile est un champ de son `CpuLocal` — le cœur d'amorçage doit donc l'avoir allouée et publiée **avant** d'émettre le SIPI ou l'appel PSCI. Seul le *registre
* per-CPU, qui rend `Cpu::Current()` constant, est armé par le trampoline : il accompagne le démarrage au lieu de le précéder. Les deux moitiés du [§3.4.8](#smp-8) ne se placent donc pas au même endroit de la séquence.

> **Correction d'ordre (2/2).** Le *shootdown
* figurait initialement en dix-huitième position, après la migration et l'équilibrage de charge. Ce n'est pas une optimisation de fin de parcours mais une **condition de correction**, effective à la seconde où le deuxième cœur démarre : dès lors que deux cœurs partagent l'espace d'adressage du noyau, toute modification de table non propagée laisse l'un d'eux traduire par une entrée périmée. Il vient donc immédiatement après les IPI, dont il est le premier client.

---


<a id="smp-30"></a>

#### 3.4.30. Architecture cible finale

L'infrastructure doit progressivement converger vers :

```text
                        Kernel
                          │
             ┌────────────┴────────────┐
             │                         │
          Scheduler                   VMM
             │                         │
     ┌───────┼───────┐            TLB Manager
     │       │       │                 │
   CPU0    CPU1    CPU2 ...            │
     │       │       │                 │
CpuLocal CpuLocal CpuLocal             │
     │       │       │                 │
     └───────┼───────┴─────────────────┘
             │
            IPI
             │
      ┌──────┼─────────┐
      │      │         │
    x86_64 AArch64 RISC-V64
      │      │         │
    APIC    GIC       SBI/HW
```

La règle architecturale reste :

```text
               GENERIC KERNEL
                     │
         ┌───────────┴───────────┐
         │                       │
    SMP abstraction          Scheduler
         │
         ▼
   SmpBackend concept
         │
   ┌─────┼──────┐
   │     │      │
  x86   ARM   RISC-V
   │     │      │
  APIC  GIC    SBI/HW
```

Le scheduler, les threads, les runqueues, les mécanismes de migration et les primitives de synchronisation ne doivent jamais dépendre directement de l'APIC, du GIC ou de la SBI.

---


<a id="smp-deps"></a>

#### 3.4.31. Dépendances avec les autres jalons

Le développement SMP doit également servir de fondation aux futures étapes du projet :

```text
Chapitre 6 — SMP
  │
  ├──→ SLUB / Per-CPU caches
  │
  ├──→ TLB Shootdown
  │
  ├──→ Scheduler
  │
  ├──→ Threading
  │
  ├──→ Ring 3 / EL0 / User mode
  │
  └──→ Processus

SMP
 │
 ├── Atomic
 ├── Spinlock
 ├── IPI
 ├── Timer
 ├── Thread Context
 └── Per-CPU
        │
        ▼
    Scheduler
        │
        ▼
    Multi-threading
        │
        ▼
    Multi-process
```

Le **STUB doit donc rester minimal** : son rôle est de transformer un CPU fraîchement réveillé en CPU capable d'entrer dans l'infrastructure générique du kernel. La politique d'exécution appartient ensuite au scheduler et non au STUB.

---


<a id="ch-numa"></a>

### 3.5. Conception du NUMA

Les cases à cocher correspondantes sont en [jalon 2 bis de la TODO list](#todo-numa).


<a id="numa-rôle"></a>

#### 3.5.1. Rôle et organisation

Le NUMA est un composant conçu pour optimiser la gestion de la mémoire sur les architectures multiprocesseurs. Son rôle principal est de minimiser la latence d'accès à la mémoire en attribuant systématiquement des pages physiques qui se trouvent physiquement au plus près du processeur effectuant la demande. Cela permet d'éviter les transferts de données coûteux entre les différents nœuds matériels de la machine.

**L'organisation de la mémoire NUMA**Pour rendre cette optimisation possible, le NUMA modélise l'espace physique selon une hiérarchie stricte :
```
[ Système Complet ]
       └── [ Nœud NUMA 0 ] (Processeur local + Barrettes RAM locales)
               └── [ Zone Mémoire ] (ZONE_DMA32, ZONE_NORMAL...)
                       └── [ Pages ] (Blocs de 4 Ko)
```

- **Nœud (Node)** : Implémenté sous forme de structure C++, un nœud correspond à une banque de mémoire (barrettes de RAM) qui est physiquement proche d'un groupe spécifique de cœurs CPU.
- **Zone** : À l'intérieur de chaque nœud, la mémoire est divisée en "zones" matérielles (par exemple, ZONE_DMA32, ZONE_NORMAL, ZONE_MOVABLE) pour répondre à des contraintes physiques précises.
- **Pages** : Le niveau le plus fin, divisant les zones en blocs de 4 Ko.


<a id="numa-interaction"></a>

#### 3.5.2. Interaction avec les autres systèmes de mémoire


L'allocateur NUMA n'agit pas de manière isolée ; il s'interpose lorsqu'un thread demande de la mémoire, que ce soit via une fonction comme kmalloc ou suite à un défaut de page.

Face à une requête, le gestionnaire de mémoire exécute la stratégie suivante :

- **Affinité locale (Local Node First)** : L'allocateur essaie d'abord de fournir une page issue du nœud local, c'est-à-dire celui sur lequel le thread est actuellement en train de s'exécuter.

- **Liste de secours (Fallback List)** : Si le nœud local est totalement saturé, le système ne panique pas. Il consulte une liste de priorités (node_zone-lists) pour emprunter une page à un nœud voisin. Cette action permet au système de continuer à fonctionner, mais au prix d'une latence d'accès plus élevée. 


<a id="numa-politiques"></a>

#### 3.5.3. Les politiques de mémoire


Pour offrir plus de flexibilité aux processus ou aux utilisateurs, le noyau prévoit des appels système (comme SetMemPolicy) permettant de modifier le comportement standard de l'allocateur.

Quatre politiques majeures sont prévues pour régir la distribution des pages :
- **MPOL_DEFAULT** : C'est le comportement de base, avec une allocation stricte sur le nœud local au CPU qui effectue l'appel.
- **MPOL_BIND** : Cette politique restreint l'allocation de la mémoire de manière stricte à un sous-ensemble défini de nœuds NUMA.
- **MPOL_INTERLEAVE** : Pour répartir la bande passante, cette politique alloue les pages de façon circulaire (Round-Robin) à travers plusieurs nœuds.
- **MPOL_PREFERRED** : Le système tente d'allouer la mémoire sur un nœud choisi spécifiquement, mais s'autorise à basculer sur d'autres nœuds sans bloquer l'exécution en cas de pénurie de mémoire.


<a id="numa-étapes"></a>

#### 3.5.4. Ce que chaque étape recouvre

> **Où placer ce jalon.** La *structure
* (nœuds, zones par nœud, table de correspondance) ne dépend que du jalon 2 et peut être bâtie ici. La *politique*, elle, n'a aucun effet observable sur un seul cœur : « le nœud local » n'à de ens que si plusieurs cœurs s'exécutent sur des nœuds différents. Les étapes 1 à 7 sont donc réalisables immédiatement ; les étapes 8 à 11 ne se valident qu'après le SMP du [§3.4](#ch-smp), et l'entrelacement (étape 9) réclame en plus les données per-CPU du [§3.4.8](#smp-8). Écrire la politique avant d'avoir de quoi la mesurer reviendrait à la déclarer correcte sans preuve.

- **1. Sources firmware** — la topologie ne se devine pas, elle se lit : la table `SRAT` de l'ACPI sur x86_64 (affinité mémoire *et
* affinité des APIC ID), les propriétés `numa-node-id` du Device Tree sur AArch64 et RISC-V. Le lecteur ACPI existe déjà (`arch/x86_64/acpi.cpp`, écrit pour la MADT) : il ne lui manque qu'une signature de table à reconnaître.

- **2. Distances entre nœuds** — `SLIT` sur x86_64,  `numa-distance-map-v1` sur Device Tree. Sans elles, la liste de secours ne serait qu'un ordre arbitraire ; le nœud le plus proche n'est pas le suivant dans la numérotation.

- **3. Extension de `BootInfo`** — une liste de plages `(base, longueur, nœud)` et l'affinité de chaque processeur, normalisées comme le sont déjà la carte mémoire et la liste des cœurs. Le cœur du noyau ne doit jamais savoir si l'information vient d'une table ACPI ou d'un arbre de périphériques.

- **4. Type fort `NodeId`** — même raisonnement que pour `CpuId` : les
  identifiants de proximité du firmware ne sont ni denses ni ordonnés, et servir d'indice de tableau n'est pas leur rôle. Une machine sans NUMA déclare **un** nœud couvrant toute la RAM : le reste du noyau n'a alors qu'un seul chemin de code à suivre, et le cas dégénéré n'est pas un cas particulier.

- **5. `NumaTopology`** (`memory/pma/numa.hpp`) — la table des nœuds et de leurs plages, plus la traduction adresse physique → `NodeId`. `CpuLocal` gagne en regard son nœud de rattachement.

- **6. Zones par nœud** — `PhysicalMemoryManager` détient aujourd'hui `m_zones[ZONE_COUNT]` ; il devra détenir `m_nodes[N].zones [ZONE_COUNT]`. Le cas à un seul nœud doit rester **exactement** aussi rapide qu'aujourd'hui : une machine de bureau ne doit pas payer l'abstraction d'une machine à quatre sockets.

- **7. Retrouver le nœud d'une trame** — `PageMetadata` fait seize octets, vérifiés par un `static_assert`, et n'a pas de champ libre. Le nœud se déduira donc de l'adresse physique, par la table des plages — exactement comme la zone l'est déjà lors d'un `FreePage`. Élargir la métadonnée coûterait de la RAM proportionnellement à la RAM décrite, pour une information qui se recalcule.

- **8. Contrainte d'allocation** — `PhysicalAllocationConstraints` accueille un nœud souhaité et une politique. La valeur par défaut reste le comportement actuel, faute de quoi tout le code déjà écrit changerait de sens en silence.

- **9. Politiques** — `MPOL_DEFAULT`, `MPOL_BIND`, `MPOL_INTERLEAVE`, `MPOL_PREFERRED`. L'entrelacement a besoin d'un compteur tournant : le placer en per-CPU, jamais en global — un compteur partagé transformerait chaque allocation en point de contention entre tous les cœurs.

- **10. Liste de secours** — un ordre de repli **par nœud**, trié par distance croissante et non par numéro. Une allocation ne doit jamais échouer parce que le nœud local est plein : elle doit devenir plus lente, et le dire.

- **11. Statistiques par nœud** — allocations locales contre allocations distantes. C'est la seule façon de savoir si la politique fonctionne réellement : un système NUMA mal configuré donne exactement les mêmes réponses qu'un système bien configuré, seulement plus lentement.

- **12. Environnement de test** — QEMU sait émuler plusieurs nœuds (`-numa node,...`), à vérifier machine par machine. Sans cela, toutes les cibles de test tournent sur un nœud unique et pas une ligne de ce jalon n'est réellement exercée. Une variable de Makefile, sur le modèle de `CPUS`, avec l'ancien comportement conservé par défaut.

- **13. Tests** — phase `Pma` : traduction adresse → nœud aux frontières de plages, préférence locale respectée, repli déclenché sur nœud saturé, ordre de repli conforme aux distances, entrelacement équitable, et machine à nœud unique inchangée.

- **14. Documentation** — [§3.3](#modules) : rôle, invariants, propriété de la mémoire, garanties SMP et différences entre les trois sources firmware.

---


<a id="ch-fs"></a>

### 3.6. Conception du système de fichiers

Les cases à cocher correspondantes sont au [jalon 7](#todo-fs).

Ce chapitre est placé auprès du sous-système mémoire, et non ailleurs, parce que le premier système de fichiers d'AuraOS n'a pas de support de stockage : un tmpfs **est** de la mémoire. Ses fichiers sont des trames prises au gestionnaire physique, sa capacité est celle de la RAM, et le projeter en mémoire ne copie rien. La frontière habituelle entre « le disque » et « la mémoire » n'existe pas ici, et c'est précisément ce qui rend ce premier pilote simple à écrire et instructif à concevoir.

<a id="fs-pourquoi"></a>

#### 3.6.1. Ce que cela débloque

Trois choses attendent un système de fichiers, et chacune a déjà sa branche écrite qui refuse explicitement :

| Ce qui attend | Où | Comment il refuse aujourd'hui |
| --- | --- | --- |
| `BackingKind::File` | [§3.3.9](#mod-vmm) | `MemoryError::NotSupported` |
| Le périphérique d'échange | [§3.3.11](#mod-jalon6) | `NoSwap`, qui refuse franchement |
| Dix-sept commandes du shell | [§4](#ch-userland) | fichiers de commandes vides |

Ce n'est pas une coïncidence : à chaque fois qu'un jalon précédent a rencontré le besoin d'un fichier, la branche a été écrite et fermée plutôt qu'omise. Le jalon 7 consiste largement à les ouvrir.

<a id="fs-couches"></a>

#### 3.6.2. L'architecture modulaire

Quatre couches, et une règle par frontière :

```text
        Userland — commandes file.*, directory.*, disk.*
                              │  chemins et descripteurs
        ──────────────────────┼──────────────────────────
                VFS  ─ table de montage, résolution de chemin
                              │  contrat FileSystem
        ──────────────────────┼──────────────────────────
     tmpfs        devfs        (plus tard : un pilote persistant)
                              │  trames, blocs
        ──────────────────────┼──────────────────────────
        Gestionnaire de mémoire physique      Pilote de bloc
```

- **Le VFS ne connaît aucun pilote.** Il ne manipule que le contrat
  `FileSystem` et les `Inode` qu'il rend.
- **Un pilote ne connaît pas la table de montage.** Il ne voit que sa propre racine ; c'est le VFS qui traverse les points de montage. Un pilote qui résoudrait lui-même un chemin absolu se retrouverait à devoir connaître les autres.
- **Le userland ne connaît que la façade.** Aucune commande ne nomme un pilote.

**C'est le premier endroit du noyau où `virtual` se justifie.** Partoutailleurs — `HardwarePaging`, `PhysicalAllocator`, `PageSource`, `SwapBackend`, `IommuBackend` — le choix est connu à la compilation, et un Concept C++20 le résout sans la moindre indirection. Ici il ne l'est pas : l'ensemble des systèmes de fichiers montés se constitue à l'exécution, et rien ne dit à la compilation ce qui sera monté sur `/tmp`. Une table virtuelle est la réponse exacte à ce problème, et refuser d'en écrire une par principe reviendrait à la réimplémenter à la main, en moins sûr.
> Le noyau compile avec `-fno-rtti` : `virtual` fonctionne, `dynamic_cast` et `typeid` non. Un pilote ne peut donc pas être interrogé sur son type — ce qui tombe bien, puisque personne ne doit avoir à le faire.

**Ajouter un pilote doit être une déclaration.** Le noyau a déjà deux registres qui fonctionnent ainsi — les tests ([§3.3.15](#mod-test)) et les commandes du shell — et le troisième doit suivre le même principe : une macro d'enregistrement, aucune modification du VFS.<a id="fs-vfs"></a>

#### 3.6.3. Le VFS : chemins, inodes, montages

**Les chemins ne s'allouent pas.** Une résolution de chemin se produit à chaque ouverture, et peut survenir dans un contexte où l'allocation est interdite ou risquée. `PathView` découpe une chaîne existante en composants, sans copie ; la profondeur maximale est fixe et la traversée s'arrête proprement au-delà. Le `.` est ignoré, le `..` remonte, et un `..` à la racine reste à la racine — sans quoi un chemin fabriqué permettrait de sortir d'un montage.**L'inode est l'objet, le chemin n'est qu'un nom.** Deux chemins peuvent désigner le même inode ; c'est ce qui rendra les liens possibles. Le compteur de références de l'inode décide de sa destruction, exactement comme celui d'une trame décide de son recyclage — le même raisonnement que le [§3.3.6](#mod-pma), appliqué un étage plus haut.**La table de montage est la seule à savoir où passe une frontière.** Résoudre `/tmp/a/b` consiste à trouver le montage le plus spécifique qui préfixe le chemin, puis à confier le reste au pilote correspondant. Le pilote reçoit `a/b`, relatif à sa racine, et ne saura jamais qu'il est monté sur `/tmp`.**Les descripteurs appartiennent à une tâche**, pas au VFS. Tant qu'il n'y a pas de tâches ([§3.4](#ch-smp)), il n'y a pas de table de descripteurs : le VFS rend directement un objet `File`. C'est une limitation assumée et non un oubli — la table viendra avec ce qu'elle indexe.<a id="fs-tmpfs"></a>

#### 3.6.4. Le tmpfs et le gestionnaire de mémoire

C'est ici que le système de fichiers cesse d'être une abstraction et devient un consommateur de mémoire physique.

**Le contenu d'un fichier est une liste de trames.** Une par page, prises à l'ordre zéro, **jamais contiguës** : un fichier n'a aucun besoin de contiguïté, et l'exiger ferait échouer toute écriture dès que la mémoire se fragmente. C'est le même choix que `PopulateAnonymous` au [§3.3.9](#mod-vmm), pour la même raison.**La lecture et l'écriture passent par la projection directe.** Le noyau mappe la RAM à l'identique ; atteindre la trame d'un fichier ne demande donc aucune projection temporaire, seulement un `DirectPointer`. C'est ce qui rend un tmpfs si peu coûteux à écrire dans ce noyau — et ce qui cessera d'être vrai le jour où un pilote persistant devra faire de vraies entrées-sorties.**Projeter un fichier tmpfs ne copie rien.** C'est le point le plus intéressant du jalon. Pour un système de fichiers ordinaire, `mmap` suppose un cache de pages : on lit le disque dans des trames, et on mappe ces trames. Pour un tmpfs, le cache de pages **est** le fichier : il n'y a rien à lire, rien à copier, rien à réécrire.Une faute sur une zone `BackingKind::File` se résout donc ainsi :

```text
faute à l'adresse A
      ↓
la VMA dit : fichier F, décalage (A − début de la zone)
      ↓
F rend la trame de ce décalage          ← pour un tmpfs : elle existe déjà
      ↓
Acquire sur la trame, puis mappage
```

`Acquire` n'est pas un détail : la trame appartient au fichier **et** à l'espace d'adressage. Le compteur de références du [jalon 2](#todo-jalon2) est exactement ce qui permet aux deux de la lâcher dans n'importe quel ordre. Une projection privée hérite en plus du Copy-on-Write du [§3.3.11](#mod-jalon6) : écrire dans la copie privée d'un fichier duplique la page sans toucher au fichier.

**Un tmpfs doit avoir un quota, et ce n'est pas négociable.** Ses pages ne sont pas évinçables — il n'y a nulle part où les évincer, et les écrire dans un fichier de ce même tmpfs serait circulaire. Un tmpfs sans limite laisse donc une seule commande de copie épuiser toute la RAM, et la machine meurt sur une allocation qui n'a rien à voir. La limite est fixée au montage, comptée en trames, et une écriture qui la dépasse échoue proprement.> C'est la différence de fond avec un système de fichiers sur disque : celui-ci peut rendre ses pages de cache sous pression mémoire, un tmpfs non. Ses pages se comportent comme des pages `Pinned` — le drapeau existe déjà dans `PageMetadata`, posé pour les cibles de DMA en cours, et il désigne exactement la même propriété.

**Ce que le tmpfs ne stocke pas dans les métadonnées de trame.** `PageMetadata` fait seize octets verrouillés par un `static_assert`, et n'à de place ni pour un inode ni pour un décalage. La correspondance page → fichier vit donc dans le fichier, jamais dans la trame — troisième fois que cette contrainte oriente une conception, après la zone et le nœud NUMA.**Une limite des types de la bibliothèque.** `lib::Vector` et `lib::String` allouent par `new` et ne rapportent pas l'échec : sur épuisement mémoire, elles n'ont aucun moyen de le dire. Les chemins du VFS qui doivent échouer proprement — toute écriture, toute création — ne peuvent donc pas s'appuyer dessus en l'état. Soit ces types reçoivent une variante faillible rendant un `Result`, soit le tmpfs gère ses tableaux lui-même. Le choix est à faire avant d'écrire la première ligne, pas après.<a id="fs-kinds"></a>

#### 3.6.5. Les six formes d'un nœud, et ce qu'elles coûtent

`NodeKind` en déclare six. Trois sont écrites, trois attendent — et l'écart n'est
pas le même pour toutes.

| Forme | État | Ce qui la bloque |
| --- | --- | --- |
| `File`, `Directory` | écrites | — |
| `SymLink` | **écrite** | — |
| `Device` | déclarée | le [jalon 8](#todo-jalon8) |
| `Pipe` | déclarée | un ordonnanceur : sans lui, pas de lecture bloquante |
| `Socket` | déclarée | des processus, donc le [jalon 9](#todo-jalon9) |

##### Pourquoi le lien symbolique valait d'être écrit tout de suite

Le [jalon 8](#todo-jalon8) énumérera des nœuds **physiques bruts** :
`/dev/pci0_dev3_fn0`, `/dev/blk_ahci0_port2`. Le userland, lui, veut des noms stables et lisibles : `/dev/disk0`, `/dev/input/mouse0`. Sans lien symbolique, il n'y a que deux issues, et les deux sont mauvaises :

- **dupliquer l'inode** — deux objets pour un seul périphérique, donc deux curseurs, deux compteurs de références, et la certitude qu'ils divergeront ;
- **enregistrer le pilote sous plusieurs noms** — l'unicité de l'instance disparaît, et plus rien ne dit quel nom est le vrai.

Le lien résout cela en ne stockant qu'une chaîne, résolue de façon transparente par `Vfs::Resolve`. **Une** instance de `Device`, autant de noms qu'on veut.

##### Trois pièges, et ce que les tests en font

- **La boucle.** Deux liens qui se désignent l'un l'autre feraient tourner la résolution indéfiniment, **dans le noyau, verrou tenu**. C'est la toute première chose qu'un lien rend possible. La traversée est donc plafonnée à `MAX_SYMLINK_HOPS`, et un test construit exprès `/boucle_a → /boucle_b → /boucle_a` ainsi qu'un lien qui se désigne lui-même.
- **`stat` contre `lstat`.** `Vfs::Resolve` prend un paramètre `follow_final`, et `Remove` ne suit **jamais** le lien final. Sans cette distinction, effacer `/dev/disk0` effacerait le disque. Un test le vérifie explicitement.
- **La cible relative.** Un lien dont la cible ne commence pas par `/` se résout depuis le répertoire qui le contient, jamais depuis la racine.

Une cible peut ne désigner personne : c'est légal à la création — la cible n'a pas à exister — et l'échec survient à la traversée. C'est ce qui permettra au `DeviceManager` de préparer les noms avant que les pilotes ne soient chargés.

##### Ce que le stockage a appris au tmpfs

Un lien porte une donnée que les autres nœuds n'ont pas : sa cible. L'ajouter en troisième champ aurait fait payer `MAX_PATH` octets à chaque répertoire — or un `TmpfsNode` portait déjà le tableau de trames d'un fichier, **huit kilo-octets**, même pour un répertoire vide. Les trois formes s'excluant, elles sont maintenant réunies dans une union :

```text
avant : pages[1024] + entries[32] + (cible)   ≈ 10,5 Kio par nœud
après : union { pages[1024] | entries[32] | cible }  ≈ 8 Kio, et la cible gratuite
```

Les trois membres sont trivialement destructibles : l'union n'exige donc ni construction ni destruction explicite. Un `/dev` un peu fourni aurait payé cette étourderie en centaines de kilo-octets.

##### `Pipe` et `Socket` : ce qu'il faut savoir avant de les écrire

Les deux servent au [jalon 9](#todo-jalon9), et pour deux usages distincts : un tube pour la livraison d'interruptions du noyau vers un pilote isolé — flux asynchrone à sens unique — et une socket locale pour le dialogue bidirectionnel avec le `DeviceManager`.

Deux remarques que la conception doit intégrer :

- **Une lecture bloquante suppose quelque chose sur quoi bloquer.** Sans ordonnanceur, un `Read` sur un tube ne peut que rendre la main immédiatement. Un tube écrit avant le [§3.4](#ch-smp) serait donc un tampon circulaire interrogé en boucle — utilisable, mais il faut le nommer ainsi plutôt que de croire l'IPC acquise.
- **Un tube d'interruptions ne doit pas empiler.** Un pilote lent ferait croître la file sans fin, et surtout : savoir qu'il y a eu trois interruptions depuis la dernière lecture n'apporte rien — il faut savoir qu'il y en a eu **au moins une**. La bonne structure est un compteur qui sature, pas une file de messages. C'est une différence de fond avec un tube ordinaire, et elle décide du comportement sous charge.

---


<a id="fs-livre"></a>

#### 3.6.6. Ce qui est écrit, et ce que les tests ont montré

**L'état.** Le socle et le tmpfs sont écrits, `/` est monté au démarrage, et la projection d'un fichier en mémoire fonctionne. Onze tests le vérifient — quatre en phase `Core` pour les chemins, qui ne dépendent de rien, et sept en phase `Late`. Restent le registre de pilotes (inutile avec un seul pilote), les descripteurs par tâche (suspendus au SMP) et l'échange sur fichier.**`virtual` a fait sa première apparition dans le noyau.** `Inode` et`FileSystem` sont des classes abstraites, et c'est le premier endroit où cela se justifie : l'ensemble des systèmes de fichiers montés se constitue à l'exécution. Le noyau compile avec `-fno-rtti`, donc `dynamic_cast` reste hors d'atteinte — ce qui n'a jamais été nécessaire.
**Le contrat de projection appartient au sous-système mémoire.** `PageProvider` est déclaré dans `memory/vmm/page_provider.hpp` et implémenté par `TmpfsNode`. Si le sous-système mémoire avait inclus `fs/`, la dépendance serait allée dans le mauvais sens : il est en dessous du système de fichiers, pas au-dessus. C'est la même inversion que `PageSource` ou `SwapBackend`, à ceci près que le choix est ici résolu à l'exécution.**Projeter un fichier tmpfs ne copie vraiment rien.** Le test le mesure : après `Map`, aucune trame de contenu n'a été allouée, la traduction de la page projetée et la trame du fichier sont **la même adresse physique**, et le compteur de références vaut deux — le fichier et l'espace d'adressage. Le démappage rend la référence sans effacer le fichier.**Ce que la conception avait prévu, et qui s'est confirmé :**- **Les conteneurs infaillibles sont inutilisables ici.** `lib::Vector` et `lib::String` arrêtent le noyau quand le tas est épuisé ; un système de fichiers doit rapporter « plus de place ». Tout le pilote emploie donc des structures de taille fixe, et `malloc` dont l'échec est vérifié. La limite du contrat, écrite au [§3.3.4](#mod-lib-infaillible), s'est révélée exactement où elle était annoncée.
- **Le nom d'une entrée doit être copié.** Une `StringView` sur le chemin de l'appelant survivrait quelques instructions à peine ; l'entrée de répertoire, elle, vit aussi longtemps que le fichier.
- **Le quota se paie à la cinquième page.** Le test crée un tmpfs de quatre trames, en écrit quatre, et vérifie que la cinquième est refusée par
  `NoSpace` — pas par une machine qui meurt.

**Un fichier supprimé reste lisible tant qu'il est ouvert.** Le compteur de références de l'inode et le compteur de liens sont deux choses distinctes : `Unlink` retire le nom, la destruction n'a lieu qu'au départ du dernierdétenteur. C'est le comportement de tout système Unix, et il tombe directement du même raisonnement que le recyclage d'une trame.
---


<a id="fs-ordre"></a>

#### 3.6.7. Ordre d'implémentation

```text
1. Chemins           ← rien ne dépend d'autre chose
      ↓
2. Inodes  →  3. Contrat FileSystem  →  4. Registre
      ↓
5. Table de montage
      ↓
6. Fichiers ouverts  →  7. Façade VFS
      ↓
8-9. tmpfs  →  10. Quota  →  11. Montage de /
      ↓
12. BackingKind::File        13. SwapBackend sur fichier
      ↓
14. Tests
      ↓
15. Descripteurs par tâche   ← attend les fils du §3.4
```

Deux règles d'ordre méritent d'être dites, parce que les enfreindre coûte cher :

- **Le quota avant le montage de `/`.** Monter une racine tmpfs sans limite, c'est donner au premier test un peu gourmand le pouvoir d'épuiser la RAM — et le diagnostic pointera n'importe où ailleurs.
- **`BackingKind::File` après le tmpfs, jamais avant.** La projection a besoin d'un fichier qui sache rendre la trame d'un décalage ; l'écrire contre une interface que personne n'implémente encore reviendrait à la deviner.

---


<a id="ch-devices"></a>

### 3.7. Conception du modèle de périphériques

Les cases à cocher correspondantes sont en [§1.1.7](#todo-devices) pour le noyau, en [§1.2](#todo-userland) pour le userland.

Ce chapitre confronte une architecture cible — un noyau sans pilote, des pilotes isolés en espace utilisateur, à la manière de Fuchsia ou de Minix — à ce qu'AuraOS contient réellement aujourd'hui. La cible est la bonne ; l'ordre pour l'atteindre ne l'est pas nécessairement.

<a id="dev-état"></a>

#### 3.7.1. Le point de départ : chaque pilote fait sa loi

| Ce qui existe | Où | Ce qu'il a en commun avec les autres |
| --- | --- | --- |
| PIC 8259A, PIT 8254 | `arch/x86_64/` | rien |
| GICv2, Generic Timer | `arch/aarch64/` | rien |
| PLIC, minuterie SBI | `arch/riscv64/` | rien |
| VGA, UART 16550, PL011 | `arch
/*/
console.cpp` | rien |

Six pilotes, aucune abstraction partagée. Ce n'est pas un défaut de conception : tant qu'ils se comptent sur une main et qu'aucun n'est énumérable, une abstraction commune n'aurait rien à factoriser. Cela cesse d'être vrai au premier bus PCI.

**Ce qui, en revanche, existe déjà et sert directement :**| Brique | Ce qu'elle apporte au modèle |
| --- | --- |
| `aura::kernel::DeviceTree` | l'énumération des périphériques de plateforme sur ARM et RISC-V — le « scan » du bus, déjà écrit |
| `arch/x86_64/acpi.cpp` | la même chose sur x86_64, le lecteur de tables étant en place |
| `HAL::IO` | ports contre MMIO, ce que l'espace de configuration PCI exige sur x86 |
| `MmioRegion`, `Register<T>` | l'accès typé aux registres d'un périphérique |
| `DmaBuffer` | les trois adresses d'un tampon, et la discipline de cache |
| `Inode`, `FileSystem` | de quoi écrire un devfs **sans un seul mécanisme nouveau** |
| `PageProvider` | de quoi projeter un framebuffer par le chemin du jalon 7 |

Le côté noyau du modèle est donc bien plus proche qu'il n'y paraît. Le côté userland, lui, est à quatre jalons de distance.

<a id="dev-modèle"></a>

#### 3.7.2. Le modèle unifié : trois abstractions

```text
        Bus  ──Scan()──>  Device  <──Bind()──  Driver
         │                  │                    │
    PCI, USB, I2C,     l'instance          la logique d'une
    plateforme         détectée et ses     famille de matériel
                       ressources brutes
```

- **`Bus`** représente un protocole d'énumération. Son seul rôle est de trouver du matériel et de le déclarer.
- **`Device`** est l'instance : ses plages MMIO, ses lignes d'interruption, ses ports, son identité. Elle ne sait rien faire — elle décrit.
- **`Driver`** porte la logique. `Match(Device&)` dit s'il reconnaît le
  matériel, `Bind(Device&)` s'en saisit.

Le `DriverManager` tient les deux listes et les marie. C'est le seul point où l'appariement a lieu, et c'est ce qui empêche un pilote de s'attribuer un périphérique dans son coin.

**`virtual` est ici le bon outil, pour la deuxième fois.** L'ensemble des piloteschargés se constitue à l'exécution, exactement comme celui des systèmes de fichiers montés — et pour la même raison, une table virtuelle est la réponse juste. Le raisonnement est celui du [§3.6.2](#fs-couches), et le contre-exemple reste `HardwarePaging` : là où le choix est connu à la compilation, un Concept le résout sans indirection.
> **Une nuance sur l'appariement.** Boucler sur tous les pilotes pour chaque périphérique est en O(pilotes × périphériques). C'est sans conséquence à l'échelle d'AuraOS, et il vaut mieux le dire que de bâtir un index dont personne n'a encore besoin.

<a id="dev-devfs"></a>

#### 3.7.3. Exposer les périphériques en fichiers : presque rien à écrire

C'est le point où le [jalon 7](#todo-fs) paie ce qu'il a coûté. Un devfs n'est pas un mécanisme nouveau — c'est un second pilote de système de fichiers :

| Ce qu'un devfs demande | État |
| --- | --- |
| Un `FileSystem` abstrait | écrit |
| Un `Inode` abstrait, `Read`/`Write` virtuels | écrit |
| `NodeKind::Device` | déjà dans l'énumération |
| Un montage sur `/dev` | la table de montage le fait |
| La projection d'un périphérique | `PageProvider`, écrit |

Un nœud de périphérique est donc un `Inode` dont `Read` et `Write` appellent le pilote. Rien d'autre. Un framebuffer qui implémente `PageProvider` se projette par le chemin déjà éprouvé au [§3.6.6](#fs-livre), sans une ligne de plus dans le sous-système mémoire.

**Et le shell y gagne davantage qu'un affichage.** `device.list` devient un parcours de répertoire, `device.info` une lecture de fichier. Aucun appel système dédié, aucune interface spéciale : c'est exactement ce que « tout est fichier » achète, et cela se vérifie ici sur du code déjà écrit.**Le chaînage complet** vaut d'être vu d'un coup :```text
Bus → Device → Driver → BlockDevice → système de fichiers persistant
                                              ↓
                                    SwapBackend sur fichier
                                              ↓
                              l'éviction du jalon 6 devient réelle
```

Le `NoSwap` du [§3.3.11](#mod-jalon6) et le support de fichier persistant attendent tous deux, au bout de cette chaîne, un pilote de bloc.

<a id="dev-interfaces"></a>

#### 3.7.4. La ségrégation d'interfaces, et ce que les signatures doivent corriger

Le modèle sépare `Device` — l'abstraction matérielle pure — des interfaces spécialisées qu'un pilote implémente **quand elles ont un sens** :

```text
                    Device            identité, ressources brutes
                   /   |   \
        BlockDevice  CharDevice   (ni l'un ni l'autre)
        secteurs     flux d'octets       │
                                    PageProvider
                                    un framebuffer se projette,
                                    il ne se lit pas octet par octet
```

C'est le bon découpage, et il vaut mieux que l'alternative — un `Device` unique avec des méthodes que la plupart des pilotes refuseraient. Un framebuffer n'implémentant que `PageProvider` valide au passage le contrat écrit au [jalon 7](#todo-fs) : il n'aura besoin d'aucun nouveau mécanisme pour être projeté.

Quatre points sur les signatures, à trancher **avant** d'écrire la première :

**1. L'erreur d'un périphérique n'est pas une erreur de mémoire.** Un`MemoryResult` obligerait l'appelant d'un `ReadBlocks` à interpréter`MemoryError::OutOfMemory` pour un secteur illisible. C'est exactement pour cela que le [jalon 7](#todo-fs) a introduit `FsError` plutôt que de réutiliser `MemoryError` : un domaine, un type d'erreur. Il faudra un `DeviceError`, avec au minimum le secteur hors bornes, le périphérique absent et l'échec matériel.

**2. `Ref<T>` ne se met pas sur un tableau.** `RefMut<std::uint8_t[]>` ne compile pas — vérification faite : l'instanciation échoue sur *« function returning an array »*, `Ref` étant conçu pour une référence à un objet unique. Il manque un type de vue — pointeur et longueur, borné — que `lib/` n'a pas encore : `lib::Buffer` est un tampon de pool à capacité fixe, pas une vue sur la mémoire d'autrui. Un `lib::Span<T>` d'une quarantaine de lignes est le préalable, et il servira bien au-delà des périphériques.**3. Imposer un `DmaBuffer` à tnœudériphérique de bloc est trop contraignant.**Un disque en mode PIO, un disqunœudtuel en RAM ou un pilote de test n'ont aucun DMA à programmer, et devoir en fabriquer un pour les servir serait absurde. Le contrat doit porter une vue mémoire ; c'est au pilote de décider s'il la fait traverser par un `DmaBuffer`. Le [jalon 5](#todo-jalon5) lui en donne déjà les moyens, avec les trois adresses et la discipline de cache.nœud
**4. Un numéro de secteur mérite `std::uint64_t`.** Tout le sous-système mémoire emploie des largeurs explicites ; `size_t` conviendrait sur ces trois architectures, mais rien dans la signature ne le dirait, et un disque de plus de deux téra-octets en secteurs de 512 octets est déjà au-delà de 32 bits.##### Le nœud de devfs, et l'accès non aligné

Le `DriverManager` créera dans `/dev` un inode portant un pointeur vers
l'interface du périphérique. Le reste suit :

- **`CharDevice`** — `DevFsInode::Read` appelle directement `CharDevice::Read` : un flux d'octets se lit comme un fichier, il n'y a rien à adapter.
- **`BlockDevice`** — un inode manipule des octets et un curseur, un périphérique de bloc des secteurs entiers. Les deux ne coïncident pas.

Pour ce second cas, **refuser franchement les accès non alignés** est le bon premier choix. Aligner à la volée demanderait de lire le secteur, d'y modifier quelques octets, de le réécrire — c'est-à-dire un cache de pages, qui n'existe pas. L'écrire à moitié dans le nœud de devfs le rendrait invisible et
irremplaçable.

> Et le cache de pages a déjà son point d'accroche : `PageProvider` est exactement l'interface qu'il exposerait. Le jour où il existera, l'accès octet par octet à un périphérique de bloc deviendra naturel — et le devfs n'aura pas à changer.


<a id="dev-noyau-minimal"></a>

#### 3.7.5. « Un noyau sans pilote » : la formulation exacte

L'idée d'un noyau ne contenant aucun pilote demande une correction, et Fuchsia la fait aussi. **Trois pilotes ne peuvent pas sortir du noyau :**

- **Le contrôleur d'interruptions.** C'est lui qui rend les interruptions livrables ; un processus ne peut pas s'occuper de ce qui le réveille.
- **La minuterie.** Sans elle, pas de préemption, donc pas d'ordonnanceur, donc pas de processus pour héberger un pilote.
- **La console de diagnostic.** Une panique doit s'afficher, y compris surtout lorque le userland ne répond plus.

La formulation juste n'est donc pas « aucun pilote dans le noyau » mais **aucun pilote de *périphérique*** : ce qui précède le userland et ce dont le noyau dépend pour exister y reste. Le reste — stockage, réseau, USB, graphique — sort.

C'est aussi ce qui rend le [jalon 8](#todo-jalon8) utile même si le
[jalon 9](#todo-jalon9) aboutit : les pilotes restés dans le noyau ont besoin d'un modèle commun, et les pilotes sortis ont besoin d'un `Device` à recevoir.

<a id="dev-isolation"></a>

#### 3.7.6. L'isolation d'un pilote utilisateur dépend d'une IOMMU

C'est la confrontation la plus importante de ce chapitre, et elle se découvre mal une fois le travail engagé.

Sortir un pilote du noyau le prive de l'accès direct à la mémoire — mais **pas son périphérique**. Un contrôleur DMA programmé avec une adresse physique arbitraire écrit à cette adresse, sans que le processeur ni la MMU n'aient leur mot à dire. Un pilote utilisateur qui peut programmer un contrôleur DMA peut donc écrire dans le noyau, dans un autre processus, n'importe où.

> **Sans IOMMU, l'isolation d'un pilote à DMA est un décor.** Le processus est isolé, son périphérique ne l'est pas — et c'est le périphérique qui écrit.

AuraOS a l'abstraction depuis le [jalon 5](#todo-jalon5) : `IommuBackend` est un Concept, et `NoIommu` sa seule implémentation, à traduction identité. La `DeviceAddress` distincte de la `PhysicalAddress` a précisément été introduite pour ce jour-là. Il reste à écrire un vrai backend — VT-d ou AMD-Vi sur x86_64, SMMU sur AArch64 — et c'est un travail comparable à un backend de pagination.

Trois conséquences pratiques :

1. **Le premier pilote isolé doit être sans DMA.** Un périphérique piloté par registres seuls prouve la chaîne complète — capacités, MMIO utilisateur, livraison d'interruption, IPC — sans reposer sur une garantie absente.
2. **Un pilote à DMA reste dans le noyau** tant qu'il n'y a pas d'IOMMU. L'y laisser est honnête ; le sortir donnerait l'illusion d'une isolation.
3. **La capacité doit couvrir le DMA**, pas seulement le MMIO et l'IRQ : donner à un processus le droit de programmer un contrôleur, c'est lui donner la mémoire physique entière tant que rien ne s'interpose.

<a id="dev-ordre"></a>

#### 3.7.7. L'ordre, et pourquoi il n'est pas celui de la cible

La cible est un noyau sans pilote de périphérique. Le premier pas ne l'est pas.

```text
Aujourd'hui          Jalon 8                    Jalon 9
─────────────        ──────────────────         ──────────────────
six pilotes    →     modèle unifié        →     pilotes isolés
câblés en dur        dans le noyau              en espace utilisateur
                     + devfs                    + DeviceManager
                     ↑                          ↑
                     rien de neuf               Ring 3, appels système,
                     n'est requis               processus, IPC, capacités,
                                                IOMMU
```

**Pourquoi commencer par le modèle en noyau, alors que la cible est ailleurs :**- Il ne demande **aucune machinerie de privilège** : il est réalisable avec ce qui existe aujourd'hui.
- Il produit immédiatement `/dev`, donc les commandes `device.*` du shell.
- Il produit `BlockDevice`, donc le système de fichiers persistant, donc l'éviction du [jalon 6](#todo-jalon6).
- Le travail n'est pas perdu : un pilote utilisateur recevra un `Device` décrit par le même modèle. Ce sont les *pilotes
* qui déménagent, pas le modèle.

Faire l'inverse — bâtir les capacités et l'IPC d'abord — reviendrait à écrire l'infrastructure d'un transport avant d'avoir quoi que ce soit à transporter, et à la deviner plutôt qu'à la déduire d'un besoin réel.

---


<a id="ch-userland"></a>

## 4. Le userland

Le userland est la couche au-dessus du noyau : elle n'accède au matériel qu'à travers la HAL, et n'a aucune connaissance de l'architecture sous-jacente.

**Ce qui existe aujourd'hui.** Un squelette, et il faut le dire tel quel :| | Contenu | État |
| --- | --- | --- |
| `userland/include/version.hpp` | `OS_NAME`, `OS_VERSION` (0.1.0) | utilisable |
| `userland/include/shell/register_command.hpp` | un `namespace userland::shell` **vide** | à écrire |
| `userland/include/std/` | `cstdint`, `cstddef`, `cstdarg` | jamais atteints, voir plus bas |
| `userland/src/shell/commands/` | 43 fichiers, 157 lignes en tout | commentaires seuls |

Chaque fichier de commande contient son `#include` et deux lignes de
commentaire décrivant l'intention. C'est un catalogue, pas une implémentation :

```cpp
#include "shell/register_command.hpp"

// Ouvrir un gestionnaire de tâche dynamique
// task.manager() => new task```
Aucun `UserlandMain` n'est défini. Le noyau le déclare faible et vérifie son adresse avant de l'appeler ; l'éditeur de liens le résout donc à zéro, et le noyau passe directement à sa boucle de repos après avoir annoncé la bascule.

**Les 43 commandes prévues**, par famille :| Famille | Commandes | Ce qu'il leur manque |
| --- | --- | --- |
| Shell | `help`, `clear`, `exit`, `reset`, `goto`, `history`, `test` | la boucle de lecture |
| Système | `system.info`, `system.uptime`, `system.reboot`, `system.poweroff`, `memory.info`, `date`, `sleep` | rien — réalisables aujourd'hui |
| Fichiers | `file.create`, `file.read`, `file.write`, `file.info`, `file.get_size`, `copy`, `move`, `remove`, `rename` | un système de fichiers |
| Répertoires | `directory.create`, `directory.info`, `directory.list` | idem |
| Disques | `disk.list`, `disk.info`, `disk.name` | une couche bloc |
| Périphériques | `device.list`, `device.info`, `device.get_id`, `device.get_name` | un registre de périphériques |
| Pilotes | `driver.list`, `driver.info` | un registre de pilotes |
| Tâches | `task.list`, `task.info`, `task.kill`, `task.manager` | les fils d'exécution du SMP |
| Utilisateurs | `user.list`, `user.info`, `user.get_id`, `user.get_name` | une notion d'identité, donc le Ring 3 |

**Comment le userland est construit.** Il est compilé séparément du noyau, puis lié après lui :```make
OS_CXXFLAGS := $(CXX_BASE_FLAGS) $(ARCH_CXXFLAGS) -Iuserland/include \
               -Ikernel/include -Ikernel/include/std
```

Le noyau est d'abord **lié partiellement** (`kernel.part.o`), ce qui vérifie qu'il se suffit à lui-même : aucune référence non résolue ne doit subsister avant que le userland n'entre en jeu. L'image finale joint ce bloc aux objets du userland. La dépendance est donc à sens unique, et l'éditeur de liens l'impose.

> **Les shims `userland/include/std/` ne sont jamais lus.** `-Iuserland/include` précède les chemins du noyau, mais un `#include <cstdint>` y cherche `userland/include/cstdint`, qui n'existe pas — le fichier se trouve dans le sous-répertoire `std/`, lequel ne figure dans aucun `-I`. C'est donc `kernel/include/std/cstdint` qui répond. Les trois fichiers sont du code mort : soit ajouter `-Iuserland/include/std`, soit les supprimer. Les laisser en 'état donne l'illusion que le userland a sa propre bibliothèque.

**La frontière avec le noyau, aujourd'hui.** Elle est encore poreuse : le userland est compilé avec les en-têtes publics du noyau et s'exécute dans le même espace d'adressage, au même niveau de privilège. Ce n'est pas un défaut à ce stade — c'est ce qui permet d'écrire un shell avant d'avoir des appels système — mais c'est une dette à nommer : tant que le [Ring 3 / EL0](#todo-userland) n'existe pas, « userland » désigne une séparation de sources, pas une séparation de privilèges.
<a id="build"></a>

## 5. Compilation et exécution

```bash
make                     # construit TOUTES les architectures présentes
make ARCH=riscv64        # n'en construit qu'une   (ou : make build-riscv64)

make run ARCH=aarch64    # démarre QEMU sur l'image choisie (ou : make run-aarch64)

make test-all            # démarre chaque architecture sans interface et vérifie
make test ARCH=x86_64    # qu'elle atteint bien la couche OS

make archs               # inventaire : média, compilateur, image produite
make TESTS=0             # construit sans les tests noyau embarqués
make CPUS=1              # nombre de cœurs émulés (4 par défaut)
make clean / re / help
```

**Librairies Linux à installer**

```sh
sudo apt install nasm
sudo apt install grub-common xorriso
sudo apt install clang

# Pour aarch64 bare metal
sudo apt install gcc-arm-none-eabi g++-arm-none-eabi

# Pour riscv64 bare metal
sudo apt install gcc-riscv64-unknown-elf

```

L'architecture par défaut est celle de l'hôte quand elle est supportée : c'est la seule qui puisse bénéficier de l'accélération matérielle (`-enable-kvm`), et celle qu'on relance le plus souvent. Préciser `ARCH=` en ligne de commande exprime une intention : seule cette architecture est alors construite.


<a id="ch-ajouter-une-architecture"></a>

### 5.1. Ajouter une architecture

Les architectures sont **découvertes automatiquement** : est une architecture tout répertoire de `kernel/src/arch/` pourvu d'un `arch.mk`. En déposer un nouveau suffit à l'ajouter partout — construction, exécution, tests, aide — sans toucher au Makefile. Ce fichier décrit la chaîne de compilation, le script d'édition de liens, le média d'amorçage et l'invocation de QEMU ; le reste du Makefile ne connaît que la structure du projet.


<a id="ch-chaîne-de-compilation"></a>

### 5.2. Chaîne de compilation

| Architecture | Compilateur | Assembleur | Éditeur de liens | Média d'amorçage |
| --- | --- | --- | --- | --- |
| x86_64 | `g++` natif | `nasm` | `ld` | ISO GRUB2 (Multiboot2) |
| aarch64 | `aarch64-*-g++` sinon `clang++ --target=aarch64-none-elf` | le compilateur (`.S`) | `ld` croisé sinon `ld.lld` | image brute `-kernel` |
| riscv64 | `riscv64-*-g++` sinon `clang++ --target=riscv64-unknown-elf` | le compilateur (`.S`) | `ld` croisé sinon `ld.lld` | ELF `-kernel`, relayé par OpenSBI |

Aucun GCC croisé n'est indispensable : Clang cible toutes les architectures nativement, et chaque `arch.mk` bascule automatiquement sur lui si le GCC croisé correspondant est absent. La conversion en image brute demande alors `llvm-objcopy`, l'`objcopy` de binutils ne sachant lire que les objets de l'hôte.

Le jeu d'instructions RISC-V retenu est `rv64imac_zicsr_zifencei`. `zicsr` doit être demandé explicitement : depuis la version 2.2 de la spécification, l'accès aux CSR ne fait plus partie du jeu de base, et sans lui la moindre instruction `csrr` est refusée à l'assemblage. Le flottant est volontairement exclu, le noyau ne sauvegardant pas l'état FPU lors d'un changement de contexte.


<a id="ch-pourquoi-un-media-de-démarrage-différent-par-arc"></a>

### 5.3. Pourquoi un média de démarrage différent par architecture

| Architecture | Média | Raison |
| --- | --- | --- |
| x86_64 | ISO GRUB2 | GRUB cherche l'en-tête Multiboot2 dans les 32 Kio de tête |
| aarch64 | binaire brut | voir ci-dessous |
| riscv64 | ELF | OpenSBI lit l'ELF et transmet le Device Tree dans tous les cas |

Une ISO n'est amorçable que si un couple firmware + chargeur sait la lire. Sur la machine `virt` de QEMU, en AArch64 comme en RISC-V, cela suppose une chaîne UEFI complète et les modules GRUB `arm64-efi` / `riscv64-efi` — que ces architectures n'ont de toute façon aucune raison d'exiger, QEMU sachant charger directement une image en mémoire. Chaque architecture utilise donc le média que sa plateforme attend réellement.


<a id="ch-pourquoi-une-image-brute-sur-aarch64"></a>

### 5.4. Pourquoi une image brute sur AArch64

Devant un fichier ELF, QEMU choisit un démarrage « bare metal » : il ne charge aucun Device Tree et laisse `x0` à zéro. C'est l'en-tête d'image Linux AArch64 placée en tête de `boot/boot.S` — l'équivalent ARM de l'en-tête Multiboot2 — qui lui fait charger l'image à l'adresse voulue et transmettre le DTB.


<a id="build-postlink"></a>

### 5.5. Le garde-fou d'édition de liens

Chaque `arch.mk` peut déclarer un `ARCH_POSTLINK` : une vérification exécutée sur l'image produite, après l'édition de liens. Le x86_64 s'en sert pour contrôler que le nombre magique Multiboot2 se trouve bien dans les **32 768 premiers octets** de l'image, seule fenêtre que GRUB2 examine.

Ce n'est pas une précaution théorique. Un simple tableau de test déclaré `alignas(256 Kio)` a suffi à repousser l'en-tête au-delà de cette limite : GRUB ne reconnaissait plus le noyau, et la machine restait parfaitement muette — pas de message d'erreur, pas de faute, rien. Le défaut a été retrouvé en comparant la carte d'édition de liens, puis reproduit délibérément pour vérifier que le garde-fou le rattrape.

C'est le genre de panne qu'aucun test exécuté *dans
* le noyau ne peut détecter, puisque le noyau ne démarre pas. Elle ne se rattrape qu'à la construction.


<a id="build-smp"></a>

### 5.6. Pourquoi les tests tournent sur quatre cœurs

`make test` émule **quatre cœurs** alors que le noyau n'en emploie qu'un. Ce n'est pas de l'anticipation gratuite : c'est ce qui empêche une hypothèse d'unicité de s'installer sans qu'on la voie.

La mesure a payé dès son introduction. Sous OpenSBI avec quatre harts, le firmware annonce « Boot HART ID : 3 » — et le stub RISC-V, qui filtrait sur `hartid == 0`, parquait le seul hart en vie. Le noyau ne démarrait pas du tout.
Avec `-smp 1`, le hart d'amorçage est toujours le zéro : le défaut serait resté invisible jusqu'au jour du portage SMP, où il se serait mêlé à cent autres choses nouvelles.

`make CPUS=1` retrouve l'ancien comportement.

Depuis que le noyau sait énumérer les processeurs, la boucle est fermée : la cible vérifie que le nombre de cœurs *reconnus
* est bien celui qui a été *émulé*. Émuler quatre cœurs sans contrôler ce que le noyau en voit laisserait passer une détection muette.


<a id="build-test"></a>

### 5.7. Ce que vérifie `make test`

Le test démarre le noyau sans interface, journalise le port série et contrôle cinq choses : que le marqueur de fin de `kmain()` apparaît, qu'aucune étape d'initialisation n'a rapporté `[FAILED]`, que le noyau annonce exactement `CPUS` processeurs détectés, qu'il annonce exactement `NODES` nœuds de proximité, et que les `CPUS` cœurs sont **tous passés en ligne**. Ce dernier contrôle ferme la boucle ouverte au [§3.4.2](#smp-2) : un cœur secondaire qui refuserait de démarrer ne passe plus pour un succès. Un seul démarrage couvre ainsi le chargeur, la console, les tables de descripteurs, le contrôleur d'interruptions, la MMU, la minuterie et l'énumération des cœurs. En cas d'échec, la fin du journal est affichée et le code de retour est non nul, ce qui rend la cible utilisable en intégration continue.

```
$ make test-all
[TEST]   aarch64  4 cœur(s), 1 noeud(s), 20s max... OK
[TEST]   riscv64  4 cœur(s), 1 noeud(s), 30s max... OK
[TEST]   x86_64   4 cœur(s), 1 noeud(s), 20s max... OK

== Les 3 architectures demarrent correctement ==
```

`make NODES=2 test` découpe la RAM et les cœurs en deux domaines de proximité, seule façon d'exercer réellement le [§3.3.7](#mod-numa) : sur une machine à un seul nœud, une politique de placement défaillante donne exactement les mêmes résultats qu'une politique correcte.

Le troisième contrôle a été éprouvé en désaccordant volontairement les deux
nombres :

```
$ make CPUS=4 QEMU_SMP="-smp 2" ARCH=x86_64 test
[TEST]   x86_64   4 cœur(s), 20s max... ECHEC
  Le noyau n'a pas reconnu les 4 processeurs emules :
  | [SMP] processeurs detectes : 2 (2 demarrable(s))
```


---

<a id="ch-aura-0-2"></a>

## 6. AuraOS 0.2 — noyau complété et bureau graphique

> Cette section décrit le jalon livré sur les branches `dev/kernel` et
> `dev/userland`. Elle ne remplace pas les chapitres précédents : elle en est la
> suite opérationnelle. Le noyau expose désormais une surface d'affichage, des
> entrées, des processus et une frontière d'appels système ; le userland fournit
> un compositeur, un terminal, un langage de commande et quatre services de fond.

### 6.1. Ce qui fonctionne réellement

| Domaine | État 0.2 | Preuve exécutée au démarrage |
| --- | --- | --- |
| Framebuffer | Projection MMIO du framebuffer Multiboot2, présentation XRGB8888 bornée | `gfx.surface_lineaire` |
| Clavier / souris | PS/2, file d'événements SMP, événements normalisés | `input.file_bornee`, `input.souris_et_modificateurs`, test manuel QEMU |
| Processus | Table de 24 processus, identifiants, états, arrêt coopératif, recyclage des emplacements terminés | `process.boite_aux_lettres`, `process.cycle_de_vie_et_ipc`, `process.recyclage_des_processus_termines`, `process.arret_cooperatif_d_un_processus` |
| IPC | Boîtes aux lettres bornées, messages fixes de 256 octets | tests processus + shell graphique |
| Appels système | 21 primitives numérotées, validation explicite des arguments | phase `Userland` (fichiers, mémoire, temps) |
| Compositeur | Bureau adaptatif 800×600 → 4K, barre des tâches centrée, menu Démarrer, fenêtres redimensionnables, fonds d'écran, composition par zones | captures ci-dessous, tests `ui.*`, `gfx.present_scaled` |
| Écran de démarrage | Un seul écran du premier pixel à la connexion : noyau puis service d'affichage, même rendu | capture ci-dessous, `gfx.ecran_de_demarrage`, `ui.ecran_de_demarrage_meme_espace_que_le_compositeur` |
| Polices | Terminus intégrée (658 glyphes, 8×16, 12×24, 16×32) ; TrueType, OpenType (CFF) et PSF chargés tels quels, anticrénelés, changeables à chaud | `gfx.table_unicode_de_la_police`, 11 tests `font.*` |
| Terminal | Lignes dynamiques, saisie multiligne colorée, complétion, aide, historique, réponse asynchrone | `ui.terminal_saisie`, `terminal.*` + test manuel |
| Shell | Lexer, AST, parseur, interpréteur objet, tubes, classes | 9 tests `language.*` |
| Services | `display`, `shell`, `input`, `device` comme processus séparés | journal série + test graphique |
| Tests noyau | 314 cas au total, tous verts sur les trois architectures (le compte varie avec les tests spécifiques à l'architecture) | `make test-all` |

La capture du bureau a été prise dans QEMU, avec le mode 800×600 fourni par le
BIOS VBE de la machine virtuelle, après saisie de `system.info()`. Le même code
fonctionne en HDMI 4K : la composition reste en 1920×1080 logique et le noyau
l'agrandit exactement deux fois.

![AuraOS 0.2 — bureau, terminal et moniteur système](docs/captures/auraos-0.2.png)

Écran de démarrage, avant le userland :

![AuraOS — splash de démarrage](docs/captures/auraos-splash.png)

### 6.2. Architecture du noyau

```text
                       userland
  ┌─────────────┬─────────────┬─────────────┬─────────────┐
  │ display     │ shell       │ input       │ device      │
  │ compositeur │ interpréteur│ PS/2 → IPC  │ inventaire  │
  └──────┬──────┴──────┬──────┴──────┬──────┴──────┬──────┘
         │ mailboxes   │ mailboxes   │ mailboxes   │ mailboxes
  ┌──────▼─────────────▼─────────────▼─────────────▼──────┐
  │              aura::kernel::sys — table d'appels              │
  └──────┬─────────────┬─────────────┬─────────────┬──────┘
         │             │             │             │
     framebuffer    processus      VFS          devices
       (gfx)        (proc)        (fs)          (dev)
```

Les décisions structurantes :

- **`gfx::Framebuffer`** est la seule classe qui touche la mémoire vidéo. Elle
  valide le format (24/32 bits), refuse les images hors écran et ne fait aucune
  allocation dans `Present`. Le userland possède son tampon de composition ;
  aucun widget n'écrit dans une zone MMIO.
- **`input::EventQueue`** est une file bornée producteur unique (IRQ PS/2) /
  consommateur unique (service d'entrée). Une perte est comptée, jamais
  silencieuse. Elle ne transporte que des événements **bruts** (touche physique,
  déplacement relatif) : modificateurs, disposition, texte et curseur sont
  construits en userland par `aura::input::Manager`.
- **`proc::Process`** ajoute à un fil une identité stable, un nom, un état, un
  code de sortie et une boîte aux lettres. `ProcessManager` possède la table ;
  l'ordonnanceur ne connaît que les fils. C'est la séparation qui permettra de
  remplacer un jour les fils noyau par de vrais processus Ring 3. Quand un fil
  s'est arrêté, `init` recycle son emplacement : l'application fermée quitte la
  liste des tâches au lieu d'y rester comme un fantôme.
- **`sys::Invoke`** est la seule porte du userland vers le noyau. Les numéros
  sont stables, les pointeurs sont validés, les tailles sont plafonnées et toute
  erreur est une valeur de retour. Le jour où `syscall`/`svc`/`ecall` est
  branché, la table de handlers ne change pas.
- **Les tests sont un sous-système de premier rang** : les phases `Gfx`,
  `Process` et `Userland` s'exécutent aux points de la séquence où leurs
  dépendances existent. Un test en échec imprime `[FAILED]` et `make test`
  échoue.

#### Motifs de conception employés

| Motif | Où | Pourquoi |
| --- | --- | --- |
| Stratégie / template | `LocalScheduler<Policy>`, `PerCpu<T>` | choisir la politique à la compilation, sans coût d'indirection |
| Pile de pilotes et fabrique | `Driver`, `InstanceDriver<Instance>`, `DriverManager` | un pilote est une capacité qui se lie à un matériel découvert à l'exécution |
| Observateur / boîte aux lettres | `Process`, `Message`, `Mailbox` | découpler les services sans verrou global |
| Médiateur | `ProcessManager`, `EventBus` implicite par messages | aucun service ne connaît l'adresse d'un autre service |
| Composite | `ui::Widget`, `Container`, `Window` | arbre d'interface uniforme, dessin et événements récursifs |
| Interpréteur | `Lexer → Parser → AST → Interpreter` | séparer syntaxe, validation et exécution |
| Arena / objet valeur | `ValueArena`, `Value` | pas d'allocation par valeur, pas de ramasse-miettes |
| Table de commandes | `sys::HANDLERS`, `Builtin` | ajout d'un appel sans modifier les appelants |

### 6.3. Le userland et ses services

Le userland est compilé dans la même image que le noyau, mais il n'utilise que
les en-têtes publics et la table d'appels. Il ne manipule jamais directement un
registre matériel.

```text
UserlandMain()
  ├── autotests du langage, du canevas, des widgets et des fichiers
  ├── imprime [USERLAND] amorçage terminé
  └── retourne au noyau, qui imprime son bilan puis [BOOT]

UserlandStart()
  └── init : gestionnaire d'unités de type supervisor
        ├── default.target
        ├── input.service   : lecture PS/2 → messages d'entrée
        ├── device.service  : surveillance de l'inventaire matériel
        ├── display.service : compositeur + fenêtres
        └── shell.service   : interpréteur Aura Shell
```

Le démarrage effectif des services a lieu **après** le bilan du noyau. C'est
volontaire : le fil d'amorçage ne doit plus avoir de progression à garantir
lorsque les processus de fond prennent la main. Un service est un processus de
la table noyau, avec sa boîte aux lettres ; `display` reste réactif même quand
`shell` exécute une commande lente.

#### Init de type supervisor

`init` charge `/etc/aura/supervisor/*.json` ou `*.service`, résout les dépendances
`requires`/`wants`/`after`, démarre `default.target`, surveille les processus et
applique la politique `restart` (`never`, `on-failure`, `always`). Les fichiers
sont créés au premier démarrage ; une configuration utilisateur n'est jamais
écrasée. Les commandes sont accessibles depuis le shell :

```text
service.list()                 # unites et etats
service.status("display.service")
service.start("display.service")
service.stop("display.service")
service.restart("display.service")
service.journal()              # 12 dernieres entrees
service.reload()               # relit /etc/aura/supervisor
```

Exemple JSON (`/etc/aura/supervisor/display.service.json`) :

```json
{
  "name": "display.service",
  "description": "Compositeur et fenetres",
  "exec": "display",
  "type": "service",
  "requires": "input.service",
  "wants": "device.service",
  "after": "input.service,device.service",
  "restart": "always",
  "enabled": true
}
```

La variante script décrit la même unité sans allocation :

```text
service display.service {
  description Compositeur et fenetres
  exec display
  requires input.service
  wants device.service
  after input.service,device.service
  restart always
  enabled true
}
```

Un `Wants=` absent ou en échec n'empêche pas le démarrage du demandeur ;
`Requires=` et les dépendances introuvables font échouer l'unité.

#### Applications autonomes

Chaque application vit dans `applications/<id>/` avec son propre `Makefile`.
Le Makefile racine découvre les répertoires, laisse chaque Makefile compiler ses
sources avec les drapeaux de l'architecture, puis lie l'archive statique avec
`--whole-archive` pour que le descripteur `APP_REGISTER` soit toujours embarqué.

```text
applications/terminal/
  ├── Makefile
  ├── include/
  └── src/main.cpp        APP_REGISTER(terminal) + TerminalApplication
```

Le compositeur héberge les applications comme des fenêtres : `AppOpen` fournit
le tampon XRGB et le titre, `AppDamage` demande un rafraîchissement, `AppClose`
libère la fenêtre et la session. Le compositeur annonce ensuite la zone cliente
réelle par `AppEvent` ; l'application appelle `Context::Resize` et redessine à
la résolution native de la fenêtre, sans mise à l'échelle floue.

L'application Terminal est un interpréteur interactif d'Aura Shell, à la
manière de l'invite de Python (détails : [`docs/TERMINAL.md`](docs/TERMINAL.md)) :

- texte dynamique (`lib::String`) : lignes sans largeur fixe, commandes et
  sorties longues transmises par morceaux ;
- coloration syntaxique pendant la frappe et dans l'écho, erreurs en rouge ;
- blocs sur plusieurs lignes avec indentation automatique (invite `....>`) ;
- complétion par Tab : commandes, méthodes de namespace, variables de la
  session, chemins ;
- édition complète : flèches, `Début`/`Fin`, `Ctrl+flèches`, sélection à la
  souris ou avec `Maj` dans le journal comme dans la saisie, `Ctrl+C` qui copie
  ou annule ;
- `help()` ou `F1` : aide interactive en TUI (liste, recherche, fiche avec
  paramètres et exemple) ;
- `run("script.aura")` : exécution d'un script ; `history.list/search/remove/
  clear/export` : gestion de l'historique partagé ;
- défilement vertical et horizontal avec barres et molette, retour à la ligne
  activable, copie (`Ctrl+Maj+C`) et collage (`Ctrl+Maj+V`).

Les champs de saisie (`TextInput`) et l'éditeur de code (`CodeEdit`) partagent
le même moteur d'édition (`ui::EditBuffer`) : curseur, sélection,
presse-papiers.

Le shell expose en plus `app.list()/launch()`, `display.info()`,
`system.cpu()`, `system.poweroff()` et `system.reboot()` ; ces commandes
appellent les namespaces noyau sans accéder directement au matériel.

Le Moniteur système (`applications/monitor`) ouvre deux vues : **Ressources**
affiche l'uptime, les graphes d'interruptions et de commutations par cœur, la
mémoire libre/utilisée, le GPU/affichage, les disques et les périphériques ;
**Processus** liste PID, état, boîte aux lettres et nom. Un clic (ou les
flèches haut/bas) sélectionne une ligne ; le bouton **Arreter** ou la touche
`Suppr` demande l'arrêt coopératif du processus. Une application fermée ou
arrêtée disparaît de la liste dès que son fil s'est terminé. Les deux
applications sont accessibles depuis la barre des tâches et le menu Démarrer.

L'Editeur (`applications/editor`, détails :
[`docs/EDITOR.md`](docs/EDITOR.md)) travaille par onglets :

- texte brut et code Aura Shell, C et C++ avec coloration syntaxique,
  annulation, indentation et mise en commentaire de blocs ;
- documents mis en page (styles de caractères et de paragraphes, tableaux,
  images PNG/BMP/PPM, table des matières, sauts de page, format A4/A3/A5/
  Letter/Legal en portrait ou paysage), enregistrés en `.docdb` (la base de
  données en un fichier de Scribe, dans apps-lib) et exportés en PDF ;
- menus **File**, **Edit**, **View**, **Run**, **Help** et barre d'outils ;
- arborescence de fichiers à droite (ouvrir un dossier comme projet) ;
- terminal Aura intégré en bas : `F5` exécute le script ouvert, `Maj+F5` la
  sélection.

Le moteur de documents (`userland/include/doc/` : modèle, métriques des
polices standard, mise en page, `.docdb`, PDF, images) ne dépend pas de
l'Editeur et calcule sans virgule flottante.

Le shell reprend le dernier résultat avec le mot-clé `answer` (`6 * 7` puis
`answer + 1` donne `43`, voir [`docs/TERMINAL.md`](docs/TERMINAL.md#answer)).

Les Parametres (`applications/settings`) ecrivent `/etc/aura/settings.json` :

```json
{
  "utc": true,
  "keyboard": "azerty",
  "language": "fr",
  "theme": "light"
}
```

Le compositeur relit ce fichier chaque seconde : le theme bascule sans
redemarrage. Le service d'entree applique AZERTY/QWERTY (lettres et quelques
signes) et l'horloge ajoute une heure lorsque UTC est desactive.

Le lecteur Multimedia (`applications/media`) decode les BMP 24/32 bits non
compresses, les affiche avec conservation du rapport d'aspect et propose un
diaporama des images du repertoire. La lecture WAV passe par le melangeur
userland : `Sound`, `Mixer`, fondu d'entree et sortie vers le controleur audio
noyau (AC'97, Intel HDA ou virtio-sound selon la machine). Les formats audio
compresses restent explicitement signales comme non pris en charge. Un degrade
d'exemple est cree dans `/tmp/aura.bmp` au premier lancement.

#### Audio inspire de SDL3 et SDL_mixer

La pile audio est decrite dans [`docs/MEDIA.md`](docs/MEDIA.md) : pilotes
AC'97, Intel HDA et virtio-sound, volume materiel (`AudioSetVolume`,
`AudioGetVolume`), arithmetique Q15, conversion de formats et de canaux,
reechantillonnage lineaire et sinc, flux `AudioStream`, `Sound`, melangeur
multipiste avec groupes, effets integres (echo, tremolo, saturation, biquad) et
API de canaux inspiree de SDL_mixer.

La Calculatrice (`applications/calculator`) est une calculatrice entiere
construite avec `Ui`/`NodeBuilder` : quatre operations, modulo, precedence
simple, boutons et clavier. Elle s'ouvre depuis le lanceur ou par
`app.launch("calculator")` dans le shell.

L'Explorateur (`applications/explorer`) navigue dans l'arborescence, ouvre un
fichier par l'application associee (avec modal si plusieurs candidats), cree des
dossiers, supprime et copie recursivement, et cree ou extrait des archives TAR
non compressees. Les raccourcis Entree, Retour arriere et Suppr sont actifs.

#### Rendu inspire de SDL3

`gfx::Canvas` reprend les etats d'un `SDL_Renderer` : viewport, pile de clip,
modes de melange (`None`, `Blend`, `Add`, `Mod`), alpha de dessin, textures et
surfaces logicielles avec modulation de couleur et filtre. `gfx::FramePacer`
cadence la presentation selon le mode VSync persistant. Le pipeline 3D logiciel
(`gfx::Rasterizer3D`, maths Q16.16, z-buffer et shader de fragments) est
volontairement backend-neutral : Vulkan sera branche derriere le meme contrat
quand un pilote GPU existera. L'analyse detaillee et la correspondance SDL3 sont
dans `docs/SDL3_ANALYSE.md`.

Le layout de `ui` est dynamique : `Widget::InvalidateLayout`, poids `flex`,
marges et bornes min/max sont pris en compte par `Container`, et
`ui::LayoutHost::Update` ne relance le parcours que si le viewport a change.
`ui::CanvasView` permet d'insérer un rendu personnalisé clippé dans cet arbre.

La factory arborescente `ui::Ui` + `ui::NodeBuilder` ajoute des IDs stables,
une arene fixe, la composition a la HTML et les unites `Dimension` (px et
pourcentages). Voir `docs/UI_FACTORY.md` ; les raccourcis `ui::Box`,
`ui::Text` et les factories `ui::factory::Button` sont disponibles.

Les Paramètres sont désormais entièrement construits avec les builders de
widgets. Le Moniteur et le lecteur Multimédia utilisent le même en-tête et leurs
actions en builders, avec un `CanvasView` pour les graphes, les listes et
l'image.

#### Protocole de messages

| Champ | Usage |
| --- | --- |
| `kind` | `Input`, `Command`, `Response`, `DeviceEvent`, `AppOpen`, `AppDamage`, `AppClose`, `AppEvent`, `Quit` |
| `sender` | PID émetteur, rempli par le médiateur si absent |
| `a..d` | quatre scalaires : type d'entrée, code, coordonnées, drapeaux |
| `text[256]` | commande ou fragment de réponse, toujours copié |

Une réponse de shell est découpée en fragments de 220 octets ; le dernier porte
`SHELL_FINAL`, le premier peut porter `SHELL_CLEAR`. Le compositeur ne bloque
jamais l'émetteur : si la boîte est pleine, le service de shell rend la main et
réessaie.

### 6.4. Interface graphique

L'interface reprend les principes de SDL-UI : thème sombre, surfaces, accent,
rayons, ombres, barre supérieure, barre des tâches et fenêtres. Elle est
volontairement réduite à un canevas logiciel déterministe.

- `gfx::Canvas` : rectangles, rectangles arrondis, lignes, texte UTF-8, blending,
  somme FNV pour les tests.
- `ui::Widget` : contrat `Arrange / Draw / OnEvent` ; `Container` distribue ses
  enfants ; `Window` ajoute titre, fermeture et déplacement.
- `ui::TerminalView` : journal de lignes dynamiques colorées, saisie éditable
  sur plusieurs lignes, sélection, complétion, aide interactive (voir
  [`docs/TERMINAL.md`](docs/TERMINAL.md)).
- `ui::Desktop` : gestionnaire de fenêtres — fond d'écran mis en cache, barre
  des tâches centrée, menu Démarrer, fenêtres redimensionnables et ancrables,
  raccourcis clavier, mode tablette, composition par zones (voir
  [`docs/DESKTOP.md`](docs/DESKTOP.md)).

#### Bibliotheque de widgets C++ et factories

Les widgets de SDL-UI ont ete portes dans `userland/include/ui/` et
`userland/src/ui/` sous forme de classes C++ deterministes. Tous heritent de
`ui::Widget` et exposent un `Builder` imbrique derive de `ui::Builder`.

```cpp
ui::Theme theme = ui::Theme::Dark();
static ui::Button bouton;
static ui::Label titre;

ui::Button::Builder(bouton, theme)
    .Text("Valider")
    .Primary()
    .OnActivate(&on_validate, contexte)
    .Configure(&ma_personnalisation)  // fonction applicative arbitraire
    .Build();

ui::Label::Builder(titre, theme)
    .Text("AuraOS")
    .Role(ui::Role::Accent)
    .Build();
```

- `ui::Builder` fournit le style commun : nom, taille, flex, marges, padding,
  gap, couleurs, bordure, rayon, visibilite, clic et changement.
- `Build()` et `ApplyStyle()` sont **virtuels** : un builder derive peut
  imposer ses invariants ou surcharger l'application du style.
- `Configure(fn)` ajoute une fonction personnalisee `fn(Widget&, const Theme&)`
  apres le style standard. C'est le point d'extension pour les factories
  applicatives, sans modifier la bibliotheque.
- Chaque widget a son propre type de builder ; les methodes specifiques sont
  chainables (`Button::Builder::Text`, `Slider::Builder::Range`,
  `TerminalView::Builder::Submit`, `Window::Builder::Content`, etc.).

Widgets disponibles :

| Famille | Widgets |
| --- | --- |
| Structure | `Container`, `Panel`, `ScrollView`, `Grid`, `Card`, `Expander`, `Spacer`, `Page`, `Navigator` |
| Texte/action | `Label`, `Button`, `IconButton`, `Icon`, `TextInput`, `Checkbox`, `Switch`, `Toggle`, `RadioButton`, `Slider` |
| Donnees | `ListView`/`List`, `Tree`, `Table`, `ItemView`, `Chips`, `TabBar`, `PathBar` |
| Progression | `ProgressBar`, `ScrollBar`, `Digits`, `Ring` |
| Documents/media | `TextView`, `CodeEdit`, `HexView`, `MdView`, `DocView`, `Image`, `ImageView`, `MiniPlayer`, `RemoteView` |
| Surcouches | `MenuBar`, `WindowHeader`, `AppBar`, `PopupMenu`, `Dialog`, `Toast` |

Tous les builders sont verifies a la compilation par
`ui.builders_tous_les_widgets` : un `static_assert` exige que chaque
`Xxx::Builder` derive de `ui::Builder`. Le meme test construit et dessine un
echantillon representatif. Les widgets avances fournissent un rendu simplifie
et stable (pas de decodeur d'image, de PDF ou de coloration syntaxique dans le
noyau) ; leurs contrats sont prets pour un backend plus riche.

#### Resolution logique et adaptation 4K

Le compositeur reprend le modèle du renderer SDL3 : il dessine dans un espace
logique, et la présentation adapte cet espace à la résolution physique.

- `gfx::LayoutFor(Size physique)` plafonne la résolution logique à 1920×1080 en
  conservant le rapport d'aspect. 3840×2160 donne donc 1920×1080, 800×600 donne
  800×600, 2560×1600 donne 1728×1080.
- `Framebuffer::PresentScaled` applique une mise à l'échelle entière ou
  fractionnaire par plus proche voisin, centre l'image et remplit les bandes
  noires si le rapport d'aspect diffère. Une image 1920×1080 en 4K est donc
  agrandie exactement ×2, sans flou.
- La souris est ramenée des pixels physiques vers l'espace logique par
  `DisplayLayout::ToLogical` avant d'être remise au bureau.
- Le tampon de composition statique fait 1920×1080×4 (8,3 Mio en `.bss`, pas
  dans le fichier binaire). Il évite un tampon 4K de 33 Mio et une allocation
  contiguë impossible avec le buddy allocator limité à l'ordre 10.

Le tag Multiboot2 du noyau demande 3840×2160. Le chargeur Multiboot de GRUB
remplace `gfxpayload` par ce mode (le réglage de `grub.cfg` n'a donc pas
d'effet) et retombe sur « auto » s'il n'existe pas : le mode natif annoncé par
l'EDID, ou 640×480 quand le BIOS vidéo n'expose pas d'EDID (virtio-vga sous
QEMU). Le noyau s'adapte au mode réellement fourni ; les métriques 4K sont
testées séparément (`ui.adaptation_4k`, `gfx.ecran_de_demarrage`).

#### Écran de démarrage

Il n'y a qu'un écran de démarrage, du premier pixel à la connexion. Sa
disposition, ses couleurs, ses étapes et son rendu sont dans
`kernel/include/gfx/boot_screen.hpp`, partagé par le noyau et le userland :

- le noyau (`kernel/src/gfx/splash.cpp`) le dessine ligne par ligne
  (`boot::RenderRow`), sans tampon d'image ni scintillement. La première
  étape, « Noyau et pilotes », avance avec l'amorçage ; la ligne de détail
  nomme la sous-étape (mémoire, périphériques, ordonnanceur, autotests) ;
- la première image attend que les pilotes soient liés : sous QEMU, elle
  apparaît directement sur la surface virtio-gpu à la taille de la fenêtre, et
  non dans le 640×480 provisoire de GRUB. Le splash se redessine quand un
  pilote adopte l'écran ou qu'un mode change, jusqu'au passage de relais ;
- le service d'affichage (`ui::Greeter`, mode Boot) reprend exactement la même
  image, avec la même fonction, et poursuit avec ses propres étapes : aucun
  pixel ne change au relais. Le curseur n'apparaît qu'avec la connexion ;
- virtio-gpu bascule ses sorties sur une nouvelle ressource seulement à son
  premier vidage (échange de pages) : le passage à la résolution enregistrée
  ne fait plus apparaître d'image noire.

L'espace logique suit celui du compositeur (1920×1080 au plus, agrandi deux
fois en 4K).

#### Polices

Le texte du système utilise deux polices, une par rôle : **Interface** (widgets,
fenêtres, barre des tâches) et **Monospace** (terminal, éditeur). Chacune est
soit la police intégrée (Terminus, compilée dans le noyau en 8×16, 12×24 et
16×32, avec une table Unicode de 932 points de code), soit un fichier :

- TrueType (`.ttf`) ;
- OpenType (`.otf`, contours TrueType ou CFF) ;
- PSF1 ou PSF2, compressé en gzip ou non.

Le fichier peut être embarqué dans l'image (`userland/assets/fonts/`), copié
dans `/etc/aura/fonts/`, ou désigné par un chemin absolu.

Les contours sont remplis en virgule fixe avec anticrénelage, sans hinting.
Le choix se fait dans Paramètres → Personnalisation → Polices et s'applique
sans redémarrer : le compositeur et les applications refont leur mise en page
avec les nouvelles métriques. Détails, formats, limites et régénération de la
police intégrée : [`docs/FONTS.md`](docs/FONTS.md).

### 6.5. Le langage Aura Shell

Le langage mêle la forme des cmdlets PowerShell et une syntaxe objet inspirée
du langage maison `foundation/script` : `let`, `fn`, `class`, `extends`, `this`,
listes, méthodes, tubes.

```text
aura> echo bonjour
bonjour

aura> let items = [1, 2, 3]
aura> items | count()
3

aura> fn double(n) { return n * 2 }
aura> double(21)
42

aura> class Compteur {
...    let valeur = 0
...    fn init(v) { this.valeur = v }
...    fn inc() { this.valeur = this.valeur + 1; return this.valeur }
... }
aura> let c = new Compteur(4)
aura> c.inc()
5

aura> system.info()
AuraOS - noyau bare-metal
...

aura> const plafond = 3
aura> var total = 0
aura> for n in [1, 2, 3, 4] {
...    if n == 3 { continue }
...    total = total + n
... }
aura> total
7

aura> do { total = total - 1 } while total > 5
aura> switch total { case 5 { "cinq" } case 6 { "six" } }
```

Namespaces disponibles : `system`, `memory`, `file`, `directory`, `device`,
`driver`, `disk`, `task`, `user`, `shell`, `mouse`, `date`, `app`, `display`,
`history`. Fonctions natives : `echo`, `print`, `count`, `len`, `str`, `int`,
`type`, `range`, `help`, `run`, `assert`, `keys`, `values`, `has`, `join`,
`format`, `refs`, `alive`, `lock`, `compile`, `disasm`, `engine` et les
conversions `int8` … `float128`.

`help()` ouvre l'aide interactive du terminal (`help("file")` la filtre) ;
hors terminal, elle s'écrit en texte. `run("script.aura")` exécute un fichier
dans la portée courante. `history.list()`, `history.search(texte)`,
`history.remove(n)`, `history.clear()` et `history.export(chemin)` gèrent
l'historique. Après un point, un mot-clé redevient un nom de méthode
(`history.export`). L'interpréteur récupère sa mémoire entre deux commandes
(valeurs, fonctions et nœuds inatteignables), ce qui permet une session
interactive sans fin.

Contrôle de flux : `var` (mutable), `const` (immuable), `for nom in liste`,
`do { } while condition`, `break`, `continue`, `switch`/`case` sans
fallthrough, et `xor` avec le mot-clé `xor`. `abstract`, `static`, `factory`,
`super`, `is`, `as`, `namespace` et `enum` sont également actifs ; `import`,
`export` et `interface` restent réservés à la vérification des interfaces ou
aux modules.

Le langage reprend maintenant aussi de `foundation/script` :

- les tables `{a: 1, "b c": 2}`, l’accès `t.a`, `t["b c"]`, l’affectation et
  les fonctions `keys`, `values`, `has`, `join`, `format` ;
- les opérateurs `^` (puissance), `..` (concaténation), `and`, `or`, `not`,
  `xor` et les affectations composées `+= -= *= /= %=` ;
- les classes avec `super`, `static let`, `static fn`, `factory fn`,
  `abstract class`, `implements` syntaxique et `is`/`as` ;
- les namespaces ré-ouvrables et les enums (`ordinal`, `value`, `values`) ;
- les lambdas `fn(x) { ... }` sans capture et les commentaires `//`, `/* */`.

Et il est désormais compilé (détails dans [docs/COMPILER.md](docs/COMPILER.md)) :

- **analyse statique** avant chaque commande, sur le modèle de Zig : variables
  non initialisées ou inutilisées, mauvaise gestion de la mémoire, boucles
  infinies, types incompatibles. Les erreurs bloquent la commande ; les
  avertissements s'affichent avant la sortie ;
- **typage graduel**, strict pour `compile()`, et **templates** de fonctions,
  de classes et de concepts (`fn max<T: comparable>(a: T, b: T) -> T`) ;
- **pointeurs RAII** `own`, `share`, `weak`, `ref`, `move`, `drop` ;
- **tous les entiers et décimaux** de `int8` à `int128`, de `uint8` à `uint128`
  et de `float8` à `float128` : débordement et conversion avec perte refusés ;
- **attributs** `@nom` devant une déclaration : `@text enum Couleur { Rouge }`
  associe chaque valeur à son nom et la compare à un texte ;
- **trois moteurs** : code machine natif x86_64, aarch64 et riscv64 (par
  défaut), bytecode, arbre de référence. Une boucle entière s'exécute environ
  7 fois plus vite que dans l'arbre ;
- **fichiers `.auc`** : `compile("x.aura", "x.auc")` puis `run("x.auc")`, sans
  analyse ni compilation au chargement, avec vérification complète.

Limites assumées : les fermetures capturantes, les modules
`import`, les interfaces vérifiées et les `future`/`async` ne sont pas encore
portés ; les lambdas voient les globales mais pas la portée locale de leur
création.

#### Garanties de déterminisme

- **Aucune exception** : l'analyse, l'exécution et les appels système rendent
  `bool`, `Result` ou un texte d'erreur.
- **Aucune allocation dans la boucle d'affichage** : les widgets, le terminal et
  le tampon de composition sont statiques ou construits une fois.
- **Budget d'exécution** de 50 000 étapes : `while true {}` rend la main avec
  une erreur au lieu de figer le service. Le code compilé compte les appels et
  les sauts arrière plutôt que les nœuds.
- **Arenas bornées** : textes (768 × 192 octets), listes (64 × 24), objets
  (48 × 12 champs). Un dépassement est une erreur explicite, pas une corruption.
- **Ordre total des tests** : phase, rang, suite, nom. Le bilan est identique
  quelle que soit l'ordre d'édition de liens.
- **Pas de pointeur caché dans `Value`** : un indice d'arène, donc une copie de
  valeur reste valide.
- **Console sérialisée** : un `IrqSpinlock` couvre `Print`, `Printf`, `SetColor`,
  `Clear` et `Status`. Sans lui, deux services qui écrivaient en même temps
  pouvaient faire dériver l'analyseur ANSI et envoyer un point de code hors des
  tables de glyphes ; le panic observé à 0x20 venait de là.
- **Piles de service de 256 Kio** : la valeur de 64 Kio provoquait un
  débordement intermittent au démarrage de `display` et `shell`. La marge est
  volontaire tant que le noyau ne pose pas de garde de pile.

### 6.6. Frontière d'appels système

| Numéro | Primitive | Remarque |
| --- | --- | --- |
| 1 | `Version` | ABI 1 |
| 2 | `Log` | écriture de diagnostic copiée par morceaux |
| 3 | `UptimeMs` | horloge monotone |
| 4 | `MemoryInfo` | pages totales/libres |
| 5 | `DisplayInfo` | dimensions et format |
| 6 | `DisplayPresent` | copie XRGB8888 bornée |
| 7 | `InputPoll` | un événement ou zéro |
| 8 | `ProcessList` | instantané d'un processus vivant |
| 9 | `ProcessStop` | arrêt coopératif (refusé pour le PID 0 et `init`) |
| 10 | `ProcessSelf` | PID courant |
| 11 | `SleepMs` | attente bornée |
| 12 | `Yield` | point de coopération |
| 13–16 | fichiers | `Stat`, `Read`, `Write`, `Remove` |
| 17–18 | répertoires | `Create` (en cascade), `List` |
| 19–20 | périphériques | `DeviceList`, `DriverList` |
| 21 | `Shutdown` | refusé proprement sur cette image |

Les chemins et les tampons sont validés (null, longueur, plafond de 64 Kio par
transfert). `DisplayPresent` vérifie que l'image tient dans l'écran et que le pas
de ligne est cohérent.

La famille audio comprend `AudioInfo`, `AudioPlay`, `AudioStop`,
`AudioSetVolume` et `AudioGetVolume` ; le format exposé reste S16 stéréo
48 kHz, et le nom du contrôleur retenu est copié dans `AudioInfo::name`. Voir
[`docs/MEDIA.md`](docs/MEDIA.md).

### 6.7. Autotests et intégration continue

Le framework du noyau enregistre les tests en section `ktests` ; le userland
réutilise le même mécanisme avec la phase `Userland`. Les tests s'exécutent au
démarrage, avant les services, ce qui rend le résultat reproductible.

```bash
make ARCH=x86_64 test        # noyau + userland sur x86_64
make test-all                # les trois architectures
make ARCH=aarch64 test
make ARCH=riscv64 test
make NODES=2 test            # exercice NUMA
make TESTS=0                 # image sans autotests
```

`make test` vérifie :

1. que `[BOOT] amorçage terminé` apparaît ;
2. qu'aucun `[FAILED]` n'a été imprimé ;
3. que le nombre de CPU et de nœuds correspond à QEMU ;
4. que tous les cœurs sont en ligne ;
5. si `userland/src/main.cpp` existe, que `[USERLAND] amorçage terminé`
   apparaît.

Le test graphique manuel se fait avec :

```bash
make run ARCH=x86_64
# ou, sans fenêtre, avec capture par le moniteur QEMU
qemu-system-x86_64 -cdrom build/iso/AuraOS-x86_64.iso \
  -m 128 -smp 4 -display none -serial file:/tmp/aura.log \
  -monitor telnet:127.0.0.1:5555,server,nowait
```

### 6.8. Ce qui n'est pas encore fait

Ces limites sont assumées et documentées, pas cachées :

- **Ring 3 / EL0** : les « processus » sont des fils noyau. La table d'appels
  est déjà la bonne frontière, mais il manque le changement de niveau, les
  espaces d'adressage par processus et le passage de pointeurs utilisateur.
- **Ordonnanceur bloquant** : `Sleep` est une attente coopérative, pas un état
  `Sleeping` avec réveil par minuterie. La priorité est volontairement uniforme
  pour les services afin d'éviter la famine.
- **Fermeture matérielle** : `system.reboot()`/`poweroff()` passent par ACPI
  (x86_64, S5 et registre de reset de la FADT), PSCI (AArch64) ou SBI SRST
  (RISC-V). Le shell les expose et le noyau journalise le type S5 retenu.
- **Système de fichiers persistant** : le VFS reste un tmpfs (et un ramdisk pour
  les tests). Les blocs virtio sont exposés, mais aucun FS persistant n'est
  monté.
- **Langage** : pas de flottants, pas de fermetures, héritage simple sans
  `super`, pas de gestion de modules. Les limites sont des choix de la 0.2.
- **Compositeur** : redimensionnement, superposition de plusieurs applications
  et glisser-déposer restent à écrire. La taskbar et le terminal sont
  fonctionnels.
- **AArch64/RISC-V** : l'affichage n'existe pas sur les machines `virt`
  (pas de framebuffer fourni) ; les services démarrent sans compositeur, les
  tests noyau/userland restent verts.

### 6.9. Feuille de route détaillée

La todolist de travail, organisée comme un plan DevOps senior C++ (priorités,
critères d'acceptation, tests, branches), est maintenue dans
[`TODO.md`](TODO.md). Les prochains jalons sont :

1. **P0 — Fiabilité** : verrou de console, garde de pile, ordonnanceur
   bloquant, tests SMP répétés, `-Werror` sur les nouveaux modules.
2. **P0 — Ring 3** : espaces d'adressage utilisateur, `syscall`, chargement
   d'ELF, `init`, capacités minimales.
3. **P1 — Persistance** : FAT32 ou ext2 en lecture/écriture sur virtio-blk,
   cache de blocs, montage d'une image de démarrage.
4. **P1 — Bureau** : gestionnaire de fenêtres complet, redimensionnement,
   lanceur d'applications, deuxième application (moniteur système).
5. **P2 — Écosystème** : pilotes en espace utilisateur via IPC, DeviceManager,
   réseau, son, mise à jour atomique de l'image.
6. **P2 — Qualité** : tests hôtes du langage, fuzzing du parseur, ASan/UBSan
   pour la partie userland hôte, CI reproductible, mesure de taille binaire.

### 6.10. Bilan

La 0.2 n'est pas un système de production. C'est une **chaîne verticale
complète et testée** : le chargeur fournit un framebuffer, le noyau le projette,
les entrées arrivent par IRQ, les processus échangent des messages, les appels
système traversent une frontière explicite, le compositeur dessine, le terminal
lance un langage objet et les services tournent en parallèle. Chaque étage a un
test exécuté au démarrage et une erreur explicite quand il refuse.

C'est ce socle qui rend les jalons suivants réalisables sans réécriture : le
Ring 3 remplacera le corps d'un processus, un FS persistant remplacera le tmpfs,
un pilote utilisateur remplacera un pilote noyau — sans changer les contrats
`Process`, `Message`, `FileSystem` ou `Widget`.
