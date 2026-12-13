# Démarrage, comptes, connexion et authentification

Ce document décrit le parcours d'AuraOS de l'allumage à la session ouverte :
écran de démarrage, assistant de premier démarrage, connexion, verrouillage,
puis la gestion des comptes (Paramètres) et la demande de mot de passe dans le
shell. Il décrit aussi la persistance et le hachage qui les sous-tendent.

| Sujet | Fichiers |
|---|---|
| Écran de démarrage, assistant, connexion, verrouillage | `userland/include/ui/greeter.hpp`, `userland/src/ui/greeter.cpp` |
| Orchestration (étapes de démarrage, session, verrouillage) | `userland/src/service/services.cpp` |
| Comptes, rôles, élévation | `userland/include/security/accounts.hpp`, `userland/src/security/accounts.cpp` |
| Hachage | `userland/include/security/password.hpp`, `sha512.hpp` |
| Écriture atomique | `userland/include/config/storage.hpp`, `kernel/include/fs/store.hpp` |
| Fuseaux horaires | `userland/include/config/timezone.hpp` |
| Paramètres « Mon compte » et « Utilisateurs » | `applications/settings/src/main.cpp` |
| Authentification dans le shell | `userland/src/runtime/host.cpp`, `userland/src/ui/terminal_view.cpp`, `applications/terminal/src/main.cpp` |

## 1. Parcours de démarrage

```
allumage ─► écran de démarrage ─┬─► premier démarrage ? ─► assistant ─► session
                                └─► sinon ─────────────► connexion ─► session
session ─► Super+L / bouton du menu ─► verrouillage ─┬─► même compte ─► session
                                                    └─► « Changer d'utilisateur » ─► connexion
```

Le greeter (`ui::Greeter`) est une **couche plein écran** du bureau
(`Desktop::SetOverlay`) : tant qu'elle est posée, le bureau n'est ni dessiné
ni atteignable au clavier ou à la souris. L'assistant et la connexion sont
construits avec les widgets natifs (`ui::Ui`, `NodeBuilder`, `TextInput`,
`Button`) et suivent le thème clair/sombre ; l'écran de démarrage, lui, est
toujours sombre, comme celui du noyau qu'il prolonge.

### Écran de démarrage

Un seul écran, du premier pixel à la connexion : le noyau le dessine pendant
l'amorçage, puis le greeter le reprend à l'identique (même fonction de rendu,
`kernel/include/gfx/boot_screen.hpp`, voir le README, « Écran de démarrage »).
Logo, titre, version, barre de progression et liste des étapes. La première,
« Noyau et pilotes », couvre la moitié de la barre ; suivent les étapes
réellement exécutées par le service d'affichage (`BootStep`) :

| Étape | Travail |
|---|---|
| Affichage | lecture de la configuration, application du mode (EDID) |
| Paramètres | thème, langue, disposition clavier |
| Stockage | état du magasin persistant `/etc` |
| Comptes | chargement de `/etc/aura/users` |
| Fond d'écran | décodage du fond |
| Services | attente des services d'entrée et du shell (2 s au plus) |

Chaque étape s'exécute quand l'image précédente a été composée (au moins
120 ms après la précédente, 600 ms au plus) : la progression affichée
correspond donc à ce qui s'est vraiment passé. La barre s'anime au dixième de
pourcent ; à 100 %, l'écran reste 250 ms puis bascule vers l'assistant ou la
connexion.

### Assistant de premier démarrage

Il s'ouvre tant qu'aucun compte n'existe (`security::FirstBootRequired`).
Quatre pages, avec Précédent / Suivant :

1. **Langue** : français ou anglais, et disposition AZERTY / QWERTY,
   appliquées immédiatement (la saisie des pages suivantes en tient compte).
2. **Région** : 27 fuseaux (identifiants IANA, décalage fixe), de UTC−10
   (Honolulu) à UTC+12 (Auckland), dont +05:30 (Bombay, New Delhi).
3. **Affichage** : modes annoncés par l'écran (EDID) ; le mode choisi est
   appliqué tout de suite, pour juger du rendu avant de valider.
4. **Compte** : avatar (8 couleurs), nom affiché, identifiant (proposé à
   partir du nom affiché), mot de passe et confirmation.

Le bouton « Terminer » valide tout : paramètres écrits par
`config::WriteAtomic`, compte créé par `security::CreateInitialAdmin`. **Le
premier compte est toujours administrateur.** Une confirmation différente
vide le champ de confirmation et y place le curseur ; le compte n'est pas
créé.

### Connexion

- Une tuile par compte quand il y en a plusieurs (avatar, identifiant
  tronqué si trop long) ; le compte choisi s'affiche en grand avec son rôle.
