# AuraOS — architecture, patterns et extensibilité

Ce document compare les choix de BoltOS et de hhuOS, puis explique comment
AuraOS les dépasse sans sacrifier le chemin chaud. Il sert de guide avant
d'ajouter une architecture, un support mémoire, une classe de tâche ou un
pilote.

## 1. Lecture comparée

### BoltOS — le matériel d'abord

BoltOS est un noyau C monolithique, pensé pour x86_64 et pour aller vite :

- **Mémoire physique** : un bitmap global, plafonné à 4 Gio, avec une recherche
  linéaire de trames contiguës (`pmm_alloc_contig`). Aucune notion de zone, de
  nœud NUMA, de support mémoire ou de métadonnées par trame.
- **Mémoire virtuelle** : un PML4 par processus, un noyau mappé à identité, et
  des appels `vmm_map` / `vmm_unmap` qui exposent directement les bits de page.
- **Tas** : un unique bloc contigu réservé au démarrage, puis un allocateur à
  listes libres avec en-têtes. Le tas n'a pas de cache par cœur ni de classe de
  taille.
- **DMA** : `pmm_alloc_contig` plus une conversion directe ; pas d'IOMMU, pas de
  distinction entre adresse physique et adresse de périphérique.
- **Processus et fils** : `proc_t` porte CR3, descripteurs de fichiers, `brk` et
  `mmap_cur` ; `kthread_t` porte la pile, le contexte et le `proc`. L'ordonnanceur
  est un tourniquet sur 16 emplacements, sans politique interchangeable.
- **Pilotes** : une structure C `driver` avec bus, table d'identifiants et
  fonction `probe`, enregistrée dans une section `.drivers`. Le modèle est
  simple et efficace, mais il n'y a ni cycle de vie, ni classe de périphérique,
  ni bus abstrait, ni détachement.
- **Asynchrone** : l'audio et l'USB ont des chemins asynchrones, mais il n'y a
  pas de modèle général de tâches différées ou de promesses.

Ce qui mérite d'être repris : la simplicité du chemin d'allocation, les tables
d'identifiants de pilotes, et la séparation nette entre `proc` et `kthread`.

### hhuOS — l'objet avant tout

hhuOS est un noyau C++20 didactique, x86 32 bits, qui pousse loin l'orienté
objet :

- **Mémoire** : une hiérarchie de gestionnaires (`Util::MemoryManager`,
  `BlockMemoryManager`, `BitmapMemoryManager`, `TableMemoryManager`,
  `PageFrameAllocator`, `SlabAllocator`, `PagingAreaManager`). Remplacer un
  gestionnaire est une question de polymorphisme.
- **Espace d'adressage** : `VirtualAddressSpace` possède ses tables, son
  gestionnaire de tas et son verrou.
- **Mémoire partagée** : `SharedMemory` ne porte qu'une adresse et un nombre de
  pages ; c'est un descripteur, pas un propriétaire de trames.
- **Processus et fils** : `Process` possède l'espace d'adressage, les
  descripteurs, les tubes, la mémoire partagée et ses fils. `Thread` est une
  classe à héritage, avec un `Runnable` associé. Le `Scheduler` est un objet
  unique avec file prête, liste d'endormissement et carte de `join`.
- **Pilotes** : de vraies interfaces abstraites (`StorageDevice`,
  `NetworkDevice`, `PcmDevice`, `TimeProvider`, `DateProvider`) et des pilotes
  qui en héritent. C'est le point le plus proche de ce que AuraOS veut faire.
- **Nettoyage** : des `Runnable` dédiés (`AddressSpaceCleaner`,
  `SchedulerCleaner`) repoussent la libération hors du chemin de commutation.

Ce qui mérite d'être repris : les interfaces de classe de périphérique, la
possession explicite de l'espace d'adressage par le processus, et la séparation
entre ressource d'exécution et travail à exécuter.

Ce qu'il faut éviter : une table virtuelle sur chaque allocation, un modèle
32 bits incapable de décrire les zones DMA hautes ou le NUMA, et des interfaces
qui mélangent « ce qu'est le matériel » avec « comment on l'alloue ».

