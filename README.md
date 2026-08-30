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
- [x] ~~Interface `MMU`~~ — **absorbée par le jalon 3.** `hal/mmu.hpp` et les
  trois `mmu.cpp` ont été supprimés ; la pagination passe désormais par le
  Concept `HardwarePaging` et `AddressSpace`. La ligne est conservée barrée
  plutôt que retirée : elle documente une étape réellement franchie.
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
- [ ] SLUB — reporté au jalon 5 bis, après le démarrage des cœurs secondaires :
  ce qui le distingue du slab est son cache par cœur, qui n'a pas d'objet tant
  qu'un seul cœur s'exécute.

#### Jalon 5 — DMA et MMIO

- [x] **1. `DeviceAddress`** (`memory/core/address.hpp`) — quatrième famille
  d'adresses, distincte de la physique. Sans IOMMU les deux coïncident, mais les
  confondre rendrait chaque pilote à reprendre le jour où une IOMMU s'interpose.
- [x] **2. Entretien des caches** (`arch/<arch>/cache.hpp`, `current_cache.hpp`)
  — `CleanRange`, `InvalidateRange`, `FlushRange`, barrières. Troisième et
  dernier point de sélection d'architecture du sous-système.
- [x] **3. Allocateur contigu** (`memory/dma/contiguous_allocator.hpp`) —
  s'appuie sur l'allocateur binaire, qui garantit déjà contiguïté et alignement ;
  plafonne à 4 Mio et le dit franchement.
- [x] **4. Abstraction IOMMU** (`memory/dma/iommu.hpp`) — Concept
  `IommuBackend` et implémentation `NoIommu` à traduction identité.
- [x] **5. Tampons DMA** (`memory/dma/dma_allocator.hpp`) — trois adresses par
  tampon, contraintes de portée et d'alignement, discipline de cohérence
  `PrepareForDevice` / `CompleteFromDevice`.
- [x] **6. Projection MMIO** (`memory/mmio/mmio_mapping.hpp`) —
  `MemoryType::Device` obligatoire, accesseurs `Register`, `ReadOnly` et
  `WriteOnly`. L'écriture seule n'étant représentable dans aucune entrée de
  table de pages des trois architectures, elle est appliquée par le compilateur.
- [x] **7. Tests** — 7 tests en phase `Dma` ; 102 au total.
- [ ] Réserve contiguë dédiée, pour les tampons dépassant 4 Mio.

#### Jalon 5 bis — SMP, cœurs secondaires, STUB et infrastructure multi-threading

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
* fournir les primitives nécessaires au STUB et au système de threading.

Le principe fondamental est le même que pour la MMU :

> **Le kernel générique décrit ce qu'il veut faire ; le backend d'architecture décrit comment le processeur le fait.**

Le code commun ne doit donc jamais connaître directement `APIC`, `PSCI`, `SBI`, `ICR`, `MPIDR_EL1`, `mhartid`, etc.

---

##### 5 bis.1 — Définir le modèle abstrait d'un CPU

Les identifiants matériels (APIC ID, MPIDR, hartid) ne sont ni continus, ni prévisibles (ex: les APIC IDs peuvent être 0, 2, 4, 8). Si'il sont utilisés comme index de tableau, ils corrompront la mémoire.

* [ ] **Créer `CpuId`** dans un module `cpu/` — **pas** dans `memory/core/`.
  L'identité d'un processeur n'est pas un concept mémoire, et l'y ranger
  brouillerait une séparation de couches jusqu'ici tenue.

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
  * hart ID RISC-V ;

  dans les couches génériques.

  Le backend transforme l'identifiant matériel en identifiant logique utilisé par le kernel.

* [ ] **Définir `CpuLocal`**

  Chaque CPU doit posséder un état logiciel indépendant :

  > Nommé `CpuLocal` et non `CpuState` : ce dernier désignait aussi
  > l'énumération `Offline` / `Starting` / `Online` / `Stopping` / `Halted` juste
  > en dessous. Deux entités homonymes dans le même module se confondraient à la
  > première relecture ; l'énumération devient `CpuStatus`.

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

