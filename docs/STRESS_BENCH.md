# Banc d'essai et tests de charge

Le banc d'essai AuraOS exerce les sous-systèmes qui peuvent faire échouer un
noyau sous pression : allocateur physique, tas, espaces d'adressage, mémoire
partagée et ordonnanceur. Il ne se contente pas de vérifier un résultat : il
vérifie que la charge rend **exactement** les ressources qu'elle a prises.

## Où il vit

- `kernel/src/test/test_stress.cpp` : les cinq campagnes ;
- phase `Stress` du framework, exécutée après les autotests userland et avant
  le bilan final ;
- `kernel/src/main.cpp` : appel de `RunPhase(Phase::Stress)`.

Le banc tourne donc avec `make test`, `make test-all` et `make run`.

## Ce que chaque campagne stresse

| Campagne | Charge | Invariant vérifié |
|---|---|---|
| `pma-churn` | 128 blocs d'ordres 0 à 4, libérés dans un ordre différent | le nombre de trames libres revient à la ligne de base |
| `heap-churn` | 192 blocs de 8 à 1008 octets, motifs vérifiés, libération aléatoire | le tas compacté rend ses slabs au gestionnaire physique |
| `vmm-churn` | 16 espaces d'adressage, 8 pages peuplées chacun, écritures et lectures | aucune trame ni table de pages ne fuit |
| `shared-churn` | 8 cycles de projection/déprojection d'un objet de 8 pages | le compteur de références revient à 1 après chaque démontage |
| `sched-churn` | 4 vagues de 8 fils, 40 tours avec `Yield` par fil | tous les fils sont récupérés, le nombre de fils revient à la base |

Les volumes sont volontairement modestes : le banc doit rester sous quelques
millisecondes à quelques dizaines de millisecondes sous QEMU, sur les trois
architectures.

## Lire les résultats

```sh
make bench ARCH=x86_64     # test complet + lignes [BENCH]
make bench-all             # les trois architectures
```

Le journal brut reste disponible :

```sh
grep BENCH build/log/x86_64-serial.log
```

Exemple de sortie sur la configuration de test (4 vCPU, 128 Mio, QEMU,
une exécution) :

| Campagne | x86_64 | AArch64 | RISC-V 64 |
|---|---:|---:|---:|
| `pma-churn` | ~1,02 M ops/s | ~0,98 M ops/s | ~0,99 M ops/s |
| `heap-churn` | ~0,53 M ops/s | ~0,47 M ops/s | ~0,47 M ops/s |
| `vmm-churn` | ~11,4 M ops/s | ~2,9 M ops/s | ~5,7 M ops/s |
| `shared-churn` | ~183 k ops/s | ~37 k ops/s | ~67 k ops/s |
| `sched-churn` | ~0,47 M ops/s | ~0,33 M ops/s | ~0,42 M ops/s |

Ces chiffres ne sont pas des absolus : ils dépendent de l'hébergement, de la
version de QEMU et de la charge de la machine hôte. Ils servent à comparer deux
exécutions de la même machine, ou à repérer une régression après une
modification.

`vmm-churn` compte des écritures d'octets espacées, pas des mappages : son
« ops/s » mesure donc surtout la boucle de vérification mémoire et le coût des
tables de pages, pas le débit brut de la MMU.

## Ce que la première campagne a révélé

La première exécution a échoué sur trois compteurs. Ce n'étaient pas des fuites
du noyau, mais des hypothèses de banc trop naïves :

1. **Tas** : des slabs vides existaient avant la campagne. Sans `Heap().Trim()`
   avant la ligne de base, le tas semblait rendre des pages qu'il avait déjà.
2. **Mémoire partagée** : `SharedMemory::Create` alloue son tableau de trames
   sur le tas ; sans compactage après `Reset`, des pages restaient dans des
   slabs vides.
3. **Ordonnanceur** : des fils terminés des phases précédentes n'avaient pas
   encore été récupérés. La ligne de base incluait donc des zombies ; un
   `Reap()` préalable les retire de la mesure.

Le banc a ainsi rempli son rôle : il a rendu visibles des états résiduels que
les tests fonctionnels ne comptaient pas. Après correction, les cinq campagnes
sont vertes sur les trois architectures.

## Optimisation guidée par le banc

`shared-churn` a mis en évidence un coût inutile : le peuplement d'une zone
partagée appelait `Tlb::Shootdown` **page par page**, donc une interruption
inter-processeur par page sur SMP. `PopulateShared` et `PopulateFile` mappent
maintenant toute la zone sans invalidation intermédiaire, puis émettent un seul
`Tlb::Shootdown(area.range)`.

Effet mesuré sur la même configuration :

| Architecture | Avant | Après |
|---|---:|---:|
| x86_64 | ~90 k ops/s | ~183 k ops/s |
| AArch64 | ~21,5 k ops/s | ~37 k ops/s |
| RISC-V 64 | ~23 k ops/s | ~67 k ops/s |

C'est exactement le type de gain qu'un test de charge doit révéler : invisible
fonctionnellement, mais coûteux sur les architectures où l'invalidation passe
par une IPI.

## Limites actuelles

- Le banc est **mono-thread pour la mémoire** : il exerce la concurrence via
  l'ordonnanceur et les IPI, pas via plusieurs allocateurs simultanés.
- Il ne stresse pas encore le DMA, l'IOMMU, les pilotes de bloc ni les
  interruptions à haute fréquence.
- Il mesure un débit, pas des latences (p95/p99) ni des pires cas.
- Les volumes sont fixes ; une campagne longue ou configurable viendra si un
  besoin réel apparaît.

## Prochaines campagnes utiles

1. **DMA/IOMMU** : mappings et unmappings répétés, tampons de tailles variées,
   vérification des domaines et des adresses de périphérique.
2. **Contention SMP** : N fils sur N cœurs incrémentant un compteur atomique et
   prenant un spinlock, avec mesure du temps d'attente.
3. **Pilotes** : cycles `Bind`/`Unbind` sur un gestionnaire isolé, avec fuite de
   nœuds `/dev` et de trames DMA.
4. **Latences** : mesurer le temps de résolution d'une faute de page, d'une
   commutation et d'un `Yield` sous charge, pas seulement le débit.