### AuraOS — hybride assumé

AuraOS est 64 bits et déjà multi-architecture (x86_64, AArch64, RISC-V). Son
principe est de **choisir le mécanisme selon que le choix est connu à la
compilation ou à l'exécution** :

| Décision connue à la compilation | Mécanisme | Pourquoi |
|---|---|---|
| Backend de pagination | `HardwarePaging` (Concept) | Une seule architecture par binaire ; le chemin de faute est chaud. |
| Allocateur physique | `PhysicalAllocator` (Concept) | Buddy, bitmap et liste libre partagent le même contrat sans indirection. |
| Politique d'ordonnancement | `SchedulerPolicy` (Concept) | `OnTick` est appelé à chaque tick, sur chaque cœur. |
| Source de pages du tas | `PageSource` (Concept) | Une allocation de slab ne doit pas payer une table virtuelle. |
| Périphérique d'échange | `SwapBackend` (Concept) | Le backend par défaut `NoSwap` ne coûte pas un octet. |

| Décision connue à l'exécution | Mécanisme | Pourquoi |
|---|---|---|
| Pilote à lier | `Driver` abstrait + `InstanceDriver<T>` | L'ensemble des pilotes se constitue au boot et peut grandir. |
| Bus à parcourir | `Bus` abstrait | Device Tree, PCI et bus virtuel arrivent dans un ordre arbitraire. |
| Support de page d'une VMA | `PageProvider` abstrait | Un fichier, un framebuffer ou un périphérique peuvent fournir des trames. |
| Support mémoire | `MemoryMedium` abstrait | RAM, ROM, flash, NVRAM et MMIO n'ont pas les mêmes droits. |
| Tâche à exécuter | `Task` abstrait | Le travail et la ressource d'exécution ont des durées de vie différentes. |
| Fonction d'un périphérique | `DeviceClass` | Un disque reste un disque quel que soit son pilote. |

C'est le pattern **Strategy** appliqué deux fois : une stratégie sans coût
lorsque le choix est statique, une stratégie polymorphe lorsque le choix est
dynamique. Le reste en découle.

## 2. Patterns utilisés

### Strategy — allocateurs, pagination, ordonnancement

`PhysicalMemoryManager` compose des `BuddyAllocator` par couple
`(nœud NUMA, zone)`. Le contrat `PhysicalAllocator` permet de remplacer le
buddy par un bitmap ou une liste libre sans toucher aux appelants. Le même
raisonnement vaut pour `HardwarePaging`, `SchedulerPolicy`, `SwapBackend` et
`PageSource`.

**Règle** : ne jamais introduire une table virtuelle sur un chemin chaud quand
le choix est connu au démarrage.

### Bridge — `AddressSpace` et le backend de pagination

