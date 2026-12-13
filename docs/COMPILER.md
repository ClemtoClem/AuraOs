# Compilateur d'Aura Shell

Ce document décrit la chaîne de compilation du langage Aura Shell :

- l'analyse statique, avec les types, les templates et les diagnostics ;
- les pointeurs RAII ;
- les types numériques et les attributs ;
- l'IR et ses trois moteurs d'exécution ;
- les fichiers compilés `.auc`.

Le code est sous `userland/src/shell/lang/` et `userland/include/shell/lang/`.

Dans le shell, `help` documente cette syntaxe : guides `syntaxe`, `types`, `nombres`, `templates`, `pointeurs`, `attributs`, `diagnostics` et `compilation`, plus une fiche par mot-clé, type et concept (`help own`, `help @text`, `help(comparable)`). L'Éditeur la colore, la complète (`Ctrl+Espace`), en insère des modèles et vérifie un script avec `F6` (voir [`TERMINAL.md`](TERMINAL.md) et [`EDITOR.md`](EDITOR.md)).

```text
texte ─ lexer ─ parser ─ AST ─ Sema ──────────── diagnostics (erreurs bloquantes, avertissements)
                                 │
                                 └─ Compiler ─ Optimize ─ Verify ─ Unit (IR par instance)
                                                                     │
                       ┌───────────────────────┬─────────────────────┤
                    natif                   bytecode               arbre
          (code machine x86_64,       (IR interprété,        (interpréteur de
           aarch64, riscv64)           ExecuteOne)            référence)
```

| Fichier | Rôle |
| --- | --- |
| `sema.cpp` | analyse statique : types, templates, mémoire, boucles, variables |
| `compiler.cpp` | AST → IR, optimiseur, vérificateur, désassembleur |
| `engine.cpp` | unités retenues, machine à registres, `compile`, `disasm`, `engine` |
| `native.cpp` | traduction de l'IR en code machine (un gabarit par architecture) |
| `auc.cpp` | écriture et chargement des fichiers `.auc` |
| `number.cpp`, `numeric.cpp` | entiers 8 à 128 bits, flottants logiciels 8 à 128 bits |
| `interpreter_memory.cpp` | pointeurs RAII (`own`, `share`, `weak`, `ref`, `move`, `drop`) |
| `interpreter_types.cpp` | annotations, concepts, paramètres de template |

## 1. Analyse statique

Chaque commande et chaque script passe par `Sema` avant de s'exécuter. Ses diagnostics suivent le modèle de Zig : une erreur certaine bloque toute la commande, et rien ne s'exécute. Un avertissement n'empêche rien. Il s'affiche avant la sortie sous la forme `ligne N: avertissement: ...`.

### Typage graduel

Le type de chaque expression est déduit des littéraux, des annotations, des signatures et des retours. Une valeur venue d'un namespace natif ou d'une table reste de type inconnu. En mode interactif, l'inconnu est accepté et vérifié à l'exécution. `compile()` analyse en mode strict : un appel vers un nom inconnu, ou une classe parente inconnue, devient une erreur.

```text
let n: int = 3          // annotation
fn f(a: int) -> text { return str(a) }
let x = 5
x = "t"                 // avertissement : x change de type : int puis text
```

### Templates

Les templates sont inspirés de C++ : fonctions, classes et concepts.

```text
fn max<T: comparable>(a: T, b: T) -> T { if a > b { return a } return b }
class Boite<T> { let v: T = nil }
```

- Chaque appel crée une instance de l'analyse pour les types de ses arguments, comme une monomorphisation.
- `T` est déduit, et sa contrainte est vérifiée. Un échec donne `template : comparable attendu pour T, text obtenu`.
- Concepts disponibles : `comparable`, `numeric`, `equatable`, `container`, `printable`, plus le nom d'une classe, ce qui exige d'en dériver.

### Diagnostics

| Catégorie | Erreurs | Avertissements |
| --- | --- | --- |
| Variables | lecture avant initialisation, constante réaffectée | variable inutilisée, changement de type |
| Mémoire | double libération, usage après `drop` ou `move`, retour d'un emprunt local, `move` d'un emprunt, pointeur possédant rangé dans une liste ou une table | pointeur créé puis ignoré, emprunt qui s'échappe, accès `weak` sans `lock` |
| Boucles | `while true` sans sortie, condition dont aucune variable ne change dans la boucle | — |
| Types | opérandes incompatibles, conversion avec perte, index non entier, `*` sur un non-pointeur | — |
| Arithmétique | division ou modulo par zéro constant, constante qui déborde | — |
| Code | trop d'arguments, valeur non appelable (strict) | code inaccessible |

La lecture avant initialisation (`let x` puis `x + 1`) est une erreur. Le test `x == nil` reste permis.

## 2. Pointeurs RAII

| Syntaxe | Sens |
| --- | --- |
| `own v` | pointeur unique, détruit avec la variable qui le possède |
| `share v` | pointeur partagé, détruit avec son dernier propriétaire (`refs(p)`) |
| `weak p` | ne retient pas l'objet ; `lock(w)` rend un `share` ou nil, `alive(w)` |
| `ref p` | emprunt, vérifié à chaque usage |
| `move p` | transfert de propriété ; `p` devient inutilisable |
| `drop p` | libération immédiate ; tout usage ultérieur est une erreur |