- Champ de mot de passe masqué ; Entrée ou « Se connecter ».
- La vérification (SHA-512-crypt, 10 000 tours) prend un moment :
  « Vérification… » est dessiné **avant** le calcul.
- En cas d'échec, un message générique en rouge (« Identifiant ou mot de
  passe incorrect ») ne dit pas si le compte existe.
- Redémarrer et Éteindre restent accessibles sous la carte.

### Verrouillage et changement d'utilisateur

Super+L, ou le bouton cadenas du menu Démarrer, pose l'écran verrouillé :
seul le compte de la session peut le lever. « Changer d'utilisateur » ferme
les fenêtres d'applications, clôt la session et revient à la connexion.

Les champs de mot de passe sont effacés (écriture `volatile`, `TextInput::Wipe`)
à chaque reconstruction de l'interface, après usage et au changement de page.

## 2. Persistance et écriture atomique

`/etc` est un tmpfs adossé au disque virtio par le **magasin persistant** du
noyau (`kernel/include/fs/store.hpp`). Deux emplacements et deux en-têtes
avec numéro de séquence et CRC : une validation écrit l'emplacement inactif,
vide le cache du disque, puis écrit son en-tête. Au démarrage, l'en-tête valide
de plus grande séquence dont l'image a le bon CRC l'emporte. Une coupure laisse
toujours l'ancienne image ou la nouvelle, jamais un mélange.

Côté userland, toute écriture de configuration passe par
`config::WriteAtomic(path, data)` :

1. écrire le contenu complet dans `<chemin>.tmp` ;
2. `FileSync` du temporaire ;
3. `FileRename` du temporaire sur le chemin final ;
4. `FileSync` du répertoire, qui valide l'image du magasin sur le disque.

## 3. Comptes

### Fichier `/etc/aura/users`

Une ligne par compte, sur le modèle de `/etc/shadow` :

```
nom:nom affiché:rôle:avatar:$6$rounds=10000$<sel 16 car.>$<empreinte 86 car.>
```

- **Hachage** : SHA-512-crypt (format `$6$` de glibc / libxcrypt, compatible
  `crypt(3)`), 10 000 tours, sel de 16 caractères tiré de `/dev/hwrng`
  (virtio-rng). Le mot de passe n'est jamais écrit ; les tampons qui l'ont
  contenu sont effacés (`SecureZero`). La comparaison des empreintes est en
  temps constant.
- **Temporisation** : après trois échecs consécutifs sur un compte, chaque
  essai est refusé pendant un délai qui double (1 s, 2 s, 4 s… 30 s au plus).
- **Avatar** : `preset0` à `preset7` (couleur et initiale), ou `image` pour
  une image importée, recadrée et réduite en 96×96 dans
  `/etc/aura/avatars/<nom>.bmp`.

### Validation des saisies

| Saisie | Règle |
|---|---|
| Identifiant | 1 à 32 caractères, minuscules, chiffres, `-` et `_`, commence par une lettre |
| Nom affiché | 1 à 47 caractères, sans `:` ni caractère de contrôle |
| Mot de passe | 4 à 128 caractères, non vide, sans caractère de contrôle ; confirmation identique |
| Rôle | `admin`, `coadmin`, `standard`, `limited` |
| Image d'avatar | chemin absolu de 6 à 255 octets, sans caractère de contrôle ni composant `..`, extension `.bmp` ; image 512×512 au plus |
| Fuseau | identifiant de la liste (`Europe/Paris`…), ou `UTC±H`, `UTC±HH`, `UTC±HH:MM` (minutes 00, 15, 30 ou 45) dans la limite de ±14 h |
| Résolution | mode annoncé par l'écran (assistant, Paramètres) ; `display.mode` du shell : de 320×240 à 7680×4320 |

### Rôles et droits

| Droit (`Permission`) | admin | coadmin | standard | limited |
|---|:-:|:-:|:-:|:-:|
| Gérer les administrateurs (`ManageAdmins`) | ✓ | | | |
| Gérer les comptes standard et limités (`ManageUsers`) | ✓ | ✓ | | |
| Paramètres système (`SystemSettings`) | ✓ | ✓ | | |
| Services (`ManageServices`) | ✓ | ✓ | | |
| Processus (`ManageProcesses`) | ✓ | ✓ | | |
| Fichiers sous `/etc`, `/dev` (`SystemFiles`) | ✓ | ✓ | | |
| Éteindre, redémarrer (`PowerControl`) | ✓ | ✓ | ✓ | |
| Ses propres réglages (`PersonalSettings`) | ✓ | ✓ | ✓ | |
| Lancer des applications | ✓ | ✓ | ✓ | ✓ |