`AddressSpace<Paging, VmaTable, Swap>` sépare ce qui est **générique** (zones,
fautes, Copy-on-Write, éviction) de ce qui est **propre à l'architecture**
(CR3, TTBR0_EL1, satp, formats d'entrées). Le backend est un paramètre de type ;
la classe d'espace d'adressage ne connaît aucun registre matériel.

### Abstract class + Factory + Registry — pilotes

Un pilote n'écrit ni `Bind` ni `Unbind`. Il écrit une `DriverInstance` :

```cpp
class MonMateriel final : public DriverInstance {
public:
    static constexpr const char*       NAME         = "mon-pilote";
    static constexpr const char* const COMPATIBLE[] = {"fabricant,modele"};
    static constexpr DeviceClass       CLASS        = DeviceClass::Block;

    static DeviceResult<lib::Box<MonMateriel>> Create(Device& device);
    ~MonMateriel() override;
};
using MonPilote = InstanceDriver<MonMateriel>;
```

`InstanceDriver<T>` fournit `Name`, `Match`, `Bind`, `Unbind` et `Class`.
`DriverManager` est le registre : il apparie dans les deux ordres d'arrivée,
rejoue les liaisons différées (`ProbeDeferred`) et retire les enfants avant le
parent. C'est un **Mediator** entre bus, pilotes et devfs.

### Template Method — `BlockDevice` et `CharDevice`

`BlockDevice::ReadBlocks` vérifie l'alignement, les bornes et le droit d'écrire,
puis appelle `DoRead`. Un pilote ne peut pas oublier ces contrôles : il ne
fournit que le transfert validé. C'est le Template Method appliqué à une
interface de périphérique.

### Composite — arbre des périphériques et carte mémoire

Le `DriverManager` tient un arbre : un pont PCI est le parent de ses fonctions,
un contrôleur est le parent de ses disques. `RemoveDevice` retire les
descendants d'abord. Le même esprit se retrouve dans les zones physiques
(`DMA`, `DMA32`, `Normal`) et les nœuds NUMA.

### Null Object — `NoSwap`, fil de repos, `Generic`

`NoSwap` rend `NotSupported` au lieu de faire croire à un échange ; le fil de
repos est toujours élu quand rien d'autre n'est prêt ; `DeviceClass::Generic`
est la classe par défaut. Un cas absent n'oblige jamais l'appelant à tester un
pointeur nul.

### Adapter — `PageProvider`, `DirectMappedMedium`, `InstanceDriver`

`PageProvider` adapte un fichier (ou un framebuffer) au contrat attendu par le
VMM. `DirectMappedMedium` adapte une plage physique déjà projetée au contrat
`MemoryMedium`. `InstanceDriver` adapte une instance RAII au contrat `Driver`.

### Observer et travail différé

Les hooks de minuterie, les IPI et les boîtes aux lettres de processus sont des
observateurs. Le modèle de périphériques ajoute `ProbeDeferred` : un pilote
observe l'absence d'une dépendance et le gestionnaire le renotifie plus tard.

### Facade

`KernelSpace()`, `Devices()`, `Dma()`, `Processes()` et `MemoryMedia()` sont des
façades : un point d'entrée unique, une instance `constinit` sans constructeur
statique, et des dépendances cachées derrière une API stable.

## 3. Les ajouts structurants

### 3.1. Supports mémoire — `memory/core/memory_medium.hpp`

Un `MemoryMedium` décrit **où** est un support, **ce qu'il est** et **ce qu'il
permet** :

- `Dram`, `Sram`, `Rom`, `NorFlash`, `NandFlash`, `Nvram`, `Persistent`, `Mmio`,
  `Framebuffer`, `Firmware` ;
- lecture, écriture, effacement, synchronisation ;
- droits (`ReadOnly`, `ReadWrite`, `None`), volatilité, persistance,
  exécutabilité, capacité DMA, cohérence de cache, partage ;
- granularité d'écriture et taille de bloc d'effacement.

Le registre `MemoryMediumRegistry` est une table à capacité fixe, utilisable
avant le tas. `InitialiseFrom(BootInfo)` construit un support par région :

| Région du firmware | Classe | Droits |
|---|---|---|
| `Usable` | DRAM | lecture-écriture, allouable, partageable |
| `AcpiReclaimable`, `AcpiNvs` | Firmware | lecture seule |
| `KernelImage` | DRAM | lecture seule |
| `Reserved`, `Defective` | Autre | aucun accès générique |

`DirectMappedMedium` fournit `Read` / `Write` par la projection directe. Une
flash qui exige une commande d'effacement ne doit pas hériter de cette classe :
elle doit fournir son propre `Erase` et refuser `Write` tant que le bloc n'est
pas effacé.

Le framebuffer matériel est enregistré comme support `fb0` de nature
`Framebuffer` : `AttributesForMedium` sait alors qu'il se projette en
write-combining, et non en mémoire de périphérique ordinaire.

```cpp
auto& media = aura::kernel::memory::MemoryMedia();
media.InitialiseFrom(HAL::GetBootInfo());

auto rom = media.FindByKind(aura::kernel::memory::MemoryMediumKind::Firmware);
if (rom.IsSome()) {
    std::uint8_t header[16];
    (void)rom.Unwrap()->Read(0, aura::kernel::lib::Span<std::uint8_t>{header});
}
```

Un support fixe se projette par `AddressSpace::MapMediumAt` ou `MapMedium`, qui
déduisent les droits et le type de mémoire des propriétés du support :

```cpp
auto plage = espace.MapMedium(*rom.Unwrap(), Page::SIZE,
                              Privilege::Kernel, "firmware");
```

### 3.1 bis. Arènes — `memory/pma/arena.hpp`

`MemoryArena` est la façade polymorphe qui manquait pour les sources de trames
choisies à l'exécution. `PhysicalMemoryArena` l'adapte au gestionnaire physique ;
une SRAM embarquée, une NVDIMM ou un pool de pilote peuvent fournir la même
interface sans toucher aux objets qui les consomment.

```cpp
PhysicalMemoryArena arena{frames};
auto memoire = SharedMemory::Create(arena, 4);
```

L'arène ne remplace pas le Concept `PhysicalAllocator` sur le chemin chaud :
elle sert aux objets qui possèdent des trames de longue durée.

### 3.2. Mémoire partagée — `memory/vmm/shared_memory.hpp`

`SharedMemory` possède un tableau de trames et une référence sur chacune. Une
zone `BackingKind::Shared` projette ces trames dans un ou plusieurs espaces :

```cpp
PhysicalMemoryArena arena{frames};
auto memoire = SharedMemory::Create(arena, 4);
auto plage = espaceA.MapShared(*memoire.Value(), 4 * Page::SIZE,
                               Attributes::KernelData, VmaFlag::Populated);
espaceB.MapSharedAt(*memoire.Value(), plage.Value(), Attributes::KernelData);
```

Le compteur de références de `PageMetadata` fait le reste : chaque projection
prend une référence, chaque démontage en rend une, et l'objet rend la dernière.
Une écriture d'un espace est immédiatement visible dans l'autre.

Deux refus sont volontaires :

- `ShareAsCopyOnWrite` refuse une zone `Shared` : convertir un support partagé
  en Copy-on-Write demanderait de recopier son contenu page par page ;
- `Evict` refuse une zone `Shared` : évincer une page modifiée la ferait revenir
  avec l'ancien contenu de l'objet.

`SharedMemoryRegistry` fournit la table de noms stable qui manquait — le
`shm_open` du noyau. Elle est à capacité fixe, ne possède pas les objets et ne
les détruit jamais :

```cpp
auto memoire = SharedMemory::Create(arena, 4);
SharedMemoryNames().Register("surface", *memoire.Value());
// ... un autre service ...
auto objet = SharedMemoryNames().Find("surface");
```

Le nom est retiré par `Remove`, mais l'objet vit jusqu'à ce que son dernier
`Box` et toutes ses projections aient disparu.

Un `Process` peut ensuite référencer un objet sous un nom, comme un
descripteur : `AttachShared`, `FindShared`, `DetachShared`, `SharedAt`. Le
processus ne possède toujours pas l'objet ; il garde seulement le droit de le
retrouver. C'est la première moitié d'un `mmap` partagé ; la projection dans
l'espace du processus viendra avec les espaces utilisateur.

### 3.3. Tâches — `sched/task.hpp`

`Task` est le **travail** ; `Thread` est la **ressource d'exécution**. Une tâche
déclare son nom, sa classe (`Kernel`, `User`, `Service`, `Driver`, `Worker`,
`Idle`) et son corps `Run()`. `Spawn(Task&)` crée un fil qui exécute ce corps,
puis se termine.

```cpp
class Travail final : public Task {
public:
    const char* Name() const override { return "travail"; }
    TaskClass Class() const override { return TaskClass::Worker; }
    void Run() override { /* ... */ }
};

Travail travail;
auto fil = aura::kernel::sched::Spawn(travail);
```

La tâche doit survivre au fil : le noyau ne la possède pas. C'est la même règle
que pour un `Process::Entry`, mais rendue explicite par le type.

`WorkQueue` fournit la file de travaux différés qui manquait : une table
circulaire de 32 `Task*`, sans allocation, protégée par un verrou. `RunOne`
retire la tâche sous verrou puis l'exécute **après** l'avoir rendu, ce qui
autorise une tâche à soumettre à nouveau dans la même file.

`Worker` est le fil de lot qui la draine : il exécute les tâches présentes,
puis se termine. Il ne boucle pas à vide — un `Yield` sur une file vide le
ferait réélire sans rien faire. Un service qui veut un travailleur permanent
devra attendre une primitive de réveil ; `IsFinished` dit quand le lot a rendu
la main.

### 3.4. Classes de périphériques — `dev/class.hpp`

`DeviceClass` décrit la **fonction** d'un périphérique, pas son pilote :
`Block`, `Stream`, `Network`, `Display`, `Input`, `Audio`, `Clock`, `Bus`,
`Memory`, `InterruptController`, `Generic`, `Other`.

- Un bus qui connaît la classe (PCI) la renseigne dans `DeviceDescription`.
- Un pilote peut la déclarer dans son instance (`static constexpr CLASS`).
- `Device::Class()` renvoie la classe déclarée par le bus, sinon celle du pilote.
- `DriverManager::FindByClass`, `DeviceCount(DeviceClass)` et
  `BoundCount(DeviceClass)` permettent d'écrire des politiques par fonction.
- `Suspend`, `Resume` et `Shutdown` sont des hooks facultatifs, appelés par
  `SuspendAll`, `ResumeAll` et `ShutdownAll` hors du verrou du gestionnaire.
- `ClassDriver` fournit la base d'un pilote générique de classe.
- `MatchRank` garantit qu'un pilote générique, même enregistré en premier, ne
  capture pas un périphérique qu'un pilote spécifique sait reconnaître.
- `ShutdownAll` est appelé par les appels `Shutdown` et `Restart` avant que
  l'alimentation ne disparaisse.

```cpp
if (auto disque = aura::kernel::dev::Devices().FindByClass(DeviceClass::Block);
    disque.IsSome()) {
    auto* support = static_cast<BlockDevice*>(disque.Unwrap()->DriverData());
    // ...
}
```

### 3.5. Visibilité dans le userland

La classification n'est pas confinée au noyau : `DeviceRecord` transporte
`device_class` et `ProcessRecord` transporte `task_class`. Le shell peut donc
afficher `device.list()` sous la forme `nom [bus, classe, état]`, et
`task.list()` sous la forme `pid nom [état, classe]`.

`disk.list()` n'infère plus la nature d'un disque à partir de son nom : il
filtre sur `DeviceClass::Block`. Un périphérique de stockage ajouté demain
apparaît donc sans modifier le shell.

## 4. Ajouter une fonctionnalité

### Une nouvelle architecture

1. Fournir `kernel/src/arch/<nom>/arch.mk`, `memory.hpp` et `paging.hpp`.
2. Ajouter la branche dans `arch/current.hpp` et `arch/current_paging.hpp`.
3. Vérifier `HardwarePaging<...>` par le `static_assert` existant.
4. Rien à changer dans `PhysicalMemoryManager`, `AddressSpace`, le tas, le DMA
   ou les pilotes : ils ne connaissent que les contrats.

### Un nouveau support mémoire

1. Décider s'il est allouable (`MemoryMediumTraits::allocatable`) ou fixe.
2. Hériter de `MemoryMedium` si le support exige des commandes propres
   (flash, NVRAM avec protocole), sinon utiliser `DirectMappedMedium`.
3. Publier le support via `MemoryMedia().Register(medium)` après le boot.
4. Le support doit survivre au registre ; `Unregister` ne le détruit pas.

### Une nouvelle classe de tâche

1. Ajouter une valeur à `TaskClass` et son libellé dans `Describe`.
2. Décider si la politique d'ordonnancement doit la traiter différemment.
3. Si oui, écrire une nouvelle `SchedulerPolicy` satisfaisant le Concept, plutôt
   que d'ajouter un `if` dans `LocalScheduler`.

### Un nouveau pilote

1. Écrire une `DriverInstance` avec `NAME`, `COMPATIBLE` ou `PCI_IDS`, et
   éventuellement `CLASS`.
2. Implémenter `Create`, et publier les nœuds `/dev` par `fs::Publication`.
3. Laisser les destructeurs rendre tout ce que `Create` a pris.
4. Enregistrer le pilote dans `dev/init.cpp` (ou dans le bus qui le découvre).

### Un nouveau type de périphérique

1. Ajouter une valeur à `DeviceClass` si la fonction est réellement nouvelle.
2. Écrire l'interface abstraite (par exemple `NetworkDevice`) dans `dev/`.
3. Un pilote peut hériter à la fois de `DriverInstance` et de cette interface.
4. `DevFs` n'a pas à connaître la classe : il expose le nœud publié.

## 4 bis. Espaces de noms et chaînes

Depuis la centralisation des chaînes, tout le noyau vit sous
`aura::kernel` :

| Ancien nom | Nom canonique |
| --- | --- |
| `kernel::sched` | `aura::kernel::sched` |
| `kernel::lib` | `aura::kernel::lib` |
| `kernel::sys` | `aura::kernel::sys` |
| `kernel::test` | `aura::kernel::test` |

Il n'existe plus de namespace global `kernel` dans les sources. Les anciens
alias locaux `namespace kernel = ::kernel;` des applications pointent maintenant
vers `::aura::kernel`.

Les chaînes sont dans `kernel/include/lib/text.hpp`, partagées par le noyau et
le userland :

- `aura::kernel::lib::StringView` : vue non propriétaire, avec les deux jeux de
  méthodes historiques (`Data`/`GetData`, `Size`/`GetLength`, `Empty`/`IsEmpty`)
  et `Sub`/`StartsWith` ;
- `aura::kernel::lib::BasicString<N>` : tampon borné, troncature observable par
  `IsTruncated()`, méthodes d'écriture des deux anciennes API ;
- `FixedString<N>` et `BasicText<N>` sont des alias de `BasicString<N>` ;
- `Text` et `SmallText` désignent les capacités usuelles (4096 et 256).

`userland/include/core/text.hpp` a été supprimé : les includes historiques
`#include "core/text.hpp"` sont remplacés par `#include "lib/text.hpp"`. Aucun
code n'a besoin de deux implémentations de chaînes.

## 5. Limites assumées

- **Allocateur physique runtime** : `PhysicalMemoryManager` utilise encore le
  buddy par zone. `MemoryArena` fournit désormais la façade polymorphe pour les
  sources de trames de longue durée, mais ajouter une nouvelle banque allouable
  au gestionnaire physique demanderait d'étendre sa couverture de métadonnées
  et ses zones — un travail de carte mémoire, pas de simple adaptateur.
- **Flash réelle** : `DirectMappedMedium` ne simule pas l'effacement. Un pilote
  de flash doit fournir `Erase` et `Write` selon la séquence du contrôleur.
- **Mémoire partagée nommée** : le registre de noms et les références par
  processus existent côté noyau, mais il n'y a pas encore de `mmap` partagé ni
  d'appel système pour le userland.
- **Classes de tâches** : `TaskClass` classe et documente ; elle ne crée pas
  encore de classes d'ordonnancement distinctes. Une politique temps réel est
  un nouveau `SchedulerPolicy`.
- **Travailleur système** : `WorkQueue` et `Worker` existent et sont testés,
  mais `Worker` est un travailleur de lot. Un travailleur permanent exigerait
  une primitive de réveil sur file vide, que l'ordonnanceur n'a pas encore.
- **Classes de périphériques** : `DeviceClass` classe ; les pilotes génériques
  par classe (un pilote qui s'apparie sur `Block` plutôt que sur un identifiant)
  restent à écrire.
- **Cycle de vie des pilotes** : `ShutdownAll` est appelé avant extinction et
  redémarrage. Il ne garantit pas encore qu'aucun transfert DMA n'est en cours ;
  un pilote qui en a un doit le terminer dans son hook `Shutdown`.

## 6. Vérification

Après ces ajouts :

- `make ARCH=x86_64 test` : **420/420** tests ;
- `make ARCH=aarch64 test` : **394/394** tests ;
- `make ARCH=riscv64 test` : **394/394** tests.

Les nouveaux tests couvrent les supports mémoire, la mémoire partagée entre
deux espaces, les classes de périphériques, l'exécution d'une `Task` et le banc
d'essai (`docs/STRESS_BENCH.md`).