La portée d'une fonction libère ses propriétaires dans l'ordre inverse de leur déclaration, en appelant le destructeur `drop()` des objets. `return p` d'un propriétaire local transfère la propriété à l'appelant, comme le retour d'un `unique_ptr` en C++. La copie d'un `own` est un emprunt.

L'analyse statique détecte les erreurs certaines. L'exécution vérifie le reste : une cellule libérée, un emprunt d'une cible morte, un double `drop`.

## 3. Nombres et attributs

| Types | Remarques |
| --- | --- |
| `int8` … `int128`, `uint8` … `uint128` | `int` vaut `int64` |
| `float8` (E5M2), `float16`, `float32`, `float64`, `float128` | flottants logiciels : riscv64 n'a pas de FPU, x86_64 compile sans SSE |

- Un débordement est une erreur.
- Un littéral s'adapte au type de l'autre opérande.
- Une affectation typée convertit implicitement, mais seulement sans perte.
- La conversion explicite est vérifiée : `int8(300)` donne `300 ne tient pas dans int8`.
- Un littéral décimal affecté à un `float128` garde son motif exact.

Les attributs s'écrivent `@nom` ou `@nom(arguments)` devant une déclaration. Le seul attribut existant aujourd'hui est `@text` sur un `enum` :

```text
@text enum Couleur { Rouge, Vert }
Couleur.Rouge              // affiche Rouge
Couleur.Vert == "Vert"     // vrai
Couleur.from("Rouge")      // la valeur, ou nil
```

Comparer une valeur d'un enum sans `@text` à un texte est une erreur de l'analyse.

## 4. IR et compilation

`Interpreter::Analyze` compile tant que la `Sema` est vivante, avec les règles suivantes :

- une unité par instance analysée (fonction + types des arguments) ;
- une unité générique qui accepte tout ;
- l'unité du programme (les instructions de premier niveau).

Une unité identique à la générique n'est pas gardée. À l'appel, l'unité dont la signature correspond aux types reçus est choisie.

L'IR est à registres (`Instruction` de 8 octets, voir le tableau dans `compiler.hpp`). Ses propriétés :

- **Même sémantique que l'arbre.** Les variables locales restent des liaisons de la portée. Elles sont réservées à l'entrée et invisibles jusqu'à leur `let`, ce qui conserve la portée dynamique. Les affectations passent par `Store` (types, RAII) et les appels par `CallValue`.
- **Opérations entières gardées.** `AddInt`, `SubInt`, `MulInt`, `AddIntImm`, `CompareInt` et `BranchInt` ont un chemin rapide int64 vérifié. Si les valeurs ne sont pas des `int`, l'opération générique s'applique. L'analyse choisit la forme générique seulement quand elle prouve qu'un opérande n'est pas un entier. Le résultat ne dépend donc jamais d'elle.
- **Couverture totale.** Ce que l'IR ne décrit pas est délégué à l'interpréteur par `EvalNode` (expression) et `ExecNode` (instruction, suivi des cibles de `break` et de `continue`). Cela couvre les classes, les membres, les pointeurs, les tubes, les lambdas et `switch`.
- **Optimiseur.** Il suit les sauts enchaînés, supprime le code mort et les sauts vers l'instruction suivante, et produit les fusions `LoadInt` + `AddInt` → `AddIntImm` ainsi que le pliage de constantes.
- **Vérificateur.** Il contrôle les registres, les cibles, les constantes, la nature des nœuds désignés et la forme des `ExecNode`. Toute unité, compilée ou chargée, passe par lui.

Les erreurs d'exécution gardent la ligne du nœud d'origine de l'instruction (`Unit::origins`).

## 5. Moteurs

`engine()` rend le moteur courant. `engine("natif" | "bytecode" | "arbre")` en change.

| Moteur | Description |
| --- | --- |
| `natif` (défaut) | code machine généré au premier appel d'une unité |
| `bytecode` | `ExecuteOne` exécute l'IR instruction par instruction |
| `arbre` | interpréteur de référence, utilisé par les tests d'équivalence |

### Moteur natif

`native.cpp` est un JIT par gabarits. Chaque instruction de l'IR devient du code machine.

Code généré en ligne :

- les constantes et les copies de registres ;
- la lecture et l'écriture d'une variable locale liée (int dans une variable non typée ou `int`) ;
- `SetLast` ;
- l'addition, la soustraction, la multiplication, la comparaison et le branchement int64, avec garde de nature et détection du débordement ;
- les sauts directs ;
- l'étape du budget sur les sauts arrière.

Le reste, et toute garde qui échoue, appelle `ExecuteOne` pour cette instruction. Les sauts dont la cible dépend de l'exécution passent par une table d'adresses.