Garde-fous appliqués par `security::` quel que soit l'appelant :

- il reste toujours au moins un administrateur (ni suppression ni
  rétrogradation du dernier) ;
- le compte de la session ouverte ne peut pas être supprimé ;
- un co-administrateur ne peut ni créer, ni modifier, ni supprimer un
  administrateur ou un co-administrateur, ni promouvoir quiconque à ces rôles.

### Élévation

Toute opération d'administration exige une `security::Grant`, obtenue par
`security::Elevate(permission, nom, mot_de_passe, grant)` : la preuve qu'un
compte disposant du droit visé s'est authentifié il y a moins de **5 minutes**
(`GRANT_LIFETIME_MS`). Nom vide : n'importe quel compte autorisé. Les
fonctions qui modifient un compte (`AddAccount`, `RemoveAccount`, `SetRole`,
`SetDisplayName`, `ResetPassword`, `SetAvatar`, `ImportAvatar`) la vérifient
toutes. Celles qui portent sur la session courante (`ChangeOwnPassword`,
`ChangeOwnDisplayName`, `ChangeOwnAvatar`, `ImportOwnAvatar`) n'en ont pas
besoin ; le changement de mot de passe exige l'actuel.

## 4. Paramètres

### Mon compte

- Grand avatar, nom affiché modifiable.
- Choix d'un avatar prédéfini, ou import d'une image BMP par son chemin.
- Changement de mot de passe : actuel, nouveau, confirmation. Les trois
  champs sont vidés après la tentative ; en cas d'erreur, le curseur revient
  sur le mot de passe actuel.

### Utilisateurs (zone protégée)

Verrouillée par défaut : il faut le mot de passe d'un compte autorisé
(`Elevate(ManageUsers)`). Un compte standard ne peut pas la déverrouiller
avec son propre mot de passe. Une fois déverrouillée :

- bandeau « Déverrouillé par X (rôle) – expire dans N min » et bouton
  Verrouiller ; la page se referme d'elle-même à l'expiration ;
- liste des comptes (avatar, nom, identifiant, rôle, session ouverte) ;
- fiche d'un compte : renommer, rôle (4 boutons), avatar prédéfini ou image,
  réinitialiser le mot de passe (nouveau + confirmation), supprimer après une
  confirmation en deux temps (impossible pour la session ouverte) ;
- ajout d'un compte : identifiant, nom affiché, mot de passe, confirmation,
  rôle ;
- rappel des droits de chaque rôle.

Chaque action affiche le résultat en vert ou l'erreur en rouge
(`security::Describe(Status)`, bilingue). Si un autre programme modifie les
comptes, la page se reconstruit (`security::Generation`).

## 5. Shell : commandes protégées

### Commandes

| Commande | Droit exigé |
|---|---|
| `system.poweroff()`, `system.reboot()` | `PowerControl` |
| `file.write/create/remove` sous `/etc` ou `/dev` ; `directory.create` idem | `SystemFiles` |
| `file.read("/etc/aura/users")` | `SystemFiles` |
| `task.kill(pid)` | `ManageProcesses` |
| `service.start/stop/restart/reload(unit)` | `ManageServices` |
| `display.mode(l, h)` | `SystemSettings` |
| `user.add(nom, affiché[, rôle])`, `user.remove(nom)`, `user.role(nom, rôle)`, `user.rename(nom, affiché)`, `user.passwd(nom)` | `ManageUsers` (`ManageAdmins` si un administrateur ou co-administrateur est concerné) |

Sans droit : `user.list()`, `user.whoami()`, `user.info([nom])`,
`user.passwd()` (son propre mot de passe : l'actuel est demandé),
`user.rename(soi, affiché)` et `user.revoke()`, qui oublie l'autorisation en
cache.

### Déroulé

1. Sans session ouverte, la commande est refusée.
2. Une autorisation obtenue il y a moins de 5 minutes, par le même
   utilisateur, suffit (comme `sudo`).
3. Si la commande ne vient pas d'un terminal interactif (script de
   démarrage, autre service), elle est **refusée sans invite** :
   `… exige une authentification : appel non interactif refuse`.
4. Sinon le shell demande un mot de passe : celui de l'utilisateur s'il a le
   droit (comme `sudo`), sinon celui de n'importe quel compte qui l'a (comme
   polkit). **3 essais**, avec le numéro de l'essai ; la temporisation des
   échecs s'applique ; Échap annule ; 60 s sans réponse annulent aussi.

