# Terminal interactif

Le Terminal d'AuraOS est un interpréteur interactif d'Aura Shell, à la manière de
l'invite de Python. On y tape une commande, ou un bloc de plusieurs lignes, et le
terminal la colore, l'indente et la complète avant de l'envoyer au shell. `help()`
ouvre une aide navigable, `run("script.aura")` exécute un fichier, et
`history.*` gère l'historique.

```
 TerminalView (widget)                         service de shell
 ┌──────────────────────────────┐   IPC     ┌──────────────────────────┐
 │ journal : lignes String +    │  morceaux │ accumule SHELL_PARTIAL   │
 │           octet de style     │ ────────► │ Session::ExecuteLine     │
 │ saisie  : EditBuffer         │           │   Interpreter::Execute   │
 │   coloration (highlight)     │ ◄──────── │     Collect() puis run   │
 │   indentation (IndentAfter)  │  réponse  │ RuntimeHost              │
 │   complétion (Complete)      │  FINAL /  │   history.*, run, help   │
 │ aide    : HelpBrowser        │  ERROR /  └──────────────────────────┘
 └──────────────────────────────┘  HELP
        │ Haut/Bas                      ▲ symboles + répertoire courant
        ▼                               │
 runtime::CommandHistory      runtime::ShellSymbols (publiés après chaque commande)
```

## 1. Utilisation

| Touche | Effet |
| --- | --- |
| `Entrée` | envoie la commande. Si un bloc `{ ( [` ou un commentaire `/*` reste ouvert, ajoute plutôt une ligne indentée (invite `....>`) |
| `Maj+Entrée` | force une nouvelle ligne |
| `Tab` / `Maj+Tab` | complète le mot sous le curseur, ou indente / désindente la ligne |
| `←` `→` `Début` `Fin` | déplacent le curseur. `Début` va au premier caractère non blanc, puis en colonne 0 |
| `Ctrl+←` `Ctrl+→` | sautent d'un mot |
| `Maj` + déplacement | étend la sélection |
| `↑` `↓` | changent de ligne dans un bloc ; sur la première ou la dernière ligne, parcourent l'historique. Le brouillon en cours est conservé |
| `Ctrl+A` `Ctrl+X` `Ctrl+V` | tout sélectionner, couper, coller (dans la saisie) |
| `Ctrl+C` | copie la sélection. Sans sélection, abandonne la saisie (`^C`) |
| `Ctrl+Maj+C` | copie la sélection, ou tout le journal |
| `Ctrl+Maj+V` | colle |
| `Ctrl+L` | efface l'écran |
| `Échap` | enlève la sélection, puis vide la saisie |
| `F1` | ouvre l'aide |
| `PgPréc` `PgSuiv`, molette | font défiler le journal (`Maj` + molette : défilement horizontal) |
| souris | glisser pour sélectionner, dans le journal comme dans la saisie ; double clic pour sélectionner un mot |

Une `}`, une `]` ou une `)` tapée en début de ligne revient au niveau du bloc
qu'elle ferme. Entrée entre deux accolades (`{|}`) ouvre une ligne vide
indentée, et l'accolade passe sur la ligne suivante.

```text
aura> fn carre(x) {
....>     let r = x * x
....>     return r
....> }
aura> carre(7)
49
aura> inconnu(1)
erreur: ligne 1: variable inconnue : inconnu      ← en rouge
```

<a id="answer"></a>
### Dernier résultat : `answer`

Le mot-clé `answer` vaut le résultat de la dernière commande qui en a produit
un, comme `ans` sur une calculatrice. Il vaut `nil` avant la première.

- Une instruction sans valeur (`let`, affectation, boucle) ne le change pas.
- Une commande en erreur ne le change pas non plus.

```text
aura> 6 * 7
42
aura> answer + 1
43
aura> let x = 1
aura> answer * 2
86
```

`answer` est coloré comme un mot-clé, proposé par la complétion et décrit dans
`help("answer")`. Il marche aussi dans le terminal intégré de l'Éditeur (voir
[`EDITOR.md`](EDITOR.md)).

### Complétion

| Contexte | Candidats |
| --- | --- |
| début d'un nom | fonctions intégrées (`echo(`), namespaces (`file.`), mots-clés, variables, fonctions et classes de la session |
| après `namespace.` | méthodes du namespace : `history.cl` donne `history.clear()` (une méthode sans paramètre reçoit ses parenthèses) |
| après `valeur.` | méthodes de texte, de liste et de table |
| dans une chaîne | chemins, relatifs au répertoire courant (`shell.goto`). Un répertoire reçoit un `/` |
| position de type | après `let x:`, un paramètre `fn f(a:`, `->`, `Boite<` ou `: own ` : types (`int8`, `text`...), concepts (`comparable`...), `own`/`share`/`weak`/`ref` et noms de la session. Une clé de table (`{a: `) garde la complétion normale |
| après `@` | attributs : `@te` donne `@text ` |