| | x86_64 | aarch64 | riscv64 |
| --- | --- | --- | --- |
| Convention | System V | AAPCS64 | LP64 |
| Débordement | `jo` | `adds`/`b.vs`, `smulh` | comparaison de signes, `mulh` |
| Caches | cohérents | `dc cvau` + `ic ivau` par adresse | `fence.i` avant chaque entrée |
| Registres IR | 120 | 120 | 84 (`ld`/`sd` à 12 bits) |

Le code est écrit dans le tas du noyau. Celui-ci est mappé en lecture-écriture-exécution (`kernel_space.cpp`). `AllocateExecutable` et `ReleaseExecutable` sont les seuls points à changer le jour où le noyau séparera W et X.

### Budget

Le code compilé compte une étape par entrée d'unité, par appel et par saut arrière. L'arbre compte une étape par nœud. Une boucle compilée fait donc environ dix fois plus d'itérations dans le même budget de 50 000 étapes, et `while true {}` est toujours arrêté.

### Mesure

Boucle `while i < n { t = t + i * 3; i = i + 1 }`, 3 millions d'itérations, binaire hôte x86_64 `-O2`, analyse des 1000 commandes comprise :

| Moteur | Durée |
| --- | --- |
| arbre | 0,51 s |
| bytecode | 0,19 s |
| natif | 0,07 s |

## 6. `compile()`, `disasm()` et fichiers `.auc`

```text
aura> compile("calc.aura")              // diagnostics, statistiques, désassemblage
aura> compile("calc.aura", "calc.auc")  // écrit le fichier compilé
aura> run("calc.auc")                   // exécute sans analyse ni compilation
aura> disasm(carre)                     // unités d'une fonction
unite carre(any) : 4 instructions (5 avant optimisation), 2 registres, 1 locales, natif 1320 octets
   0  LoadLocal   r0, n
   1  LoadLocal   r1, n
   2  MulInt      r0, r0, r1
   3  Return      r0
```

`compile()` analyse en mode strict et refuse d'écrire le fichier s'il y a une erreur. Chaque diagnostic s'affiche sous la forme `fichier:ligne: erreur: ...`.

Le format `.auc` est décrit en tête de `auc.cpp` :

- en-tête `AUC1`, version, taille, puis CRC32 ;
- tables des noms ;
- source ;
- empreinte de l'arbre ;
- unités.

Le fichier ne contient pas l'arbre. Le parseur le reconstruit à partir du source, ce qui est rapide et déterministe, et son empreinte doit égaler celle du fichier. Un fichier fabriqué à la main ne peut donc pas injecter un arbre invalide : références hors limites, cycles, récursion sans fond.

Ensuite, chaque unité passe par `Verify`, et l'exécution borne toujours les lectures (itération, registres, constantes). Un fichier d'une autre version du langage est refusé par le message `recompilez-le`. Le code machine n'est jamais stocké : il est régénéré pour l'architecture courante.

L'écriture passe par `ShellHost::WriteFile`, qui applique les mêmes droits que `file.write` (`/etc` et `/dev` exigent `SystemFiles`). Un `.auc` fait 256 Kio au plus.

## 7. Tests

Les tests de `userland/tests/test_compiler.cpp` tournent à chaque démarrage, sur les trois architectures.

- **Équivalence.** Environ 70 commandes s'exécutent sur l'arbre et sur le moteur testé (bytecode, puis natif) : arithmétique, portée dynamique, boucles, `switch`, récursion, lambdas, erreurs avec leur ligne, nombres typés, `float128`, classes, pointeurs RAII, `@text`, namespaces, tubes. Les sorties, les erreurs, les résultats et les cellules de pointeurs vivantes doivent être identiques.
- **Unités et désassemblage.** Présence de `MulInt`, `BranchInt` et `AddIntImm`, et code machine effectivement généré.
- **Moteurs et budget.** Une boucle sans fin est arrêtée en bytecode comme en natif.
- **`.auc`.** Le rapport sans exécution, le refus des erreurs, l'aller-retour, puis le rejet de quatre fichiers abîmés : octet altéré, somme recalculée, fichier tronqué, source modifié.

Les mêmes fichiers de test se compilent aussi pour l'hôte (ASan et UBSan), puis pour aarch64 et riscv64 sous `qemu-user`. Le code machine des trois backends est ainsi exécuté hors du noyau.

## 8. Limites

- Pas de séparation W^X tant que le noyau mappe sa RAM en RWX.
- riscv64 : `fence.i` ne synchronise que le hart courant. Une migration entre la synchronisation et l'entrée dans le code est la seule fenêtre théorique.
- Les pointeurs possédants (`own`, `share`) ne peuvent pas être rangés dans une liste ou une table. Le RAII est attaché aux portées de fonction, pas aux blocs. 64 cellules de pointeurs au plus.
- Un littéral `float128` passé directement à un appel non typé est arrondi par `float64`. Il faut l'annoter (`let x: float128 = 0.1`).
- Une erreur statique bloque toute la commande, y compris ses parties correctes.
- L'analyse des templates ne suit pas les valeurs dynamiques (tables, namespaces natifs) : leur type reste inconnu et vérifié à l'exécution.
- Une unité compilée est oubliée quand l'interpréteur tasse ses nœuds en session longue. La fonction repasse alors par l'arbre.