* [ ] Créer `CpuTopology` : Un registre global qui mappe les IDs matériels vers les CpuId logiques.
  

---

##### 5 bis.2 — Détecter les processeurs disponibles

* [ ] **Étendre `BootInfo` afin de représenter les CPU disponibles.**

  La HAL doit pouvoir fournir une liste abstraite :

  ```text
  CPU 0 → Boot CPU
  CPU 1 → Secondary
  CPU 2 → Secondary
  CPU 3 → Secondary
  ...
  ```

* [ ] **Créer une abstraction `CpuTopology`.**

  Elle doit permettre de connaître :

  ```cpp
  CpuTopology::Count()
  CpuTopology::BootCpu()
  CpuTopology::GetCpu(index)
  CpuTopology::OnlineCount()
  ```

* [ ] **Ne pas supposer que les identifiants matériels sont continus.**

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

---

##### 5 bis.3 — Créer le backend `SmpBackend`

* [ ] **Créer un Concept `SmpBackend`.**

  Le contrat doit fournir au minimum :

  ```cpp
  template<typename T>
  concept SmpBackend = requires {
      T::Initialize();
      T::CpuCount();
      T::CurrentCpu();
      T::StartCpu(CpuId, PhysicalAddress entry_point, VirtualAddress stack_top);
      T::StopCpu(...);
      T::SendIpi(CpuId, IpiReason);
  };
  ```

  Les signatures exactes doivent utiliser les types forts du kernel.

* [ ] Implémenter les backends spécifiques :

  - x86_64 : Local APIC (Séquence INIT-SIPI-SIPI). Le trampoline doit être en 16-bits (Real Mode) puis repasser en 64-bits.

  - AArch64 : Appel SMC/HVC via PSCI (CPU_ON).

  - RISC-V64 : Appel ecall via OpenSBI (extension HSM, sbi_hart_start).

* [ ] **Créer un point de sélection unique :**

  ```text
  arch/current_smp.hpp
  ```

  Ce fichier doit être l'unique endroit où le code générique sélectionne :

  ```text
  x86_64
  aarch64
  riscv64
  ```

* [ ] **Interdire les `#ifdef ARCH_*` dans le SMP générique.**

  Les différences doivent rester dans :

  ```text
  arch/x86_64/
  arch/aarch64/
  arch/riscv64/
  ```

---

##### 5 bis.4 — Démarrer le cœur secondaire x86_64

* [ ] **Implémenter le Local APIC.**

  Remplacer progressivement le PIC comme mécanisme principal des interruptions SMP.

* [ ] **Implémenter l'initialisation du Local APIC.**

  Le backend doit gérer notamment :

  ```text
  APIC ID
  APIC base
  LVT
  Timer
  ICR
  EOI
  ```

* [ ] **Implémenter l'énumération des processeurs.**

  Prévoir une abstraction permettant ultérieurement d'utiliser les informations ACPI/MADT.

* [ ] **Implémenter la séquence INIT/SIPI.**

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

* [ ] **Créer un trampoline SMP x86_64.**

  Le trampoline doit être minimal et indépendant du kernel C++ complexe.

  > **Deux contraintes matérielles à connaître avant de l'écrire.** Le vecteur
  > d'un SIPI est un numéro de page sur huit bits : l'adresse de démarrage vaut
  > `vecteur << 12` et ne peut donc **pas dépasser 1 Mio**. Le cœur secondaire y
  > démarre en **mode réel 16 bits**, sans pagination ni GDT — le trampoline doit
  > refaire lui-même tout le chemin qu'a parcouru `boot.asm`.
  >
  > Or `InitialiseKernelSpace` projette aujourd'hui `[0, DEVICE_LIMIT)` — le
  > premier mégaoctet — avec `Attributes::DeviceRegisters`, soit
  > `MemoryPermissions::ReadWrite` : **non exécutable**. En l'état, le trampoline
  > ne pourrait pas s'exécuter là où le matériel impose de le placer.
  >
  > Il faudra donc réserver une page basse, y recopier le trampoline au
  > démarrage, et la mapper en mémoire normale exécutable. C'est une
  > modification du plan d'adressage du noyau, à prévoir dans le jalon, et non
  > un détail d'implémentation du pilote.

  Il doit notamment :

  ```text
  entrer dans l'état CPU attendu
  charger la GDT nécessaire
  charger la pile du CPU
  initialiser les registres nécessaires
  établir le contexte CPU-local
  appeler le bootstrap C++
  ```