Avec un seul candidat, Tab l'insère. Avec plusieurs, Tab insère d'abord leur
préfixe commun, puis affiche la liste une fois.

### Aide : `help()`

`help()` (ou `F1`) remplace le journal par un navigateur. À gauche, les commandes
par catégorie, avec un `*` pour celles qui demandent un mot de passe. À droite, la
fiche de la commande choisie : signature colorée, description, paramètres
(facultatifs signalés), exemple et catégorie. La liste commence par les
**guides du langage** :

| Guide | Contenu |
| --- | --- |
| `syntaxe` | tour rapide : variables, fonctions, contrôle, classes, commentaires |
| `types` | annotations `nom: type`, `-> type`, typage graduel, types disponibles |
| `nombres` | `int8` … `int128`, `uint8` … `uint128`, `float8` … `float128`, littéraux, conversions |
| `templates` | `fn f<T: concept>`, `class Boite<T>`, monomorphisation, contraintes |
| `pointeurs` | `own`, `share`, `weak`, `ref`, `move`, `drop`, `*p`, destructeurs |
| `attributs` | `@text` sur un `enum` |
| `diagnostics` | erreurs et avertissements de l'analyse statique |
| `compilation` | `compile`, `disasm`, `engine`, fichiers `.auc` |

Suivent les fonctions intégrées, les namespaces, les méthodes, le langage
(mots-clés, dont `own`, `move`, `@text`, `*`) et la catégorie **Types et
concepts** (`bool`, `text`, `list`, `table`, `any`, `uint`, `float`,
`comparable`, `numeric`, `equatable`, `container`, `printable`).

- Taper du texte filtre la liste. La recherche porte sur le nom puis sur le
  résumé, et ignore la casse.
- `↑` `↓` `PgPréc` `PgSuiv` `Tab` changent de commande. La molette fait défiler
  la liste ou la fiche.
- `Entrée`, ou un second clic, insère la commande dans la saisie : `file.read(`.
  Sur un guide, `Entrée` insère son exemple, prêt à exécuter ou à modifier.
- `Échap` vide la recherche, puis ferme l'aide.

`help("history")`, `help("file.read")` et `help(file.read)` ouvrent l'aide déjà
filtrée. Un mot-clé, un attribut, un type, un concept ou un guide s'écrit aussi
sans guillemets : `help(own)`, `help own`, `help @text`, `help templates`,
`help(comparable)`. Le parseur les passe alors à `help` comme du texte. Hors
terminal (script, autre service, tests), `help()` écrit le catalogue en texte :
une liste compacte, la fiche complète pour un nom exact (exemples sur plusieurs
lignes indentés), les lignes correspondantes sinon.

Le catalogue (`userland/src/shell/catalog.cpp`) décrit les guides du langage,
les fonctions intégrées, les méthodes de tous les namespaces, les méthodes de
texte, de liste et de table, les mots-clés, les types et les concepts. Un test vérifie que chaque nom est unique et que chaque
entrée a une signature et un résumé.

### Scripts : `run(chemin)`

```text
aura> file.write("/tmp/outils.aura", "fn salut(n) { return \"bonjour \" + n }")
aura> run("/tmp/outils.aura")
aura> salut("Bob")
bonjour Bob
```

Le script s'exécute dans la portée de l'appelant, comme `source` en shell : ses
fonctions, classes et variables globales restent définies. Règles :

- chemin relatif au répertoire courant ;
- 64 Kio au plus ; la base des comptes est refusée ;
- `return x` au niveau du script rend `x` à `run` ;
- budget d'étapes propre (50 000), celui de l'appelant est restauré ensuite ;
- 4 `run` imbriqués au plus, ce qui arrête un script qui se lance lui-même ;
- les erreurs sont préfixées du fichier : `/tmp/a.aura : ligne 3: ...`.

Un script peut aussi être compilé ([COMPILER.md](COMPILER.md)) :

```text
aura> compile("/tmp/outils.aura")                    // rapport : diagnostics, IR
aura> compile("/tmp/outils.aura", "/tmp/outils.auc")  // fichier compilé
aura> run("/tmp/outils.auc")                          // ni analyse ni compilation
```

Un `.auc` fait 256 Kio au plus ; `run` vérifie sa somme CRC32, sa version et
chacune de ses unités avant d'exécuter quoi que ce soit.

### Historique : `history`