```
aura> user.add("paul", "Paul Martin", "standard")
[auth] user.add : mot de passe de clementcharriere (Echap annule)
mot de passe> ********
Identifiant ou mot de passe incorrect (essai 1 sur 3)
[auth] user.add : mot de passe de clementcharriere (Echap annule)
mot de passe> ********
[auth] autorise pour 5 minutes (user.revoke() pour oublier)
Mot de passe initial du compte :
mot de passe> ********
Confirmez-le :
mot de passe> ********
compte cree
```

### Protocole terminal ↔ shell

Les commandes circulent par messages (`aura::kernel::proc::Message`, texte de
256 octets) ; trois bits de `b` (`service/protocol.hpp`) s'ajoutent :

| Drapeau | Sens |
|---|---|
| `SHELL_INTERACTIVE` | la commande vient d'un terminal qui sait saisir un secret |
| `SHELL_SECRET` | sur une réponse : invite de mot de passe ; sur une commande : le secret saisi |
| `SHELL_CANCELLED` | avec `SHELL_SECRET` : saisie annulée (Échap) |

Le service shell note l'émetteur et son caractère interactif avant
d'exécuter la ligne (`RuntimeHost::SetRequester`). Pendant l'attente du
secret, il n'accepte que le message `SHELL_SECRET` du même émetteur ; un
secret égaré est effacé, et une autre commande reçoit « shell occupe ». Le
terminal passe en mode secret (`TerminalView::BeginSecret`) : saisie affichée
en `*`, ni historique ni rappel, rien d'écrit dans le journal du terminal ;
le message envoyé et les tampons sont effacés après usage.

## 6. Souris

Les saccades venaient de l'ordonnanceur : `Sleep` attendait en boucle sur
`hlt` sans rendre la main. Avec un tick de 250 Hz et un quantum de 10 ticks,
un service « endormi » gardait son cœur jusqu'à 40 ms, et le compositeur
attendait derrière lui. Le sommeil est désormais bloquant
(`Scheduler::SleepUntil`, champ `wake_ms` du fil) : le fil quitte la file des
prêts et l'ordonnanceur le réveille à l'échéance. S'y ajoutent la sortie
virtio-gpu à la taille réelle de la fenêtre et la tablette virtio (position
absolue, sans capture), voir [`INPUT_DISPLAY.md`](INPUT_DISPLAY.md).

Méthode de vérification : un script QMP déplace le pointeur absolu en cercle
en continu (`input-send-event` à cadence fixe, par exemple 60 positions par seconde), pendant qu'on
observe la fenêtre QEMU et qu'on capture l'écran à intervalles. Le curseur
suit sans à-coups.

## 7. Tests

`make test ARCH=…` exécute, entre autres (`userland/src/test/test_security.cpp`) :

- vecteurs SHA-512 et SHA-512-crypt de référence (glibc) ;
- sel aléatoire et vérification d'empreinte ;
- validation des identifiants, noms, mots de passe, chemins d'image ;
- comptes, rôles et garde-fous (dernier administrateur, session ouverte,
  limites du co-administrateur, mot de passe actuel exigé) ;
- temporisation des échecs ;
- fuseaux horaires (changement de jour, d'année, année bissextile) ;
- écriture atomique (aucun temporaire ne subsiste) ;
- refus du shell sans session ou sans terminal interactif, sans invite.

Les tests travaillent sur `/tmp/aura-users-test`, jamais sur les comptes
réels.

Parcours vérifiés à la main dans QEMU : assistant sur disque vierge,
connexion après redémarrage, verrouillage, gestion des comptes dans les
Paramètres, invites du shell (mauvais mot de passe, annulation, cache de
5 minutes, `user.revoke()`).

## 8. Limites connues

- **Pas d'heure d'été** : un fuseau est un décalage fixe (Paris = UTC+01:00
  toute l'année).
- **Espace d'adressage unique** : le userland partage la mémoire. La sécurité
  repose sur la discipline d'API (`Grant` exigée partout), pas sur une
  isolation matérielle ; un programme malveillant compilé dans l'image
  pourrait la contourner.
- Le secret transite par une boîte aux lettres du noyau ; la copie du
  message dans la file n'est pas effacée explicitement.
- Le terminal lancé au démarrage existe avant la connexion (caché derrière
  l'écran de connexion) ; ses commandes protégées exigent de toute façon une
  session.
- Traduction partielle : l'assistant, la connexion et les messages des comptes
  sont bilingues, pas encore toute l'interface.
- Avatars importés : BMP seulement, 512×512 au plus.
- Une valeur texte du shell est limitée à 192 caractères (`ValueArena`) :
  `file.read` d'un fichier plus long est tronqué.