* [ ] **Ne pas faire démarrer directement un AP dans `kmain()`.**

  Le code doit passer par une abstraction générique :

  ```cpp
  Smp::StartCpu(cpu_id, entry_point, context);
  ```

---

##### 5 bis.5 — Démarrer le cœur secondaire AArch64

* [ ] **Créer le backend PSCI.**

  AArch64 doit utiliser PSCI lorsque la plateforme le fournit.

* [ ] **Implémenter `CPU_ON`.**

  Le BSP doit pouvoir demander au firmware :

  ```text
  CPU_ON(target_cpu, entry_point, context)
  ```

* [ ] **Créer le trampoline ARM64.**

  Il doit initialiser :

  ```text
  SP
  TPIDR_EL1
  contexte CPU-local
  état d'exception
  ```

  avant d'appeler le code C++ générique.

* [ ] **Vérifier le contexte MMU du CPU secondaire.**

  Tous les CPU doivent rejoindre le kernel avec un espace d'adressage cohérent.

* [ ] **Documenter les barrières nécessaires lors du démarrage.**

  Le BSP doit publier les données de démarrage avant de demander au CPU secondaire de les consommer.

---

##### 5 bis.6 — Démarrer les harts secondaires RISC-V64

* [ ] **Implémenter le backend SBI HSM.**

  Utiliser :

  ```text
  sbi_hart_start()
  ```

  pour réveiller les harts secondaires.

* [ ] **Créer le trampoline RISC-V64.**

  Il doit récupérer :

  ```text
  hartid
  contexte de démarrage
  stack
  page table
  ```

* [ ] **Initialiser `tp` avec les données CPU-locales.**

  Le registre `tp` peut servir de base efficace pour accéder aux données per-CPU.

* [ ] **Vérifier l'état de `satp` et du TLB.**

  Le hart secondaire doit rejoindre le kernel avec un contexte MMU valide.

---

##### 5 bis.7 — Initialisation commune d'un CPU secondaire

* [ ] **Créer `Cpu::EarlyInit()` générique.**

* [ ] **Créer `Cpu::SecondaryInit()` générique.**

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

* [ ] **Créer une barrière de synchronisation BSP/AP.**

  Le BSP doit pouvoir attendre :

  ```cpp
  while (OnlineCount() != ExpectedCpuCount()) {
      Cpu::Relax();
  }
  ```

  sans dépendre d'un mutex bloquant.

---

##### 5 bis.8 — Données per-CPU

* [ ] **Créer un système `PerCpu<T>`.**

  Le but est de pouvoir déclarer :

  ```cpp
  PerCpu<Scheduler> scheduler;
  PerCpu<Thread*> current_thread;
  PerCpu<CpuStats> statistics;
  ```

  avec une instance différente par CPU.

* [ ] **Créer `CpuLocal` comme structure racine.**

  Exemple :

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

* [ ] **Fournir `Cpu::Current()` sans indirection globale coûteuse.**

  Utiliser le mécanisme adapté à chaque architecture :

  ```text
  x86_64 → GS base / MSR
  AArch64 → TPIDR_EL1
  RISC-V → tp
  ```

  Le code générique ne doit cependant jamais connaître ces registres.

* [ ] **Créer un backend `PerCpuBackend`.**

---

##### 5 bis.9 — Interruptions inter-processeurs (IPI)

Les IPI constituent le mécanisme fondamental permettant aux CPU de communiquer rapidement entre eux.

* [ ] **Créer une abstraction générique `Ipi`.**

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