L'historique est partagé par tous les terminaux ouverts. Il garde 500 commandes,
en mémoire seulement : il est vide après un redémarrage. Un bloc de plusieurs
lignes compte pour une seule entrée. Les lignes vides et la répétition immédiate
d'une commande ne sont pas ajoutées. Les mots de passe n'y entrent jamais.

| Commande | Effet |
| --- | --- |
| `history.list()` / `history.list(n)` | affiche l'historique numéroté (les `n` dernières) |
| `history.count()` | nombre d'entrées |
| `history.search(texte)` | affiche les entrées qui contiennent `texte` (casse ignorée), rend leur nombre |
| `history.remove(numero)` | supprime l'entrée `numero` (numéros de `history.list()`, à partir de 1) |
| `history.clear()` | vide l'historique, rend le nombre d'entrées supprimées |
| `history.export(chemin)` | écrit une commande par ligne dans `chemin` ; le fichier se rejoue avec `run`. Écrire sous `/etc` ou `/dev` demande le mot de passe |
| `shell.history()` | les 24 dernières commandes, en liste (forme d'origine) |

## 2. Texte dynamique

L'ancien terminal rangeait son texte dans une grille fixe de 512 × 257 octets,
et la saisie dans 256 octets. Tout est maintenant dimensionné au contenu :

| Élément | Stockage | Borne |
| --- | --- | --- |
| ligne du journal | `lib::String` + un octet de style par octet | coupée à 4 096 octets |
| journal | anneau de `MAX_LINES` lignes (2 000), tampons réutilisés | les plus anciennes disparaissent |
| saisie | `EditBuffer` (`lib::String`) | 16 Kio |
| commande envoyée au shell | morceaux de 240 octets (`SHELL_PARTIAL`), coupés entre deux caractères UTF-8 | 64 Kio |
| sortie d'une commande | `lib::String` | 256 Kio, puis `[sortie tronquee]` |
| aide en texte | `lib::String` | sans troncature |

Les bornes existent parce que `lib::String` arrête le noyau quand le tas est
épuisé : une boucle de `echo` ne doit pas pouvoir y conduire.

Les styles (`ui::TextStyle`) sont des octets : normal, atténué, invite, erreur,
succès, avertissement, accent, titre, puis les 13 styles syntaxiques à partir de
16. `StyleColor(theme, octet)` choisit la couleur selon le thème, avec une
palette claire et une palette sombre.

## 3. Coloration et indentation

`shell/highlight.hpp` est un analyseur lexical tolérant. Contrairement au lexer,
il n'échoue jamais : une chaîne non fermée est simplement colorée `Error`, comme
un nom collé à un nombre (`12ab`). Les nombres suivent les règles du lexer :
`0x2A`, `0b101`, `1_000`, `3.14`, `6.02e+23`. Un `<` collé à un nom ouvre des
chevrons de template ; `a < b`, avec des blancs, reste une comparaison.

| Style | Exemples |
| --- | --- |
| `Keyword` | `let`, `fn`, `if`, `for`, `class` |
| `Literal` / `Number` / `String` | `true`, `nil` / `42` / `"texte"` |
| `Comment` | `# ...`, `// ...`, `/* ... */` |
| `Namespace` / `Function` | `file` / `read` dans `file.read(...)`, `echo` |
| `Type` | nom de classe (majuscule initiale) ; type ou concept après `:`, après `->`, après `: own` et entre les chevrons d'un template (`max<T: comparable>`, `Boite<int>`) |
| `Variable` | `$x`, paramètres dans l'aide |

Deux fonctions s'appuient sur la même analyse :

- `IsComplete(source)` : pas de bloc ni de commentaire ouvert. Une fermante en
  trop rend aussi `true`, pour que l'interpréteur signale l'erreur au lieu
  d'attendre une ligne de plus.
- `IndentAfter(avant)` : profondeur × 4 espaces.

L'éditeur de code (`ui::CodeEdit`) utilise la coloration et l'indentation
automatique pour le langage `aura`.

## 4. Mémoire de l'interpréteur en session longue

Les réservoirs de l'interpréteur sont fixes (textes, listes, tables, objets,
nœuds, fonctions) et alloués linéairement. Sans récupération, une session
interactive les épuisait après quelques dizaines de commandes : 64 listes au
total, par exemple. `Interpreter::Collect()` s'exécute au début de chaque
commande. À ce moment, les seules racines sont les variables globales, les
champs statiques et les chaînes littérales des fonctions conservées.

1. **Valeurs.** Marquage depuis les racines, propagation dans les listes, tables
   et objets atteints, tassement vers le bas en conservant l'ordre, puis
   réécriture de toutes les références (`Text`, `List`, `Table`, `Object`,
   `Super`, nom d'une `NativeMethod`).
2. **Fonctions.** Une fonction qui n'est plus référencée (redéfinie, lambda
   temporaire) libère son emplacement. Les indices sont translatés partout.
