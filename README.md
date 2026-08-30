# AuraOS — noyau bare-metal cross-architecture

## Description

**AuraOS** est un système d'exploitation cross-architecture. Il vise à fournir une abstraction matérielle propre (HAL) pour supporter plusieurs architectures processeur tout en exposant une API unifiée aux couches supérieures de l'OS.

---

## Sommaire

1. [TODO List](#1-todo-list)
2. [Architecture](#2-architecture)
3. [Bootstrapping (Multiboot2 / GRUB2)](#3-bootstrapping-multiboot2--grub2)
4. [Détail des Architectures et Registres](#4-détail-des-architectures-et-registres)
5. [Description des modules](#5-description-des-modules)
6. [Compilation et exécution](#6-compilation-et-exécution)

---

## 1. TODO List

### Abstraction de base (HAL Commune)
- [x] Interface `CPU` : `Halt`, `EnableInterrupts`, `DisableInterrupts`.
- [x] Interface `MMU` : Pagination virtuelle (Map, Unmap, SetFlags).
- [x] Interface `Thread` : Sauvegarde et restauration de contexte matériel.
- [x] Interface `Timer` : Enregistrement de callbacks pour le multi-threading préemptif.
- [x] Interface `Bus/IO` : Abstraction des accès I/O (Ports x86 vs Memory-Mapped ARM).
- [x] Interface `Console` : Sortie de diagnostic disponible dès la première ligne de C++.
- [x] Interface `BootInfo` : Carte mémoire normalisée, quel que soit le protocole de boot.

### Implémentation x86_64
- [x] En-tête Multiboot2 et stub de démarrage en assembleur 32-bits.
- [x] Configuration de la Pagination à 4 niveaux (PML4) et passage en Long Mode (64-bits).
- [x] Global Descriptor Table (GDT) 64-bits, avec TSS et pile IST pour la double faute.
- [x] Interrupt Descriptor Table (IDT) 64-bits et Interrupt Service Routines (ISRs).
- [x] Programmable Interrupt Controller (PIC) 8259A, remappé sur les vecteurs 32..47.
- [ ] Advanced PIC (APIC) et IO-APIC, préalables au multi-cœur.
- [x] Programmable Interval Timer (PIT) 8254.
- [ ] HPET (source de temps de meilleure résolution).

### Implémentation AArch64 (ARMv8)
- [x] Stub de démarrage et configuration du niveau d'exception (passage de EL2/EL3 à EL1).
- [x] En-tête d'image Linux AArch64, pour que le chargeur transmette le Device Tree.
- [x] Configuration de la MMU ARM et des tables de traduction (TTBR0/TTBR1).
- [x] Table des vecteurs d'exceptions (VBAR_EL1), 16 entrées.
- [x] Generic Interrupt Controller (GIC v2).
- [ ] Generic Interrupt Controller v3 (registres système au lieu du MMIO).
- [x] Generic Timer ARM (CNTV_*_EL0).

### Implémentation Riscv64


### Implémentation Amd64

### Implémentation RISC-V 64 (RV64IMAC)

Étapes de programmation, dans l'ordre où elles ont été menées :

- [x] **1. Registres et CSR** (`arch/riscv64/arch_registers.hpp`) : macros d'accès aux CSR, bits de `sstatus`/`sie`/`scause`, format de `satp`, format des entrées de table Sv39.
- [x] **2. Stub de démarrage** (`boot/boot.S`) : parquage des harts secondaires, chargement de `gp`, pile, effacement de `.bss`, armement de `stvec`.
- [x] **3. Interface SBI** (`sbi.cpp`) : appels `ecall` au firmware en mode machine — minuterie, identification, arrêt.
- [x] **4. Console** (`console.cpp`) : UART NS16550A projeté en mémoire, avec repli sur la console du firmware tant qu'il n'est pas initialisé.
- [x] **5. Device Tree** : carte mémoire et `/cpus/timebase-frequency`, lues par le module partagé `kernel::DeviceTree`.
- [x] **6. Point d'entrée des trappes** (`boot/trap.S`) : sauvegarde des 31 registres généraux et de l'état de la trappe, appel du répartiteur C++.
- [x] **7. Répartiteur** (`interrupt.cpp`) : distinction interruption / exception par `scause`, réclamation de la source auprès du PLIC.
- [x] **8. PLIC** (`plic.cpp`) : contexte superviseur, priorités, seuil, réclamation et acquittement.
- [x] **9. Minuterie** (`timer.cpp`) : comparateur programmé par appel SBI, échéance calculée sans dérive.
- [x] **10. MMU Sv39** (`mmu.cpp`) : trois niveaux de tables, méga- et giga-pages, activation par `satp`.
- [x] **11. Commutation de contexte** (`boot/context.S`) : `ra` et `s0..s11`.
- [ ] Sv48 (quatre niveaux) pour les plateformes à grand espace d'adressage.
- [ ] Réveil des harts secondaires par l'extension SBI HSM.

### Sous-système mémoire

Construction d'un gestionnaire mémoire modulaire, cross-architecture et SMP-safe, en remplacement des deux replis provisoires actuels : le pool statique de 32 trames de `HAL::MMU` et l'allocateur « bump » de `malloc`. Chaque jalon compile sur les trois architectures et embarque ses propres tests, exécutés au démarrage.

#### Jalon 0 — Prérequis et framework de tests

- [x] **1. Remplaçants freestanding de la bibliothèque standard** — `<type_traits>`,
  `<utility>`, `<new>`, `<concepts>`, `<bit>`, sous `kernel/include/std/`.
- [x] **2. Framework de tests** (`test/framework.hpp`) — `REGISTER_TEST`, phases d'exécution ordonnées, assertions `KTEST_*`, lanceur trié.
- [x] **3. Enregistrement par section** — les descripteurs sont déposés en section `ktests` par les trois scripts d'édition de liens.
- [x] **4. Intégration au démarrage** — `Runner::RunPhase` appelé aux points correspondants de `kmain`, bilan en fin de séquence.
- [x] **5. Intégration à `make test`** — un test noyau en échec fait échouer la construction ; `make TESTS=0` retire les tests de l'image.
- [x] **6. Tests du framework et de `<bit>`** — 10 tests en phase `Core`.

#### Jalon 1 — Cœur et synchronisation

- [x] **1. Point de sélection d'architecture** (`arch/current.hpp`) — le seul fichier du sous-système autorisé à contenir un `#if` d'architecture ; chaque `arch/<arch>/memory.hpp` déclare ses bits d'adresse et ses tailles de page.
- [x] **2. Types forts d'adresses** (`memory/core/address.hpp`) — `PhysicalAddress` et `VirtualAddress` non convertibles entre eux, arithmétique et alignement `constexpr`, validité et forme canonique vérifiables.
- [x] **3. Pages** (`memory/core/page.hpp`) — `PageSize` codée en log2,  `PhysicalPage` et `VirtualPage` ; aucune hypothèse `PAGE_SIZE == 4096`.
- [x] **4. Plages** (`memory/core/range.hpp`) — intervalles semi-ouverts, recouvrement, intersection, alignement vers l'intérieur ou l'extérieur.
- [x] **5. Attributs génériques** (`memory/core/memory_attributes.hpp`) — `MemoryPermissions`, `MemoryType`, `Privilege` ; aucun bit matériel exposé.
- [x] **6. `Option<T>`** (`lib/option.hpp`) — une valeur ou rien, sans pointeur nul.
- [x] **7. `Result<T, E>`** (`lib/result.hpp`) — succès ou erreur, avec la spécialisation `Result<void, E>` ; interopère avec `Option<T>`.
- [x] **8. `Ref<T>` et `RefMut<T>`** (`lib/ref.hpp`) — emprunts non propriétaires refusant de se lier à un temporaire.
- [x] **9. `MemoryError`** (`memory/core/memory_error.hpp`) — erreurs du sous-système, `MemoryResult<T>` et `MemoryStatus`.
- [x] **10. Tests** — 35 tests en phase `Core`, dont le cycle de vie des unions d'`Option` et de `Result`.
- [x] **11. Atomiques** (`memory/sync/atomic.hpp`) — `Atomic<T>` sur les builtins
  du compilateur, `MemoryOrder`, `Fence` ; l'absence de verrou est vérifiée à la
  compilation, un type non atomique refuse de compiler.
- [x] **12. Verrous** (`memory/sync/spinlock.hpp`) — `Spinlock` en
  test-and-test-and-set avec `HAL::CPU::Relax()`, `IrqSpinlock` restaurant
  l'état exact des interruptions, `NullLock` pour les allocateurs mono-cœur.
- [x] **13. Gardes** (`memory/sync/lock_guard.hpp`) — `LockGuard` et
  `TryLockGuard`, polymorphisme statique sur le type de verrou.
- [x] **14. Allocateur d'amorçage** (`memory/pma/bootstrap.hpp`) — découpe la
  carte mémoire pour trouver la plus grande plage libre, distribue linéairement,
  puis se retire en rendant son reliquat au futur PMA.
- [x] **15. Tests** — 15 tests de plus, en phases `Sync` et `Bootstrap` ; 50 au
  total, verts sur les trois architectures.

#### Jalon 2 — Gestionnaire de mémoire physique

- [x] **1. Métadonnées par trame** (`memory/pma/page_metadata.hpp`) — seize
  octets par trame : compteur de références atomique, chaînages, ordre, zone,
  drapeaux. Socle du Copy-on-Write et de la fusion binaire.
- [x] **2. Contrat commun** (`memory/pma/physical_allocator.hpp`) — Concept
  C++20 `PhysicalAllocator` ; les couches supérieures sont paramétrées par leur
  allocateur, sans le moindre appel indirect.
- [x] **3. Balayage de la carte mémoire** (`memory/pma/memory_map.hpp`) —
  `ObstacleSet` et `ForEachGap`, partagés par l'amorçage et le gestionnaire.
- [x] **4. Allocateur à bitmap** (`memory/pma/bitmap.hpp`) — un bit par trame,
  recherche par mots, réservation et libération de plages.
- [x] **5. Allocateur à liste chaînée** (`memory/pma/free_list.hpp`) — temps
  constant, trames isolées seulement ; les liens vivent dans les métadonnées et
  non dans la page libre.
- [x] **6. Allocateur binaire** (`memory/pma/buddy.hpp`) — découpe, fusion et
  coalescence en temps constant, blocs jusqu'à 4 Mio, alignés sur leur taille.
- [x] **7. Zones physiques** (`memory/pma/zone.hpp`) — `DMA`, `DMA32`, `Normal`,
  contraintes d'allocation, repli automatique vers les zones basses.
- [x] **8. Gestionnaire complet** — construit depuis `HAL::BootInfo`, réserve
  l'image du noyau, le firmware et ce que l'amorçage a consommé, puis absorbe le
  reliquat de ce dernier.
- [x] **9. Garde-fou d'édition de liens** — contrôle que l'en-tête Multiboot2
  reste dans les 32 Kio de tête ; un objet sur-aligné suffisait à l'en chasser et
  à rendre la machine muette, sans aucun message.
- [x] **10. Tests** — 16 tests en phase `Pma` ; 66 au total, verts sur les trois
  architectures.
- [ ] Allocateur par nœud NUMA.
#### Jalon 3 — Backends d'architecture et mémoire virtuelle

- [x] **1. Contrat `HardwarePaging`** (`memory/vmm/hardware_paging.hpp`) —
  Concept C++20, sans `virtual` : le choix d'architecture est connu à la
  compilation et ne mérite aucune indirection sur le chemin le plus chaud.
- [x] **2. Parcours générique** (`memory/vmm/page_table_walker.hpp`) — descente,
  création des tables intermédiaires, choix de la plus grande page utilisable,
  mappage, démappage, protection, traduction. Toute la logique, une seule fois.
- [x] **3. Backend x86_64** (`arch/x86_64/paging.hpp`) — PML4 sur quatre
  niveaux, bit NX actif bas, PS pour les blocs, CR3.
- [x] **4. Backend AArch64** (`arch/aarch64/paging.hpp`) — champ AP, UXN/PXN
  indépendants, index MAIR, TTBR0_EL1, TLBI.
- [x] **5. Backend RISC-V** (`arch/riscv64/paging.hpp`) — Sv39 sur trois
  niveaux, R/W/X indépendants, PPN décalé de dix bits, `satp`, `sfence.vma`.
- [x] **6. Sélection unique** (`arch/current_paging.hpp`) — le seul fichier,
  avec `arch/current.hpp`, où une architecture est nommée ; le contrat y est
  vérifié une fois pour toutes.
- [x] **7. Tests** — 8 tests en phase `Vmm`, dont la lecture des tables réelles
  bâties par l'assembleur d'amorçage ; 74 au total.
- [x] **8. Zones de mémoire virtuelle** (`memory/vmm/vma.hpp`) —
  `VirtualMemoryArea`, `MemoryBacking`, table triée à recherche dichotomique ;
  le conteneur est un paramètre de type, remplaçable par un arbre d'intervalles.
- [x] **9. Espaces d'adressage** (`memory/vmm/address_space.hpp`) — zones
  anonymes, à support physique et de garde ; placement automatique ; protection ;
  destruction rendant tables et trames possédées, jamais les autres.
- [x] **10. Gestion du TLB** (`memory/vmm/tlb.hpp`) — invalidation locale, par
  plage, par contexte ; point d'extension pour le *shootdown* inter-cœurs.
- [x] **11. Tests** — 12 tests de plus en phase `Vmm` ; 86 au total.
- [x] **12. Fautes de page** (`memory/vmm/page_fault.hpp`) — `PageFault`
  générique, décodé par chaque backend depuis le code d'erreur x86, `ESR_EL1`
  ou `scause` ; gestionnaire nommant la zone concernée.
- [x] **13. Espace d'adressage du noyau** (`memory/vmm/kernel_space.hpp`) —
  bâtit les tables, les éprouve sur les adresses critiques, puis les active.
- [x] **14. Suppression de `HAL::MMU`** — `hal/mmu.hpp` et les trois `mmu.cpp`
  supprimés ; `kmain` passe par le VMM sur les trois architectures.
- [ ] Durcissement : code en lecture-exécution, données sans exécution — exige
  un mappage en pages de 4 Kio par section du script d'édition de liens.
- [ ] Sv48 sur RISC-V, LA57 sur x86_64.
#### Jalon 4 — Tas du noyau

- [x] **1. Classes de tailles** (`memory/heap/size_classes.hpp`) — dix-sept
  paliers de 8 à 2048 octets, resserrés sous 128 où se concentrent les objets
  d'un noyau ; au-delà, la demande court-circuite les slabs.
- [x] **2. Source de pages** (`memory/heap/page_source.hpp`) — Concept
  `PageSource` et implémentation physique ; c'est le point où se branchera le
  cache par cœur.
- [x] **3. Allocateur slab** (`memory/heap/slab.hpp`) — chaînage libre dans les
  objets eux-mêmes, listes vide / partiel / plein, rétention d'un slab vide.
- [x] **4. Tas du noyau** (`memory/heap/kernel_heap.hpp`) — deux chemins selon
  la taille, provenance retrouvée par les métadonnées de trame.
- [x] **5. Rebranchement** — `malloc`, `free`, `new`, `delete` et leurs
  surcharges dimensionnées et alignées passent par le tas ; l'allocateur
  « bump » sur réserve statique a disparu.
- [x] **6. Tests** — 9 tests en phase `Heap` ; 95 au total.
- [ ] SLUB : cache par cœur au-dessus de `SlabCache`, avec repli sur la source
  globale. Ce qui distingue SLUB du slab est précisément ce cache local ;
  l'écrire avant le support multi-cœur dupliquerait l'allocateur sans rien
  apporter, il est donc rattaché au jalon 5.

#### Jalon 5 — DMA, MMIO et SMP

- [ ] Allocateur physiquement contigu, allocateur DMA, abstraction IOMMU.
- [ ] Mappings MMIO en `MemoryType::Device`, gestion de cohérence de cache.
- [ ] `WriteOnly<T>` : accesseur interdisant la lecture *à la compilation*.
  Aucune des trois architectures ne sait exprimer l'écriture seule dans une
  entrée de table de pages — x86_64 n'a aucun bit pour interdire la lecture,
  RISC-V réserve l'encodage `R=0, W=1`, et les bits AP d'AArch64 en étage 1 ne couvrent que RO et RW. L'intention est donc portée par l'accesseur, là où elle protège réellement : registre d'émission d'un UART dont la lecture dépile la FIFO, sonnette d'interruption inter-cœurs, framebuffer jamais relu.
- [ ] Caches per-CPU, TLB shootdown inter-cœurs.

#### Jalon 6 — Mémoire virtuelle avancée

- [ ] Allocation paresseuse, Copy-on-Write, `MemoryBacking`, `SwapBackend`, `mmap`.

### Reste à faire
- [ ] Ordonnanceur préemptif au-dessus de `HAL::Thread` et `HAL::Timer`.
- [ ] Passage en Ring 3 / EL0 et appels système.

---

## 2. Architecture

L'architecture du système d'exploitation se sépare en deux parties : le **kernel** et l'**os**.

Le kernel permet de faire la transition entre le matériel et le logiciel en proposant une HAL virtuelle sur laquelle se basent toutes les architectures de processeurs (x86_64, aarch64, risc-v, ...). L'OS (Ring 0 ou Ring 3) utilise ces interfaces abstraites sans se soucier du matériel sous-jacent.

---

## 3. Bootstrapping (Multiboot2 / GRUB2)

Pour que le noyau soit chargé par GRUB2 sur une machine x86, il faut utiliser le standard **Multiboot2**. 

### Le processus de démarrage :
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

## 4. Détail des Architectures et Registres

### 4.1. Architecture X86_64

#### L'Interrupt Descriptor Table (IDT) - Entrée 64-bits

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

#### Le registre EFER (Extended Feature Enable Register)

Un registre spécifique au modèle (MSR 0xC0000080) vital pour activer le 64-bits.

| Bit | Nom | Description |
| --- | --- | --- |
| 0 | **SCE** | System Call Extensions : Active les instructions `syscall`/`sysret`. |
| 8 | **LME** | Long Mode Enable : Demande le passage en 64-bits (activé avant la pagination). |
| 10 | **LMA** | Long Mode Active : Le CPU met ce bit à 1 quand le Long Mode est opérationnel. |
| 11 | **NXE** | No-Execute Enable : Active la protection de la mémoire contre l'exécution (bit NX dans les pages). |

#### Le Registre de Contrôle 0 (CR0)

Contrôle les modes de fonctionnement fondamentaux du CPU.

| Bit | Nom | Description |
| --- | --- | --- |
| 0 | **PE** | Protection Enable : 1 = Mode protégé (32/64 bits), 0 = Mode réel (16 bits). |
| 1 | **MP** | Monitor Coprocessor : Interagit avec l'instruction `WAIT`. |
| 2 | **EM** | Emulation : Définit si le FPU (coprocesseur mathématique) est émulé. |
| 16 | **WP** | Write Protect : Interdit au Ring 0 d'écrire dans des pages en lecture seule (vital pour la sécurité). |
| 31 | **PG** | Paging : 1 = Pagination activée (la MMU traduit les adresses virtuelles en physiques). |

#### Le Registre de Contrôle 3 (CR3)

| Bits | Description |
| --- | --- |
| 0 - 2 | Flags de cache (PWT, PCD). |
| 12 - 51 | **Adresse Physique** de la table PML4 (Page Map Level 4). Le CPU lit ce registre à chaque accès mémoire pour la traduction. |

#### Le Registre RFLAGS

| Bit | Nom | Description |
| --- | --- | --- |
| 0 | **CF** | Carry Flag : Retenue mathématique. |
| 6 | **ZF** | Zero Flag : Résultat d'une opération valant zéro. |
| 9 | **IF** | Interrupt Enable Flag : 1 = Le CPU accepte les interruptions masquables (clavier, timer). 0 = Ignorées (`cli`). |
| 12 - 13 | **IOPL** | I/O Privilege Level : Niveau requis pour utiliser les instructions `in`/`out` (0 = Kernel). |

---

### 4.2. Architecture AArch64 (ARMv8)

Contrairement au x86, ARM utilise un modèle d'**Exception Levels (EL)** :
- **EL0** : Applications Utilisateur (Ring 3 x86).
- **EL1** : Noyau OS (Ring 0 x86).
- **EL2** : Hyperviseur.
- **EL3** : Firmware sécurisé (TrustZone).

Notre HAL doit configurer le noyau pour tourner en **EL1**.

#### Registre SCTLR_EL1 (System Control Register)

Contrôle les fonctionnalités architecturales globales au niveau d'exception 1.

| Bit | Nom | Description |
| --- | --- | --- |
| 0 | **M** | MMU Enable : Active la pagination pour EL0/EL1. |
| 1 | **A** | Alignment Check : Génère une exception si un accès mémoire n'est pas aligné. |
| 2 | **C** | Data Cache : Active le cache de données. |
| 12 | **I** | Instruction Cache : Active le cache d'instructions. |
| 25 | **EE** | Exception Endianness : 0 = Little-endian, 1 = Big-endian. |

#### PSTATE (Process State) / SPSR (Saved Program Status Register)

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

#### VBAR_EL1 (Vector Base Address Register)

Sur ARM, il n'y a pas d'IDT avec des descripteurs complexes. VBAR_EL1 pointe simplement vers l'adresse de base d'une table dans le code source. Chaque type d'exception a un offset fixe (tous les 0x80 octets) depuis cette adresse.

| Bits | Description |
| --- | --- |
| 11 - 63 | **Adresse de base** : Pointeur physique/virtuel vers la table des vecteurs d'exceptions EL1. Les bits 0-10 sont réservés (la table doit être alignée sur 2 Ko). |

#### TCR_EL1 (Translation Control Register)

Configure la structure de la pagination (MMU) sur ARM, qui gère deux espaces simultanés (TTBR0 pour l'espace User, TTBR1 pour l'espace Kernel).

| Bits | Nom | Description |
| --- | --- | --- |
| 0 - 5 | **T0SZ** | Taille de l'espace d'adressage User (TTBR0). Calcule la taille : `2^(64 - T0SZ)`. |
| 14 - 15 | **TG0** | Granularité User : 00 = 4 Ko, 01 = 64 Ko, 10 = 16 Ko. |
| 16 - 21 | **T1SZ** | Taille de l'espace d'adressage Kernel (TTBR1). |
| 30 - 31 | **TG1** | Granularité Kernel : 10 = 4 Ko, 11 = 64 Ko, 01 = 16 Ko. |

---

### 4.3. Architecture RISC-V 64 bits (RV64)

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

#### Le registre SATP (Supervisor Address Translation and Protection)

`satp` réunit en un seul registre ce que le x86 répartit entre `CR0.PG` et
`CR3` : écrire un mode non nul active la pagination immédiatement.

| Bits | Nom | Description |
| --- | --- | --- |
| 0 - 43 | **PPN** | Numéro de page physique de la table racine (l'adresse divisée par 4096). |
| 44 - 59 | **ASID** | Identifiant d'espace d'adressage, pour éviter de purger tout le TLB. |
| 60 - 63 | **MODE** | 0 = pas de traduction, 8 = Sv39 (3 niveaux), 9 = Sv48 (4 niveaux). |

#### Entrée de table de pages Sv39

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

#### Le registre SSTATUS

| Bit | Nom | Description |
| --- | --- | --- |
| 1 | **SIE** | Supervisor Interrupt Enable : équivalent de `IF` (x86) ou du masque `I` (ARM). |
| 5 | **SPIE** | Valeur qu'avait SIE avant la trappe, restaurée par `sret`. |
| 8 | **SPP** | Mode d'où venait la trappe : 0 = U, 1 = S. |
| 18 | **SUM** | Autorise le noyau à lire les pages marquées « utilisateur ». |
| 19 | **MXR** | Rend lisibles les pages seulement exécutables. |

#### Le registre SCAUSE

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

## 5. Description des modules

### Arborescence

```
kernel/
  src/main.cpp              kmain() : séquence de démarrage, identique à toutes les architectures
  include/
    std/                    <cstdint>, <cstddef>, <cstdarg> sans extension (voir plus bas)
    cstdint.hpp ...         remplaçants bare-metal des en-têtes standard
    hal/                    l'interface que l'OS voit : la seule API stable
    test/                   framework de tests exécutés au démarrage
    kernel/                 services du noyau indépendants du matériel
    arch/<arch>/            descriptions de registres, publiques mais spécifiques
  src/
    core/                   console formatée, panic, mémoire, chaînes, BootInfo,
                            lecteur de Device Tree partagé par ARM et RISC-V
    test/                   lanceur de tests et suites du noyau
    arch/<arch>/            implémentation de la HAL pour une architecture
      boot/                 assembleur de démarrage, vecteurs, commutation de contexte
      include/              en-têtes privés à l'architecture (GDT, IDT, PIC, GIC…)
      arch.mk               chaîne de compilation, drapeaux, script de liens, QEMU
      linker.ld             disposition mémoire de l'image
os/                         couche au-dessus du noyau (point d'entrée OsMain)
```

### La HAL (`kernel/include/hal/`)

| Module | Rôle | x86_64 | AArch64 | RISC-V 64 |
| --- | --- | --- | --- | --- |
| `cpu` | Arrêt, masquage des interruptions, identification | GDT + TSS, CPUID, `cli`/`sti` | EL1 + SCTLR_EL1, MIDR_EL1, `daifset`/`daifclr` | mode S, `sstatus.SIE`, identité via SBI |
| `interrupt` | Table des vecteurs et contrôleur | IDT 64 bits + PIC 8259A | VBAR_EL1 + GICv2 | `stvec` + PLIC |
| `mmu` | Pagination, `Map`/`Unmap`/`SetFlags` | PML4 → PDPT → PD → PT (CR3) | L0 → L3 (TTBR0/TTBR1, MAIR, TCR) | Sv39, 3 niveaux (`satp`) |
| `timer` | Tick périodique et callbacks | PIT 8254 sur l'IRQ 0 | Generic Timer sur le PPI 27 | CSR `time` + `sbi_set_timer` |
| `io` | Accès aux périphériques | `in`/`out` + MMIO | MMIO seul (`HasPortIo()` renvoie `false`) | MMIO seul |
| `thread` | Contexte matériel d'un fil | pile + rbx/rbp/r12-r15 | pile + x19-x30 | pile + ra/s0-s11 |
| `console` | Diagnostic précoce | VGA texte 80x25 + UART 16550 | UART PL011 | UART NS16550A projeté en mémoire |
| `boot_info` | Carte mémoire normalisée | tags Multiboot2 | Device Tree aplati | Device Tree aplati |

Trois façons très différentes de recevoir la main s'y trouvent réunies : sur
x86_64, le noyau est un exécutable Multiboot2 que GRUB2 charge en mode protégé 32 bits, à charge pour lui de passer en Long Mode ; sur AArch64, le firmware saute directement sur l'image, éventuellement à un niveau d'exception trop élevé ; sur RISC-V, un firmware en mode machine (OpenSBI) reste résident et continue de rendre des services au noyau, qui s'exécute en mode superviseur.

`HAL::EarlyInit()` absorbe ces trois protocoles ; le reste de `kmain()` est
identique.

### Le gestionnaire de mémoire physique (`memory/pma/`)

**Rôle.** Distribuer et reprendre des trames de RAM. Il ne connaît ni processus,
ni espaces d'adressage, ni permissions : uniquement des adresses physiques.

**Trois allocateurs, trois compromis.**

| | Allocation | Contiguïté | Coût mémoire |
| --- | --- | --- | --- |
| Bitmap | linéaire | recherche de plage | 1 bit / trame |
| Liste chaînée | constante | impossible | 0 (dans les métadonnées) |
| Binaire (buddy) | constante | garantie et alignée | 16 octets / trame |

Le binaire est celui du noyau ; les deux autres servent à l'amorçage, aux petites
configurations, et de référence indépendante pour vérifier le premier.

**L'astuce du compagnon.** Un bloc de 2^n trames alignées a ses n bits de poids
faible nuls : basculer le bit n donne l'autre moitié du bloc de rang supérieur.
Fusionner devient donc aussi rapide qu'allouer — un OU exclusif — au lieu
d'exiger une recherche.

> La numérotation est **absolue**, non relative au début de la plage gérée. C'est
> ce qui garantit qu'un bloc d'ordre n est réellement aligné sur 2^n trames dans
> l'espace physique, ce qu'exige un contrôleur DMA. Une numérotation relative
> n'obligerait à aligner que la plage, gaspillant jusqu'à 4 Mio à son début.

**Métadonnées.** Seize octets par trame — 0,4 % de la mémoire décrite. La table
couvre l'intervalle des trames *utilisables*, et son indexation part de la
première d'entre elles. Ce n'est pas un détail : sur la machine x86_64 de QEMU la
carte déclare une région réservée à `0xFD00000000`, soit 1 Tio d'étendue pour
128 Mio de RAM ; se dimensionner sur cette borne réserverait 4 Gio de métadonnées.
Sur ARM et RISC-V, où la RAM commence à 1 ou 2 Gio, une indexation partant de la
trame zéro gaspillerait des mégaoctets à décrire un trou.

**Zones.** Toute la mémoire n'est pas équivalente : un contrôleur ISA n'adresse
que 24 bits, une carte PCI ancienne que 32. Les zones réservent les adresses
basses, rares, à ceux qui n'ont pas le choix. Le repli va toujours vers le bas —
de la mémoire ordinaire peut être servie depuis la zone DMA, jamais l'inverse.
Il n'y a pas de zone `HighMemory` : elle n'a de sens qu'en 32 bits.

**Contraintes.** Un alignement plus sévère que la taille du bloc demandé est
satisfait en servant un bloc *plus grand*, jamais en tirant au sort jusqu'à
tomber juste. La libération retrouve l'ordre réellement alloué dans les
métadonnées : rendre l'ordre demandé perdrait la différence à jamais.

**Amorçage.** La dépendance est circulaire — le gestionnaire physique a besoin de
mémoire pour ses structures, le gestionnaire virtuel a besoin de trames pour ses
tables. Le `BootstrapAllocator` la rompt : il avance un curseur dans la plus
grande plage libre de la carte, ne recycle rien, puis se retire en rendant son
reliquat. La part qu'il a consommée rejoint les obstacles *avant* tout versement :
un allocateur binaire ayant déjà fusionné ses blocs, il serait impossible de l'en
retrancher après coup.

### Les backends de pagination (`arch/<arch>/paging.hpp`)

**Ce que les trois architectures partagent.** Beaucoup plus qu'il n'y paraît :
toutes découpent l'adresse virtuelle en tranches de neuf bits indexant des
tables de 512 entrées, toutes autorisent une entrée à désigner soit la table du
niveau inférieur, soit directement un bloc de mémoire.

Ce qui diffère tient entièrement dans **l'encodage d'une entrée**. La logique de
parcours vit donc une seule fois, dans `PageTableWalker`, et chaque backend ne
fournit qu'un descripteur de format d'une centaine de lignes.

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

**Vérification par lecture croisée.** Le test `paging.tables_reelles` interroge
les tables *actives*, bâties par l'assembleur d'amorçage et non par le backend.
Lire correctement un format qu'on n'a pas écrit soi-même prouve que le décodage
est juste, et pas seulement symétrique de l'encodage — une erreur miroir
passerait inaperçue à travers un simple aller-retour.

### Les espaces d'adressage (`memory/vmm/`)

**Ce qu'ils ajoutent au backend.** Le backend sait poser une traduction ; il ne
sait pas ce que *représente* une plage, ni où en trouver une de libre, ni qui
possède les trames qu'elle utilise. L'espace d'adressage tient ce registre — les
VMA — et offre une interface où l'appelant ne fournit plus d'adresse physique.

**Une VMA n'est pas une traduction.** Elle décrit une plage *logique* : ses
bornes, ses droits, et d'où vient son contenu. Les tables, elles, ne décrivent
que ce qui est mappé à l'instant présent. Cette différence porte tout le reste :
c'est parce qu'une zone existe sans que ses pages soient mappées qu'on pourra
réserver sans consommer, et parce qu'elle sait d'où vient son contenu qu'une
faute de page pourra le fabriquer.

**Qui possède quoi** — la question la plus facile à se tromper :

| | Démappées | Libérées |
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

**Pages de garde.** Une zone marquée `Guard` réserve la plage sans rien y
mapper : toute référence faute. Placée sous une pile, elle transforme un
débordement silencieux — qui corromprait la structure voisine — en faute franche.

### Les fautes de page

Trois architectures, trois mécanismes sans rien de commun — et un seul
diagnostic :

| | Adresse | Nature de l'accès | Absence ou refus |
| --- | --- | --- | --- |
| x86_64 | `CR2` | bits 1 et 4 du code d'erreur | bit 0 : la page *était* présente |
| AArch64 | `FAR_EL1` | classe d'exception et bit WnR | champ DFSC : `0b0001xx` ou `0b0011xx` |
| RISC-V | `stval` | `scause` 12, 13 ou 15 | **indiscernable** |

Le dernier cas mérite une note : `scause` vaut « faute de page » aussi bien pour
une traduction absente que pour un refus de droits. La seule façon de trancher
est de consulter les tables — ce que fait le backend, et qui est exact puisque la
faute vient d'être prise et que l'espace d'adressage n'a pas pu changer depuis.

Le gestionnaire nomme la **zone** concernée quand il y en a une, ce qui dit
beaucoup plus qu'une adresse : `pile-garde [0x…] --- (garde)` désigne un
débordement de pile, là où l'adresse seule n'aurait rien appris.

### Bascule des tables : une opération sans filet

Activer des tables incomplètes ne produit aucun message. Le processeur faute sur
l'instruction suivante, faute à nouveau en tentant de traiter cette faute, et la
machine redémarre en boucle — écran muet. Les nouvelles tables sont donc
éprouvées **avant** d'être activées, sur les adresses dont dépend la survie du
noyau : le code courant, ses données, la pile, la table des métadonnées. Une
seule sonde manquante annule la bascule et rapporte laquelle.

### Le tas du noyau (`memory/heap/`)

**Deux chemins.** Sous 2 Kio, la demande passe par le cache de slabs de sa
classe : allocation et libération en temps constant. Au-delà — ou si
l'alignement dépasse celui d'un objet — elle va droit au gestionnaire de pages.

**Le chaînage vit dans les objets libres.** Un bloc libre n'a pas de contenu à
préserver : autant y ranger l'index du suivant. Allouer devient un dépilage,
libérer un empilage, sans structure annexe.

**Retrouver le slab depuis l'objet.** À la libération, l'appelant ne fournit
qu'un pointeur. Un slab occupant exactement une page alignée, masquer les douze
bits de poids faible donne l'en-tête. C'est toute la raison pour laquelle un
slab ne fait qu'une page.

**Retrouver la taille sans en-tête.** `operator delete(void*)` existe sans
taille. Plutôt qu'un préfixe devant chaque bloc — seize octets perdus par
allocation, et une occasion de corruption de plus — le tas consulte les
métadonnées de la trame : le drapeau `Slab` distingue les deux chemins, et
l'ordre du bloc y était déjà enregistré par l'allocateur binaire.

**Rétention d'un slab vide.** Chaque cache garde un slab entièrement libre au
lieu de le rendre. Sans cela, une charge oscillant autour d'un seuil relâcherait
et reprendrait une page à chaque aller-retour. `Trim()` force la restitution.

> Ce comportement a fait échouer un de mes tests : la ligne de base était relevée
> avant que les slabs retenus par les tests précédents ne soient rendus. Le test
> avait tort, pas le tas — mais il aura fallu la vérification du compte de trames
> pour le voir.

### Le framework de tests (`test/framework.hpp`)

Chaque composant livré embarque ses tests, exécutés **au démarrage du noyau**, sur les trois architectures.

**Rôle.** Vérifier un composant dans les conditions réelles de son fonctionnement — même processeur, même MMU, même contrôleur d'interruptions — plutôt que sur une machine hôte au comportement différent.

**Enregistrement.** Les scripts d'édition de liens du projet ne contiennent pas de `.init_array` : aucun constructeur statique n'est exécuté, et un objet global auto-inscrit ne fonctionnerait donc pas. `REGISTER_TEST` dépose à la place un descripteur constant dans une section dédiée `ktests`, que l'éditeur de liens concatène et borne par `__ktests_start` / `__ktests_end`. Le lanceur parcourt ce tableau : rien n'est alloué, rien n'est construit avant `kmain`.

> L'alignement des descripteurs est forcé à 8 octets. Sans cela, le compilateur aligne la section sur 32 octets et l'éditeur de liens insère du bourrage entre les fragments issus de deux unités de compilation : le tableau serait alors parcouru de travers. Le lanceur vérifie d'ailleurs à l'exécution que la taille de la section est un multiple exact de celle d'un descripteur.

**Ordre d'exécution.** Un test appartient à une `Phase`, qui correspond à un
point précis de la séquence de démarrage — un test du gestionnaire physique ne peut pas s'exécuter avant que celui-ci n'existe. À l'intérieur d'une phase, le champ `order` départage. Le tri porte sur `(phase, order, suite, name)` : l'ordre est donc déterministe et indépendant de l'ordre d'édition de liens des objets.

| Phase | Point de la séquence |
| --- | --- |
| `Core` | types, arithmétique, manipulation de bits — aucune dépendance |
| `Sync` | atomiques et verrous, une fois les interruptions actives |
| `Bootstrap`, `Pma`, `Vmm`, `Heap`, `Dma`, `Smp`, `Late` | après le sous-système correspondant |

**Écrire un test.**

```cpp
REGISTER_TEST(bitmap, allocation_simple, kernel::test::Phase::Pma, 10) {
    KTEST_ASSERT(bitmap.Initialise());          // interrompt le test si faux
    KTEST_EXPECT_EQ(bitmap.FreeCount(), 128u);  // signale et poursuit
}
```

`KTEST_ASSERT_*` interrompt le test dès que la suite n'aurait plus de sens ;
`KTEST_EXPECT_*` poursuit, ce qui permet de récolter plusieurs erreurs d'un coup. Les comparaisons affichent les deux valeurs quand elles sont représentables sur 64 bits. Attention : la vérification est comptabilisée *avant* l'évaluation des opérandes, ce qui se remarque uniquement si le test lit lui-même `ctx.Checks()`.

**Sortie et intégration.** Un échec s'annonce par `[FAILED]`, le mot que la cible `make test` recherche déjà : un test noyau en échec fait donc échouer la construction, sans aucune modification du Makefile.
 construction, sans aucune modification du Makefile.

```
Tests -- phase Core (10) :
  framework.enregistrement .................. OK  (2 verifications)
  bit.puissances_de_deux .................... OK  (15 verifications)
[FAILED] framework.comptage : ctx.Checks() == 3u -- gauche = 0x4, droite = 0x3  (self_test.cpp:35)
[TESTS] phase Core : 9/10 reussis
```

`make TESTS=0` retire les tests de l'image : le corps de chaque test reste
compilé — donc vérifié par le compilateur — mais n'est ni enregistré ni exécuté, et la section `ktests` est vide.

### Pourquoi des en-têtes standard maison

La libstdc++ installée sur la machine de développement est compilée *pour cette machine* : ses en-têtes ne sont pas utilisables en cross-compilation. Le projet compile donc avec `-nostdinc++` et fournit ses propres remplaçants sous `kernel/include/std/` : `<cstdint>`, `<cstddef>`, `<cstdarg>`, `<type_traits>`, `<utility>`, `<new>`, `<concepts>` et `<bit>`. Ils réexportent dans `std::` ce que le compilateur fournit déjà en *freestanding*, et s'appuient sur ses builtins pour ce que le langage seul ne permet pas d'exprimer.

Ce répertoire est le seul, avec `kernel/include/`, à figurer dans les chemins
d'inclusion : tout en-tête du noyau s'inclut par son chemin complet (`memory/pma/buddy.hpp`), ce qui évite qu'un fichier homonyme d'une autre architecture — trois `arch/<arch>/paging.hpp`, par exemple — ne soit résolu au hasard de l'ordre des `-I`.

---

## 6. Compilation et exécution

```bash
make                     # construit TOUTES les architectures présentes
make ARCH=riscv64        # n'en construit qu'une   (ou : make build-riscv64)

make run ARCH=aarch64    # démarre QEMU sur l'image choisie (ou : make run-aarch64)

make test-all            # démarre chaque architecture sans interface et vérifie
make test ARCH=x86_64    # qu'elle atteint bien la couche OS

make archs               # inventaire : média, compilateur, image produite
make TESTS=0             # construit sans les tests noyau embarqués
make clean / re / help
```

L'architecture par défaut est celle de l'hôte quand elle est supportée : c'est la seule qui puisse bénéficier de l'accélération matérielle (`-enable-kvm`), et celle qu'on relance le plus souvent. Préciser `ARCH=` en ligne de commande exprime une intention : seule cette architecture est alors construite.

### Ajouter une architecture

Les architectures sont **découvertes automatiquement** : est une architecture
tout répertoire de `kernel/src/arch/` pourvu d'un `arch.mk`. En déposer un
nouveau suffit à l'ajouter partout — construction, exécution, tests, aide — sans toucher au Makefile. Ce fichier décrit la chaîne de compilation, le script d'édition de liens, le média d'amorçage et l'invocation de QEMU ; le reste du Makefile ne connaît que la structure du projet.

### Chaîne de compilation

| Architecture | Compilateur | Assembleur | Éditeur de liens | Média d'amorçage |
| --- | --- | --- | --- | --- |
| x86_64 | `g++` natif | `nasm` | `ld` | ISO GRUB2 (Multiboot2) |
| aarch64 | `aarch64-*-g++` sinon `clang++ --target=aarch64-none-elf` | le compilateur (`.S`) | `ld` croisé sinon `ld.lld` | image brute `-kernel` |
| riscv64 | `riscv64-*-g++` sinon `clang++ --target=riscv64-unknown-elf` | le compilateur (`.S`) | `ld` croisé sinon `ld.lld` | ELF `-kernel`, relayé par OpenSBI |

Aucun GCC croisé n'est indispensable : Clang cible toutes les architectures
nativement, et chaque `arch.mk` bascule automatiquement sur lui si le GCC croisé correspondant est absent. La conversion en image brute demande alors
`llvm-objcopy`, l'`objcopy` de binutils ne sachant lire que les objets de l'hôte.

Le jeu d'instructions RISC-V retenu est `rv64imac_zicsr_zifencei`. `zicsr` doit être demandé explicitement : depuis la version 2.2 de la spécification, l'accès aux CSR ne fait plus partie du jeu de base, et sans lui la moindre instruction `csrr` est refusée à l'assemblage. Le flottant est volontairement exclu, le noyau ne sauvegardant pas l'état FPU lors d'un changement de contexte.

### Pourquoi un média de démarrage différent par architecture

| Architecture | Média | Raison |
| --- | --- | --- |
| x86_64 | ISO GRUB2 | GRUB cherche l'en-tête Multiboot2 dans les 32 Kio de tête |
| aarch64 | binaire brut | voir ci-dessous |
| riscv64 | ELF | OpenSBI lit l'ELF et transmet le Device Tree dans tous les cas |

Une ISO n'est amorçable que si un couple firmware + chargeur sait la lire. Sur la machine `virt` de QEMU, en AArch64 comme en RISC-V, cela suppose une chaîne UEFI complète et les modules GRUB `arm64-efi` / `riscv64-efi` — que ces architectures n'ont de toute façon aucune raison d'exiger, QEMU sachant charger directement une image en mémoire. Chaque architecture utilise donc le média que sa plateforme attend réellement.

### Pourquoi une image brute sur AArch64

Devant un fichier ELF, QEMU choisit un démarrage « bare metal » : il ne charge aucun Device Tree et laisse `x0` à zéro. C'est l'en-tête d'image Linux AArch64 placée en tête de `boot/boot.S` — l'équivalent ARM de l'en-tête Multiboot2 — qui lui fait charger l'image à l'adresse voulue et transmettre le DTB.

### Ce que vérifie `make test`

Le test démarre le noyau sans interface, journalise le port série et contrôle
deux choses : que le marqueur de fin de `kmain()` apparaît, et qu'aucune étape d'initialisation n'a rapporté `[FAILED]`. Un seul démarrage couvre ainsi le chargeur, la console, les tables de descripteurs, le contrôleur d'interruptions, la MMU et la minuterie. En cas d'échec, la fin du journal est affichée et le code de retour est non nul, ce qui rend la cible utilisable en intégration continue.

```
$ make test-all
[TEST]   aarch64  demarrage sous QEMU (20s max)... OK
[TEST]   riscv64  demarrage sous QEMU (30s max)... OK
[TEST]   x86_64   demarrage sous QEMU (20s max)... OK

== Les 3 architectures demarrent correctement ==
```