* [ ] **Créer :**

  ```cpp
  SendIpi(CpuId cpu, IpiReason reason);
  SendIpiAll(IpiReason reason);
  SendIpiOthers(IpiReason reason);
  ```

* [ ] **Backend x86_64 :**

  ```text
  Local APIC ICR
  ```

* [ ] **Backend AArch64 :**

  ```text
  GIC SGI
  ```

* [ ] **Backend RISC-V64 :**

  utiliser le mécanisme d'IPI fourni par la plateforme/SBI ou par l'extension matérielle disponible.

* [ ] **Ajouter un handler générique IPI.**

  Le dispatcher doit transformer :

  ```text
  interruption matérielle
        ↓
  raison IPI
        ↓
  action kernel
  ```

---

##### 5 bis.10 — Préemption

Avant l'ordonnanceur, créer les primitives nécessaires à la préemption.

* [ ] **Créer un compteur `preempt_disable`.**

  Exemple :

  ```cpp
  Cpu::DisablePreemption();
  Cpu::EnablePreemption();
  ```

* [ ] **La préemption doit être CPU-local.**

* [ ] **Empêcher un thread de migrer pendant certaines sections critiques.**

* [ ] **Créer :**

  ```cpp
  Cpu::PreemptionEnabled()
  ```

* [ ] **Définir précisément les interactions :**

  ```text
  Interrupts
  Spinlocks
  Preemption
  Scheduler
  ```

  afin d'éviter les deadlocks.

---

##### 5 bis.11 — Extension de `HAL::Thread`

L'interface `HAL::Thread` existe déjà et représente actuellement le contexte matériel nécessaire à la commutation de contexte.

* [ ] **Séparer `ThreadContext` et `Thread`.**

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

* [ ] **Conserver le contexte architecture-specific dans :**

  ```text
  arch/<arch>/thread_context.hpp
  ```

* [ ] **Ne pas exposer les registres matériels à l'ordonnanceur.**

---

##### 5 bis.12 — États d'un thread

* [ ] **Créer une machine d'état générique.**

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

* [ ] **Définir les transitions autorisées.**

  Exemple :

  ```text
  Created → Ready
  Ready → Running
  Running → Ready
  Running → Blocked
  Blocked → Ready
  Running → Terminated
  ```

* [ ] **Interdire les transitions invalides par des assertions/debug checks.**

---

##### 5 bis.13 — Thread Idle par CPU

* [ ] **Créer un thread `idle` pour chaque CPU.**

  Il ne doit jamais y avoir de CPU sans tâche exécutable.

* [ ] **Créer :**

  ```text
  idle_cpu0
  idle_cpu1
  idle_cpu2
  ...
  ```

* [ ] **L'Idle Thread doit utiliser l'instruction d'attente adaptée à l'architecture.**

  Exemples :

  ```text
  x86_64 → HLT / PAUSE selon le contexte
  AArch64 → WFI
  RISC-V → mécanisme d'attente approprié
  ```

* [ ] **L'Idle Thread ne doit pas être considéré comme une tâche utilisateur normale.**

---

##### 5 bis.14 — Scheduler local

Avant de créer un scheduler global, implémenter un scheduler local par CPU.

* [ ] **Créer :**

  ```text
  Scheduler
  ```

* [ ] **Chaque CPU possède son propre scheduler.**

  ```text
  CPU0 → Scheduler0
  CPU1 → Scheduler1
  CPU2 → Scheduler2
  CPU3 → Scheduler3
  ```

* [ ] **Créer une runqueue locale.**

  Elle contient les threads prêts à s'exécuter sur le CPU.

* [ ] **Première implémentation : round-robin.**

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

* [ ] **La runqueue doit être protégée par un mécanisme adapté au SMP.**

  Si elle est strictement CPU-local, son accès peut être beaucoup moins coûteux qu'une queue globale.

---

##### 5 bis.15 — Timer par CPU

* [ ] **Transformer le timer en véritable timer local SMP.**

  Le timer global ne doit pas être utilisé comme unique source de préemption.