3. **Nœuds.** Chaque analyse (commande ou script) occupe une plage de nœuds et
   garde son texte source. Une plage sans fonction ni classe vivante est rendue.
   Le cas courant est une commande qui ne définit rien : ses nœuds sont rendus
   immédiatement. Quand les trous laissés par d'anciennes définitions dépassent
   1/8 d'une arène déjà à moitié pleine, les sources conservées sont
   réanalysées dans l'ordre. L'analyseur est déterministe et produit le même
   arbre décalé d'un delta, que l'on applique aux racines des fonctions et aux
   initialiseurs de champs.

Le test `terminal.session_longue_sans_epuisement` enchaîne 600 commandes (listes,
lambdas, redéfinitions) et vérifie que les réservoirs restent bas et que les
valeurs encore référencées survivent.

## 5. Protocole avec le service de shell

| Drapeau | Sens | Émis par |
| --- | --- | --- |
| `SHELL_INTERACTIVE` | la commande vient d'un terminal (mot de passe possible) | terminal |
| `SHELL_PARTIAL` | morceau de commande, d'autres suivent | terminal |
| `SHELL_FINAL` | dernier morceau de la réponse | shell |
| `SHELL_ERROR` | ce morceau est un diagnostic (affiché en rouge) | shell |
| `SHELL_HELP` | ouvrir l'aide, le texte est le sujet | shell (`help()`) |
| `SHELL_CLEAR` | effacer l'écran avant d'afficher | shell |
| `SHELL_SECRET` / `SHELL_CANCELLED` | invite de mot de passe et sa réponse | les deux |

Le shell accumule les morceaux d'un même émetteur. Un morceau venu d'un autre
émetteur abandonne la commande incomplète, et une commande de plus de 64 Kio est
refusée. Après chaque commande, la session publie ses noms globaux et le
répertoire courant (`runtime::ShellSymbols`) : la complétion du terminal les lit
sans passer par l'IPC.

## 6. Édition partagée : `ui::EditBuffer`

Le moteur d'édition est le même pour le terminal, `TextInput` (champs d'une
ligne : connexion, Paramètres) et `CodeEdit` :

- texte `lib::String`, curseur et ancre (sélection) en octets, toujours sur une
  frontière UTF-8 ;
- déplacements par caractère, par mot, `Début` intelligent, `Fin`, et lignes
  avec colonne mémorisée ;
- suppression par caractère, par mot ou de la sélection ; insertion qui filtre
  les caractères de contrôle et remplace Tab par 4 espaces ;
- presse-papiers commun (`runtime::Clipboard`) ;
- mode secret (mots de passe) : capacité réservée d'un bloc, donc aucun ancien
  tampon abandonné dans le tas ; copie et coupe désactivées ; effacement
  volatil à la destruction.

`TextInput` y ajoute le défilement horizontal, la sélection à la souris et le
double clic. Son API publique est inchangée. `CodeEdit` ajoute les numéros de
ligne, le défilement qui suit le curseur, `PgPréc`/`PgSuiv`, Tab/Maj+Tab et la
coloration Aura.

## 7. Fichiers

| Fichier | Rôle |
| --- | --- |
| `userland/include/ui/terminal_view.hpp` / `src/ui/terminal_view.cpp` | widget Terminal |
| `userland/include/ui/edit_buffer.hpp` / `src/ui/edit_buffer.cpp` | moteur d'édition |
| `userland/include/ui/help_browser.hpp` / `src/ui/help_browser.cpp` | navigateur d'aide |
| `userland/include/ui/text_style.hpp` / `src/ui/text_style.cpp` | styles et palettes |
| `userland/include/shell/catalog.hpp` / `src/shell/catalog.cpp` | catalogue des commandes |
| `userland/include/shell/highlight.hpp` / `src/shell/highlight.cpp` | coloration, blocs ouverts, indentation |
| `userland/include/shell/completion.hpp` / `src/shell/completion.cpp` | complétion |
| `userland/include/runtime/shell_state.hpp` / `src/runtime/shell_state.cpp` | historique et symboles partagés |
| `userland/tests/test_terminal.cpp` | 16 tests |

## 8. Limites

- L'historique n'est pas encore écrit sur disque ; `history.export` permet de le
  sauvegarder.
- Les textes du langage restent limités à 192 octets par valeur, et les listes à
  24 éléments : seul le transport (saisie, sortie, aide) est dynamique.
- La complétion ne connaît pas le type d'une variable : après `x.`, elle propose
  toutes les méthodes de texte, de liste et de table.
- L'application Éditeur garde son propre tampon : elle n'utilise pas encore
  `CodeEdit` et n'a donc pas la sélection.