* [ ] **x86_64 :** utiliser le mécanisme de timer local APIC ou une source équivalente.

* [x] **AArch64 :** le Generic Timer est **déjà** par cœur. `CNTV_CVAL_EL0` et
  `CNTV_CTL_EL0` sont des registres bancarisés : chaque cœur programme le sien,
  et `kernel/src/arch/aarch64/timer.cpp` les emploie depuis le portage initial.
  Il ne reste qu'à donner à chaque cœur son propre gestionnaire de tick.

* [x] **RISC-V64 :** `sbi_set_timer` agit **déjà** sur le hart appelant, et le
  CSR `time` lui est propre. Même remarque que ci-dessus.

> Seul le PIT du x86_64 est réellement global, et c'est donc la seule
> architecture pour laquelle ce point représente un vrai portage — vers le timer
> de l'APIC local. Traiter les trois comme équivalentes surestimerait le travail
> des deux tiers.

* [ ] **Créer :**

  ```cpp
  CpuTimer::SetDeadline(...)
  CpuTimer::Cancel()
  ```

* [ ] **Un timer peut déclencher :**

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

##### 5 bis.16 — Demande de rescheduling

* [ ] **Ajouter un indicateur CPU-local :**

  ```cpp
  need_reschedule
  ```

* [ ] **Le timer positionne cet indicateur.**

* [ ] **Le scheduler effectue la commutation à un point sûr.**

* [ ] **Ajouter un IPI `Reschedule`.**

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

##### 5 bis.17 — Affinité CPU

* [ ] **Ajouter une affinité CPU aux threads.**

  Exemple :

  ```cpp
  CpuMask affinity;
  ```

* [ ] **Supporter :**

  ```text
  CPU unique
  ensemble de CPUs
  tous les CPUs
  ```

* [ ] **Le scheduler ne doit exécuter un thread que sur un CPU autorisé.**

* [ ] **Préparer les futures API :**

  ```cpp
  SetAffinity(thread, mask);
  GetAffinity(thread);
  ```

---

##### 5 bis.18 — Migration des threads

* [ ] **Permettre à un thread Ready de migrer entre CPUs.**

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

* [ ] **Interdire la migration d'un thread actuellement Running sans mécanisme explicite de préemption/commutation.**

* [ ] **Protéger les opérations de migration par des locks compatibles SMP.**

* [ ] **Prévoir les règles d'ordre des locks.**

  Les migrations sont une source importante de deadlocks ; définir une convention globale avant d'ajouter un load balancing complexe.

---

##### 5 bis.19 — Load balancing

Une fois le scheduler local fonctionnel :

* [ ] **Mesurer la charge de chaque CPU.**

* [ ] **Ajouter un compteur de threads Ready par CPU.**

* [ ] **Créer un mécanisme de migration périodique.**

* [ ] **Implémenter un load balancing simple.**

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

* [ ] **Ne pas implémenter immédiatement un algorithme complexe.**

  Commencer avec un équilibrage périodique simple puis optimiser après mesure.

---

##### 5 bis.20 — TLB Shootdown SMP

Le mécanisme de TLB du VMM possède déjà un point d'extension prévu pour le shootdown inter-cœurs.

* [ ] **Connecter `TlbManager::Shootdown()` au système IPI.**

* [ ] Lorsqu'un CPU modifie une table de pages :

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

* [ ] **Créer un mécanisme d'ACK.**

* [ ] **Éviter les invalidations inutiles.**

* [ ] **Supporter :**

  ```text
  invalidation d'une adresse
  invalidation d'une plage
  invalidation d'un contexte
  ```

* [ ] **Définir précisément les barrières mémoire nécessaires avant/après la publication des nouvelles tables.**

---

##### 5 bis.21 — Primitive générique `Cpu::Relax()`

Le système possède déjà un mécanisme utilisé par les spinlocks via `HAL::CPU::Relax()`.

* [x] **Les trois backends existent déjà** et sont employés par les verrous
  depuis le jalon 1 :

  ```text
  x86_64  → PAUSE
  AArch64 → YIELD
  RISC-V  → hint Zihintpause, encodé de façon à rester un `fence` inoffensif
            sur les cœurs qui ne l'implémentent pas
  ```

* [ ] Il ne reste qu'à documenter `HAL::CPU::Relax()` comme primitive publique,
  et à l'employer dans les nouvelles boucles d'attente SMP.

* [ ] **Cette primitive doit être utilisable par :**

  ```text
  spinlocks
  attente SMP
  scheduler
  idle
  synchronisation bootstrap
  ```

---

##### 5 bis.22 — Synchronisation SMP avancée

* [ ] Vérifier que `Atomic<T>` fonctionne réellement sur plusieurs cœurs.

* [ ] Ajouter des tests de concurrence.

* [ ] Tester :

  ```text
  atomic increment
  compare_exchange
  memory ordering
  acquire/release
  fences
  ```

* [ ] **Créer des tests SMP qui exécutent réellement plusieurs CPU.**

  Exemple :

  ```text
  CPU0 ─┐
  CPU1 ─┤
  CPU2 ─┼── increment atomique
  CPU3 ─┘
  ```

  puis vérifier la valeur finale.

* [ ] Tester les spinlocks sous forte contention.

* [ ] Tester les cas :

  ```text
  lock + interrupt
  lock + preemption
  lock + scheduler
  lock + IPI
  ```

---

##### 5 bis.23 — STUB

Le STUB doit être construit au-dessus de l'infrastructure SMP et ne doit pas contenir de logique spécifique à une architecture.

* [ ] **Définir précisément le rôle du STUB.**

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

* [ ] **Créer une interface :**

  ```cpp
  Stub::Start()
  Stub::SecondaryEntry()
  ```

* [ ] **Séparer le trampoline assembleur du STUB C++.**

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

* [ ] **Le trampoline ne doit faire que le minimum nécessaire.**

* [ ] **Tout ce qui peut être fait en C++ doit sortir du trampoline assembleur.**

---

##### 5 bis.24 — Architecture du contexte d'exécution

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

* [ ] **Un `ThreadContext` représente uniquement le contexte sauvegardable.**

* [ ] **Un `InterruptContext` représente l'état sauvegardé lors d'une interruption.**

* [ ] **Ne pas mélanger les deux.**

* [ ] Documenter quels registres sont :

  * caller-saved ;
  * callee-saved ;
  * sauvegardés par l'exception ;
  * sauvegardés par le scheduler ;
  * sauvegardés par le trampoline.

---

##### 5 bis.25 — Première commutation de thread

* [ ] Créer deux threads kernel statiques.

* [ ] Les placer dans la runqueue.

* [ ] Démarrer le scheduler.

* [ ] Vérifier :

  ```text
  Thread A
      ↓
  Thread B
      ↓
  Thread A
      ↓
  Thread B
  ```

* [ ] Ajouter un compteur par thread :

  ```cpp
  volatile / atomic execution_counter
  ```

* [ ] Vérifier que chaque thread progresse.

---

##### 5 bis.26 — Première exécution multi-cœur

Une fois les CPU secondaires opérationnels :

* [ ] Créer au moins un thread par CPU.

* [ ] Vérifier que :

  ```text
  CPU0 → Thread0
  CPU1 → Thread1
  CPU2 → Thread2
  CPU3 → Thread3
  ```

* [ ] Afficher périodiquement :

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

* [ ] Vérifier que le système reste stable sous interruptions simultanées.

---

##### 5 bis.27 — Tests SMP obligatoires

Ajouter des tests dans la phase :

```cpp
kernel::test::Phase::Smp
```

Le framework possède déjà une phase `Smp`, ce qui permet de conserver la même stratégie de tests embarqués que pour `Core`, `Pma`, `Vmm` et `Heap`.

Tests minimum :

* [ ] Détection du nombre de CPU.
* [ ] BSP correctement identifié.
* [ ] Tous les CPU secondaires démarrent.
* [ ] Chaque CPU possède un `CpuLocal` différent.
* [ ] `Cpu::Current()` retourne le bon CPU.
* [ ] Chaque CPU possède une pile distincte.
* [ ] Chaque CPU possède un Idle Thread.
* [ ] IPI CPU → CPU.
* [ ] IPI broadcast.
* [ ] IPI reschedule.
* [ ] Atomic increment concurrent.
* [ ] Spinlock concurrent.
* [ ] Création simultanée de threads.
* [ ] Exécution simultanée de threads.
* [ ] Commutation de contexte.
* [ ] Migration de thread.
* [ ] TLB shootdown.
* [ ] Arrêt propre d'un CPU secondaire.

---

##### 5 bis.28 — Critère de validation du Jalon 5 bis

Le jalon est considéré comme terminé lorsque le kernel peut démarrer sous QEMU sur les trois architectures et afficher quelque chose de similaire à :

```text
[SMP] detected CPUs: 4
[SMP] boot CPU: 0

[SMP] starting CPU 1 ... OK
[SMP] starting CPU 2 ... OK
[SMP] starting CPU 3 ... OK

[SMP] online CPUs: 4/4

[SMP] CPU 0 online
[SMP] CPU 1 online
[SMP] CPU 2 online
[SMP] CPU 3 online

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

##### 5 bis.29 — Ordre strict d'implémentation

Pour éviter de créer des dépendances circulaires, respecter cet ordre :

```text
1. CpuId
       ↓
2. CpuTopology
       ↓
3. SmpBackend
       ↓
4. démarrage CPU secondaires
       ↓
5. CpuLocal / PerCpu
       ↓
6. IPI
       ↓
7. TLB shootdown        ← voir la note ci-dessous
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

Ne pas implémenter le TLB shootdown avant que les IPI soient fiables — mais ne
pas le repousser au-delà non plus.

> **Correction d'ordre.** Le *shootdown* figurait initialement en dix-huitième
> position, après la migration et l'équilibrage de charge. Ce n'est pas une
> optimisation de fin de parcours mais une **condition de correction**, effective
> à la seconde où le deuxième cœur démarre : dès lors que deux cœurs partagent
> l'espace d'adressage du noyau, toute modification de table non propagée laisse
> l'un d'eux traduire par une entrée périmée. Il vient donc immédiatement après
> les IPI, dont il est le premier client.

---

##### 5 bis.30 — Architecture cible finale

L'infrastructure doit progressivement converger vers :

```text
                         Kernel
                           │
             ┌─────────────┴─────────────┐
             │                           │
          Scheduler                    VMM
             │                           │
      ┌──────┼──────┐             TLB Manager
      │      │      │                   │
    CPU0   CPU1   CPU2 ...              │
      │      │      │                   │
  CpuLocal CpuLocal CpuLocal            │
      │      │      │                   │
      └──────┼──────┴───────────────────┘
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
        SMP abstraction        Scheduler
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

### Dépendances avec les autres jalons

Le développement SMP doit également servir de fondation aux futures étapes du projet :

```text
Jalon 5 bis — SMP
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


#### Jalon 6 — Mémoire virtuelle avancée

- [ ] Allocation paresseuse : une zone déclarée sans pages mappées, peuplées à
  la première faute. Le gestionnaire de fautes du jalon 3 nomme déjà la zone
  concernée ; il ne lui manque que le droit de la peupler au lieu de paniquer.
- [ ] Copy-on-Write, au-dessus du compteur de références du jalon 2.
- [ ] Honorer les formes de `MemoryBacking` restantes. **L'abstraction existe
  déjà** (`memory/vmm/vma.hpp`) et déclare `Shared`, `CopyOnWrite` et `File` ;
  seules `Anonymous` et `Physical` sont aujourd'hui peuplées.
- [ ] `SwapBackend`, puis `mmap` / `munmap`.

### Reste à faire

- [ ] Passage en Ring 3 / EL0, appels système et espaces d'adressage utilisateur.
- [ ] Processus, au-dessus des fils du jalon 5 bis.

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
