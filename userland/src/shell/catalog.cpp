#include "shell/catalog.hpp"

namespace aura::shell {

namespace {

    using aura::kernel::lib::StringView;

    constexpr CommandKind N = CommandKind::Native;
    constexpr CommandKind B = CommandKind::Builtin;
    constexpr CommandKind K = CommandKind::Keyword;
    constexpr CommandKind T = CommandKind::TextMethod;
    constexpr CommandKind L = CommandKind::ListMethod;
    constexpr CommandKind M = CommandKind::TableMethod;
    constexpr CommandKind Y = CommandKind::Type;
    constexpr CommandKind G = CommandKind::Guide;

    // Ordre d'affichage : guides du langage, fonctions integrees, namespaces
    // systeme, methodes des valeurs, le langage, puis les types. Dans un
    // groupe, l'ordre est celui d'usage. Dans `details` et `example`, `\n`
    // separe les lignes.
    constexpr CommandInfo COMMANDS[] = {
        // --- Guides du langage ---
        {"syntaxe", "let nom: type = valeur", "Tour rapide du langage Aura Shell",
         "Variables : let ou var (modifiables), const (fixe) ; le type apres ':' est facultatif.\n"
         "Fonctions : fn nom(a: int) -> text { ... } ; fn(x) { ... } sans nom est anonyme.\n"
         "Controle : if/else, while, do/while, for x in liste, switch/case, break, continue.\n"
         "Classes : class, extends, init, static, abstract ; enum et namespace.\n"
         "Appel sans parentheses : echo bonjour, file.read /etc/version.\n"
         "Commentaires : #, // et /* ... */.\n"
         "Guides : types, nombres, templates, pointeurs, attributs, diagnostics, compilation.",
         "", "fn carre(n: int) -> int { return n * n }\nfor i in range(4) { echo(carre(i)) }", G, false},
        {"types", "nom: type    fn f(a: type) -> type", "Annotations de type et typage graduel",
         "Une annotation est facultative en mode interactif : une valeur sans type est verifiee a "
         "l'execution. compile() analyse en mode strict et exige des types connus.\n"
         "Types : bool, text, list, table, fn, nil, any ; entiers int8 a int128 et uint8 a uint128 "
         "(int = int64, uint = uint64) ; flottants float8 a float128 (float = float64) ; alias "
         "courts i8, u32, f64...\n"
         "Une classe ou un enum sert de type ; Boite<int> designe une classe template.\n"
         "Pointeurs : own T, share T, weak T, ref T.\n"
         "Une affectation typee convertit sans perte ; une perte est une erreur.",
         "", "let n: int32 = 40\nfn moyenne(a: float, b: float) -> float { return (a + b) / 2 }", G,
         false},
        {"nombres", "int8 ... int128, uint8 ... uint128, float8 ... float128",
         "Entiers et flottants de 8 a 128 bits",
         "Litteraux : 42, 0x2A, 0b101010, 1_000_000, 3.14, 6.02e23. Un litteral prend le type de "
         "l'autre operande.\n"
         "Un debordement est une erreur, jamais un repli silencieux.\n"
         "Conversion explicite verifiee : int8(300) echoue (300 ne tient pas dans int8).\n"
         "Flottants calcules en logiciel ; float8 au format E5M2 ; un litteral affecte a un "
         "float128 garde son motif exact.",
         "", "let octet: uint8 = 255\nfloat32(1) / 3", G, false},
        {"templates", "fn nom<T: concept>(a: T) -> T { ... }", "Fonctions et classes generiques, concepts",
         "Les parametres de template s'ecrivent entre < >, chacun avec une contrainte facultative "
         "apres ':' : un concept (comparable, numeric, equatable, container, printable) ou le nom "
         "d'une classe, qui exige d'en deriver.\n"
         "T est deduit des arguments a chaque appel : l'analyse cree une instance par combinaison "
         "de types (monomorphisation, comme en C++) et le compilateur une unite par signature "
         "(voir disasm).\n"
         "Classe template : class Boite<T> { ... }, instanciee par new Boite<int>().\n"
         "Une contrainte non respectee est une erreur avant l'execution : "
         "template : comparable attendu pour T, text obtenu.",
         "", "fn max<T: comparable>(a: T, b: T) -> T { if a > b { return a } return b }\n"
             "class Boite<T> { let v: T = nil }\nlet b = new Boite<int>()",
         G, false},
        {"pointeurs", "own v   share v   weak p   ref p   move p   drop p   *p",
         "Pointeurs RAII securises",
         "own : proprietaire unique, detruit a la sortie de la fonction qui le possede (le "
         "destructeur drop() de l'objet est appele). Sa copie est un emprunt ; return p rend la "
         "propriete a l'appelant.\n"
         "share : proprietaires multiples, detruit avec le dernier ; refs(p) les compte.\n"
         "weak : ne retient pas l'objet ; lock(w) rend un share ou nil, alive(w) le teste.\n"
         "ref : emprunt verifie a chaque usage. move : transfere la propriete. drop : libere "
         "tout de suite. *p : la valeur pointee.\n"
         "Detecte avant l'execution : double liberation, usage apres drop ou move, retour d'un "
         "emprunt local, pointeur possedant range dans une liste ou une table.",
         "", "class Fichier { fn drop() { echo(\"ferme\") } }\n"
             "fn lire() { let _f = own new Fichier() }\nlire()   # affiche ferme",
         G, false},
        {"attributs", "@nom declaration", "Attributs de declaration (@text)",
         "Un attribut s'ecrit @nom ou @nom(arguments) devant une declaration.\n"
         "@text sur un enum : les valeurs s'affichent par leur nom, se comparent a un texte, et "
         "Nom.from(\"texte\") rend la valeur ou nil. Sans @text, comparer un enum a un texte est "
         "une erreur.",
         "", "@text enum Couleur { Rouge, Vert }\nCouleur.from(\"Vert\") == Couleur.Vert", G, false},
        {"diagnostics", "ligne N: erreur: ...    ligne N: avertissement: ...",
         "Erreurs et avertissements de l'analyse statique",
         "Chaque commande et chaque script est analyse avant de s'executer, comme en Zig : une "
         "erreur certaine bloque toute la commande, un avertissement s'affiche sans rien empecher.\n"
         "Variables : lecture avant initialisation, constante reaffectee (erreurs) ; variable "
         "inutilisee, changement de type (avertissements).\n"
         "Memoire : double liberation, usage apres drop ou move, emprunt local retourne (erreurs) ; "
         "pointeur ignore, weak lu sans lock (avertissements).\n"
         "Boucles : while true sans sortie, condition dont aucune variable ne change.\n"
         "Types et calcul : operandes incompatibles, conversion avec perte, division par zero, "
         "constante qui deborde. Code inaccessible : avertissement.",
         "", "let x\necho(x + 1)   # erreur : x est lue avant d'etre initialisee", G, false},
        {"compilation", "compile(source [, sortie.auc])", "Compilateur, moteurs et fichiers .auc",
         "Chaque fonction est traduite en IR optimise, puis en code machine (x86_64, aarch64, "
         "riscv64) a son premier appel.\n"
         "engine(\"natif\"), engine(\"bytecode\") ou engine(\"arbre\") choisit le moteur ; "
         "disasm(f) montre l'IR d'une fonction.\n"
         "compile(\"s.aura\") analyse en mode strict et affiche le rapport ; "
         "compile(\"s.aura\", \"s.auc\") ecrit un fichier compile que run(\"s.auc\") execute "
         "sans nouvelle analyse.\n"
         "Un .auc corrompu, ou dont le source a change, est refuse : recompilez.",
         "", "compile(\"calc.aura\", \"calc.auc\")\nrun(\"calc.auc\")", G, false},

        // --- Fonctions integrees ---
        {"help", "help([commande])", "Ouvre l'aide interactive des commandes",
         "Dans le terminal, ouvre le navigateur d'aide : liste des commandes a gauche, "
         "description et parametres a droite, recherche par nom. Hors terminal (script, "
         "service), rend la liste des commandes ou la fiche de celle demandee.",
         "commande?: nom ou debut de nom a rechercher (\"file.read\", \"user\")",
         "help(\"file\")", B, false},
        {"run", "run(fichier)", "Execute un script Aura Shell",
         "Lit le fichier et l'execute dans la session courante : les variables, fonctions "
         "et classes qu'il definit restent disponibles ensuite. Un script peut en lancer "
         "un autre (quatre niveaux au plus). Rend la valeur de sa derniere expression.",
         "fichier: chemin du script, relatif au repertoire courant (shell.cwd())",
         "run(\"/etc/aura/demarrage.aura\")", B, false},
        {"echo", "echo(valeur, ...)", "Affiche des valeurs dans le terminal",
         "Ecrit chaque argument, separe par une espace, puis un retour a la ligne. "
         "Alias : print.",
         "valeur...: textes, nombres, listes...", "echo(\"bonjour\", 42)", B, false},
        {"print", "print(valeur, ...)", "Affiche des valeurs (alias de echo)", "",
         "valeur...: textes, nombres, listes...", "print(system.uptime())", B, false},
        {"len", "len(valeur)", "Longueur d'un texte, d'une liste ou d'une table",
         "Alias : length, count.", "valeur: texte, liste ou table", "len(\"abc\")", B, false},
        {"count", "count(valeur)", "Nombre d'elements (pratique en fin de tube)", "",
         "valeur: liste, texte ou table", "device.list() | count", B, false},
        {"str", "str(valeur)", "Convertit une valeur en texte", "", "valeur: n'importe quelle valeur",
         "str(42) .. \" Mio\"", B, false},
        {"int", "int(valeur)", "Convertit un texte ou un booleen en entier",
         "Comme type d'annotation, int vaut int64 (voir help(\"types\")).",
         "valeur: texte (\"42\", \"0x2A\") ou booleen", "int(\"42\") + 1", B, false},
        {"type", "type(valeur)", "Nom du type d'une valeur", "",
         "valeur: n'importe quelle valeur", "type([1, 2])", B, false},
        {"range", "range(n)", "Liste des entiers de 0 a n - 1 (24 au plus)", "",
         "n: nombre d'elements", "for i in range(3) { echo(i) }", B, false},
        {"keys", "keys(table)", "Cles d'une table", "", "table: table associative",
         "keys({a: 1, b: 2})", B, false},
        {"values", "values(table)", "Valeurs d'une table", "", "table: table associative",
         "values({a: 1, b: 2})", B, false},
        {"has", "has(table, cle)", "Vrai si la table contient la cle", "",
         "table: table associative|cle: texte", "has({a: 1}, \"a\")", B, false},
        {"join", "join(liste [, separateur])", "Assemble les elements d'une liste en texte", "",
         "liste: liste a assembler|separateur?: texte insere entre deux elements",
         "join(directory.list(), \", \")", B, false},
        {"format", "format(modele, valeur, ...)", "Remplace chaque {} du modele par une valeur", "",
         "modele: texte contenant des {}|valeur...: valeurs inserees dans l'ordre",
         "format(\"{} sur {}\", 3, 4)", B, false},
        {"assert", "assert(condition)", "Interrompt la commande si la condition est fausse", "",
         "condition: expression evaluee", "assert(file.exists(\"/etc\"))", B, false},

        // --- Compilateur ---
        {"compile", "compile(source [, sortie.auc])", "Compile un script et affiche le rapport",
         "Analyse stricte (types connus, memoire, boucles, variables), IR optimise par fonction et "
         "desassemblage. Avec un second chemin, ecrit un fichier .auc que run() execute sans "
         "analyse ni compilation. Rend vrai si la compilation aboutit.",
         "source: script .aura|sortie?: fichier compile, finit par .auc",
         "compile(\"calc.aura\", \"calc.auc\")", B, false},
        {"disasm", "disasm(fonction)", "Desassemble les unites compilees d'une fonction",
         "Une unite par signature d'arguments (monomorphisation) ; indique la taille du code "
         "machine si le moteur natif l'a genere.", "fonction: fonction deja appelee ou definie",
         "fn carre(n: int) { return n * n }\ndisasm(carre)", B, false},
        {"engine", "engine([nom])", "Moteur d'execution : natif, bytecode ou arbre",
         "natif : code machine x86_64, aarch64 ou riscv64 (par defaut) ; bytecode : IR interprete ; "
         "arbre : interpreteur de reference. Rend le nom du moteur courant.",
         "nom?: natif, bytecode ou arbre", "engine(\"bytecode\")", B, false},
        {"int8", "int8(x) ... uint128(x), float8(x) ... float128(x)", "Conversions numeriques verifiees",
         "Types : int8, int16, int32, int (int64), int128, uint8 ... uint128, float8 (E5M2), "
         "float16, float32, float64, float128. Une conversion qui perd de l'information est refusee "
         "implicitement ; ecrite explicitement, elle est verifiee (valeur hors limites : erreur).",
         "x: nombre ou texte", "let octet: uint8 = 200\nint8(100) + int8(27)", B, false},
        {"refs", "refs(pointeur)", "Nombre de proprietaires d'un pointeur share", "",
         "pointeur: pointeur share", "refs(share new Point(1))", B, false},
        {"alive", "alive(pointeur)", "Vrai si la cible d'un pointeur weak existe encore", "",
         "pointeur: pointeur weak", "alive(w)", B, false},
        {"lock", "lock(pointeur)", "Pointeur share tire d'un weak, nil si la cible est detruite", "",
         "pointeur: pointeur weak", "let p = lock(w)", B, false},

        // --- Systeme ---
        {"system.info", "system.info()", "Nom, version et architecture du systeme", "", "",
         "system.info()", N, false},
        {"system.uptime", "system.uptime()", "Temps ecoule depuis le demarrage", "", "",
         "system.uptime()", N, false},
        {"system.cpu", "system.cpu()", "Processeurs et topologie", "", "", "system.cpu()", N, false},
        {"system.sleep", "system.sleep(ms)", "Attend une duree", "",
         "ms: duree en millisecondes", "system.sleep(500)", N, false},
        {"system.poweroff", "system.poweroff()", "Eteint la machine",
         "Demande le droit d'alimentation (mot de passe).", "", "system.poweroff()", N, true},
        {"system.reboot", "system.reboot()", "Redemarre la machine",
         "Demande le droit d'alimentation (mot de passe).", "", "system.reboot()", N, true},
        {"memory.info", "memory.info()", "Pages totales et libres, memoire disponible", "", "",
         "memory.info()", N, false},

        // --- Fichiers ---
        {"file.read", "file.read(chemin [, debut [, taille]])", "Lit le contenu d'un fichier",
         "Rend le texte lu. Lire la base des comptes demande le droit SystemFiles.",
         "chemin: fichier a lire|debut?: decalage en octets|taille?: nombre maximal d'octets",
         "file.read(\"/etc/aura/settings.json\")", N, false},
        {"file.write", "file.write(chemin, texte [, \"append\"])", "Ecrit un texte dans un fichier",
         "Remplace le contenu, ou l'ajoute a la fin avec \"append\". Ecrire sous /etc ou "
         "/dev demande un mot de passe.",
         "chemin: fichier a ecrire|texte: contenu|mode?: \"append\" pour ajouter a la fin",
         "file.write(\"/notes.txt\", \"bonjour\")", N, false},
        {"file.create", "file.create(chemin [, texte])", "Cree un fichier", "",
         "chemin: fichier a creer|texte?: contenu initial", "file.create(\"/vide.txt\")", N, false},
        {"file.info", "file.info(chemin)", "Taille, liens et type d'un fichier", "",
         "chemin: fichier ou repertoire", "file.info(\"/etc\")", N, false},
        {"file.size", "file.size(chemin)", "Taille d'un fichier en octets", "",
         "chemin: fichier", "file.size(\"/notes.txt\")", N, false},
        {"file.exists", "file.exists(chemin)", "Vrai si le fichier existe", "",
         "chemin: fichier", "file.exists(\"/notes.txt\")", N, false},
        {"file.remove", "file.remove(chemin)", "Supprime un fichier",
         "Sous /etc ou /dev, un mot de passe est demande.", "chemin: fichier a supprimer",
         "file.remove(\"/notes.txt\")", N, false},
        {"directory.list", "directory.list([chemin])", "Entrees d'un repertoire (24 au plus)", "",
         "chemin?: repertoire, le repertoire courant par defaut", "directory.list(\"/etc\")", N, false},
        {"directory.create", "directory.create(chemin)", "Cree un repertoire",
         "Sous /etc ou /dev, un mot de passe est demande.", "chemin: repertoire a creer",
         "directory.create(\"/projets\")", N, false},
        {"directory.info", "directory.info([chemin])", "Chemin absolu et nombre d'entrees", "",
         "chemin?: repertoire, le repertoire courant par defaut", "directory.info(\"/\")", N, false},
        {"directory.exists", "directory.exists([chemin])", "Vrai si le repertoire existe", "",
         "chemin?: repertoire", "directory.exists(\"/etc\")", N, false},

        // --- Materiel ---
        {"device.list", "device.list()", "Peripheriques : nom, bus, classe, etat", "", "",
         "device.list()", N, false},
        {"device.count", "device.count()", "Nombre de peripheriques", "", "", "device.count()", N, false},
        {"device.info", "device.info(peripherique)", "Fiche d'un peripherique", "",
         "peripherique: identifiant numerique ou nom", "device.info(0)", N, false},
        {"device.get_id", "device.get_id(nom)", "Identifiant d'un peripherique", "",
         "nom: nom du peripherique", "device.get_id(\"console\")", N, false},
        {"device.get_name", "device.get_name(id)", "Nom d'un peripherique", "",
         "id: identifiant numerique", "device.get_name(0)", N, false},
        {"driver.list", "driver.list()", "Pilotes enregistres", "", "", "driver.list()", N, false},
        {"driver.count", "driver.count()", "Nombre de pilotes", "", "", "driver.count()", N, false},
        {"disk.list", "disk.list()", "Disques et partitions", "", "", "disk.list()", N, false},
        {"disk.info", "disk.info(disque)", "Fiche d'un disque", "",
         "disque: identifiant ou nom", "disk.info(0)", N, false},
        {"disk.get_name", "disk.get_name(disque)", "Nom d'un disque", "",
         "disque: identifiant", "disk.get_name(0)", N, false},
        {"display.info", "display.info()", "Sorties d'affichage et modes", "", "", "display.info()", N, false},
        {"display.width", "display.width()", "Largeur physique en pixels", "", "", "display.width()", N, false},
        {"display.height", "display.height()", "Hauteur physique en pixels", "", "", "display.height()", N, false},
        {"display.logical_width", "display.logical_width()", "Largeur de l'espace logique du bureau",
         "", "", "display.logical_width()", N, false},
        {"display.logical_height", "display.logical_height()", "Hauteur de l'espace logique du bureau",
         "", "", "display.logical_height()", N, false},
        {"display.mode", "display.mode(largeur, hauteur)", "Change la resolution",
         "Demande le droit SystemSettings (mot de passe). De 320x240 a 7680x4320.",
         "largeur: pixels|hauteur: pixels", "display.mode(1920, 1080)", N, true},
        {"mouse.get_position", "mouse.get_position()", "Position du pointeur", "", "",
         "mouse.get_position()", N, false},
        {"mouse.get_info", "mouse.get_info()", "Position, boutons et validite du pointeur",
         "Alias : mouse.get_state().", "", "mouse.get_info()", N, false},
        {"mouse.is_left_button_down", "mouse.is_left_button_down()", "Vrai si le bouton gauche est enfonce",
         "", "", "mouse.is_left_button_down()", N, false},
        {"mouse.is_right_button_down", "mouse.is_right_button_down()", "Vrai si le bouton droit est enfonce",
         "", "", "mouse.is_right_button_down()", N, false},
        {"mouse.is_middle_button_down", "mouse.is_middle_button_down()",
         "Vrai si le bouton du milieu est enfonce", "", "", "mouse.is_middle_button_down()", N, false},

        // --- Taches, services, applications ---
        {"task.list", "task.list()", "Processus : pid, nom, etat", "", "", "task.list()", N, false},
        {"task.count", "task.count()", "Nombre de processus", "", "", "task.count()", N, false},
        {"task.info", "task.info([processus])", "Fiche d'un processus", "",
         "processus?: pid ou nom, le shell par defaut", "task.info(\"shell\")", N, false},
        {"task.kill", "task.kill(processus)", "Demande l'arret d'un processus",
         "Demande le droit ManageProcesses (mot de passe).", "processus: pid ou nom",
         "task.kill(12)", N, true},
        {"service.list", "service.list()", "Unites et leur etat", "", "", "service.list()", N, false},
        {"service.status", "service.status(unite)", "Etat detaille d'une unite", "",
         "unite: nom de l'unite", "service.status(\"display\")", N, false},
        {"service.start", "service.start(unite)", "Demarre une unite",
         "Demande le droit ManageServices (mot de passe).", "unite: nom de l'unite",
         "service.start(\"device\")", N, true},
        {"service.stop", "service.stop(unite)", "Arrete une unite",
         "Demande le droit ManageServices (mot de passe).", "unite: nom de l'unite",
         "service.stop(\"device\")", N, true},
        {"service.restart", "service.restart(unite)", "Redemarre une unite",
         "Demande le droit ManageServices (mot de passe).", "unite: nom de l'unite",
         "service.restart(\"device\")", N, true},
        {"service.reload", "service.reload()", "Relit les fichiers d'unites",
         "Demande le droit ManageServices (mot de passe).", "", "service.reload()", N, true},
        {"service.journal", "service.journal()", "Dernieres lignes du journal des services", "", "",
         "service.journal()", N, false},
        {"app.list", "app.list()", "Applications installees", "", "", "app.list()", N, false},
        {"app.count", "app.count()", "Nombre d'applications", "", "", "app.count()", N, false},
        {"app.info", "app.info(id)", "Fiche d'une application", "", "id: identifiant (\"editor\")",
         "app.info(\"editor\")", N, false},
        {"app.launch", "app.launch(id [, argument])", "Lance une application", "",
         "id: identifiant de l'application|argument?: transmis au lancement (fichier...)",
         "app.launch(\"editor\", \"/notes.txt\")", N, false},

        // --- Utilisateurs ---
        {"user.whoami", "user.whoami()", "Utilisateur de la session", "Alias : user.get_name().", "",
         "user.whoami()", N, false},
        {"user.get_id", "user.get_id()", "Rang du compte de la session", "", "", "user.get_id()", N, false},
        {"user.list", "user.list()", "Comptes du systeme", "Alias : user.list_name().", "",
         "user.list()", N, false},
        {"user.info", "user.info([nom])", "Fiche d'un compte : nom affiche, role, etat", "",
         "nom?: identifiant du compte, la session par defaut", "user.info()", N, false},
        {"user.passwd", "user.passwd([nom])", "Change un mot de passe",
         "Demande l'ancien mot de passe, ou un droit d'administration pour un autre compte.",
         "nom?: identifiant du compte, la session par defaut", "user.passwd()", N, false},
        {"user.add", "user.add(nom, affiche [, role])", "Cree un compte",
         "Demande un droit d'administration (mot de passe).",
         "nom: identifiant|affiche: nom affiche|role?: admin, coadmin, standard ou limited",
         "user.add(\"alice\", \"Alice\", \"standard\")", N, true},
        {"user.remove", "user.remove(nom)", "Supprime un compte",
         "Demande un droit d'administration (mot de passe).", "nom: identifiant",
         "user.remove(\"alice\")", N, true},
        {"user.role", "user.role(nom, role)", "Change le role d'un compte",
         "Demande un droit d'administration (mot de passe).",
         "nom: identifiant|role: admin, coadmin, standard ou limited", "user.role(\"alice\", \"limited\")",
         N, true},
        {"user.rename", "user.rename(nom, affiche)", "Change le nom affiche d'un compte", "",
         "nom: identifiant|affiche: nouveau nom affiche", "user.rename(\"alice\", \"Alice M.\")", N, false},
        {"user.revoke", "user.revoke()", "Oublie l'autorisation en cache (5 minutes)", "", "",
         "user.revoke()", N, false},

        // --- Shell et historique ---
        {"shell.cwd", "shell.cwd()", "Repertoire courant", "", "", "shell.cwd()", N, false},
        {"shell.goto", "shell.goto(chemin)", "Change de repertoire courant", "",
         "chemin: repertoire, absolu ou relatif", "shell.goto(\"/etc\")", N, false},
        {"shell.clear", "shell.clear()", "Efface le terminal", "", "", "shell.clear()", N, false},
        {"shell.reset", "shell.reset()", "Oublie variables, fonctions et classes", "", "",
         "shell.reset()", N, false},
        {"shell.exit", "shell.exit()", "Demande la fin de la session", "", "", "shell.exit()", N, false},
        {"shell.history", "shell.history()", "Commandes saisies (alias de history.list)", "", "",
         "shell.history()", N, false},
        {"history.list", "history.list([n])", "Commandes saisies dans les terminaux, numerotees",
         "Les numeros servent a history.remove(). Sans argument, toutes les commandes.",
         "n?: nombre de commandes recentes a montrer", "history.list(10)", N, false},
        {"history.count", "history.count()", "Nombre de commandes dans l'historique", "", "",
         "history.count()", N, false},
        {"history.search", "history.search(texte)", "Commandes qui contiennent un texte", "",
         "texte: fragment recherche (casse ignoree)", "history.search(\"file\")", N, false},
        {"history.remove", "history.remove(numero)", "Supprime une commande de l'historique",
         "Le numero est celui affiche par history.list().", "numero: position, a partir de 1",
         "history.remove(3)", N, false},
        {"history.clear", "history.clear()", "Vide l'historique des commandes", "", "",
         "history.clear()", N, false},
        {"history.export", "history.export(chemin)", "Ecrit l'historique dans un fichier",
         "Une commande par ligne ; une commande sur plusieurs lignes garde ses retours a la "
         "ligne. Le fichier peut ensuite etre relance avec run(). Sous /etc, un mot de "
         "passe est demande.",
         "chemin: fichier a ecrire", "history.export(\"/historique.aura\")", N, false},

        // --- Date ---
        {"date.now", "date.now()", "Date et heure", "Alias : date.info().", "", "date.now()", N, false},
        {"date.year", "date.year()", "Annee", "", "", "date.year()", N, false},
        {"date.month", "date.month()", "Mois (1 a 12)", "", "", "date.month()", N, false},
        {"date.day", "date.day()", "Jour du mois", "", "", "date.day()", N, false},
        {"date.hour", "date.hour()", "Heure", "", "", "date.hour()", N, false},
        {"date.minute", "date.minute()", "Minute", "", "", "date.minute()", N, false},
        {"date.second", "date.second()", "Seconde", "", "", "date.second()", N, false},
        {"date.unix", "date.unix()", "Secondes depuis le 1er janvier 1970", "", "", "date.unix()", N, false},
        {"date.uptime", "date.uptime()", "Secondes depuis le demarrage", "", "", "date.uptime()", N, false},

        // --- Methodes des valeurs ---
        {"texte.length", "texte.length()", "Longueur en octets", "Alias : size().", "",
         "\"abc\".length()", T, false},
        {"texte.upper", "texte.upper()", "Copie en majuscules", "", "", "\"abc\".upper()", T, false},
        {"texte.lower", "texte.lower()", "Copie en minuscules", "", "", "\"ABC\".lower()", T, false},
        {"texte.trim", "texte.trim()", "Copie sans espaces en tete et en fin", "", "",
         "\"  a  \".trim()", T, false},
        {"texte.contains", "texte.contains(fragment)", "Vrai si le texte contient le fragment", "",
         "fragment: texte recherche", "\"bonjour\".contains(\"jour\")", T, false},
        {"texte.split", "texte.split(separateur)", "Decoupe le texte en liste", "",
         "separateur: texte qui separe les morceaux", "\"a,b,c\".split(\",\")", T, false},
        {"texte.sub", "texte.sub(debut [, fin])", "Extrait une partie du texte", "Alias : substring().",
         "debut: index du premier octet|fin?: index apres le dernier octet", "\"bonjour\".sub(3)", T, false},
        {"texte.str", "texte.str()", "Le texte lui-meme", "Alias : to_string().", "", "\"a\".str()", T, false},
        {"liste.length", "liste.length()", "Nombre d'elements", "Alias : size(), count().", "",
         "[1, 2].length()", L, false},
        {"liste.push", "liste.push(valeur)", "Ajoute un element a la fin", "Alias : add().",
         "valeur: element ajoute", "l.push(4)", L, false},
        {"liste.get", "liste.get(index)", "Element a un index", "Alias : at().",
         "index: position, a partir de 0", "l.get(0)", L, false},
        {"liste.first", "liste.first()", "Premier element", "", "", "l.first()", L, false},
        {"liste.last", "liste.last()", "Dernier element", "", "", "l.last()", L, false},
        {"liste.contains", "liste.contains(valeur)", "Vrai si la liste contient la valeur", "",
         "valeur: element recherche", "[1, 2].contains(2)", L, false},
        {"liste.join", "liste.join([separateur])", "Assemble les elements en texte", "",
         "separateur?: texte insere entre deux elements", "[1, 2].join(\"-\")", L, false},
        {"table.count", "table.count()", "Nombre d'entrees", "Alias : length(), size().", "",
         "t.count()", M, false},
        {"table.has", "table.has(cle)", "Vrai si la cle existe", "", "cle: texte", "t.has(\"a\")", M, false},
        {"table.keys", "table.keys()", "Liste des cles", "", "", "t.keys()", M, false},
        {"table.values", "table.values()", "Liste des valeurs", "", "", "t.values()", M, false},

        // --- Langage ---
        {"let", "let nom[: type] = valeur", "Declare une variable",
         "Synonyme : var. Le type est facultatif (voir help(\"types\")). `let x` sans valeur "
         "impose une affectation avant toute lecture.", "",
         "let total: int = 0", K, false},
        {"var", "var nom = valeur", "Declare une variable", "", "", "var n = 1", K, false},
        {"const", "const nom = valeur", "Declare une constante", "Une constante ne peut pas etre reassignee.",
         "", "const max = 10", K, false},
        {"fn", "fn nom<T>(a: type, ...) -> type { ... }", "Definit une fonction",
         "Synonyme : func. Types et parametres de template sont facultatifs (help(\"types\"), "
         "help(\"templates\")). `fn(x) { ... }` sans nom cree une fonction anonyme.", "",
         "fn double(n: int) -> int { return n * 2 }", K, false},
        {"return", "return valeur", "Rend une valeur depuis une fonction", "", "", "return n + 1", K, false},
        {"if", "if condition { ... } else { ... }", "Execution conditionnelle", "", "",
         "if x > 3 { echo(\"grand\") } else { echo(\"petit\") }", K, false},
        {"for", "for element in liste { ... }", "Parcourt une liste", "", "",
         "for n in range(3) { echo(n) }", K, false},
        {"while", "while condition { ... }", "Repete tant que la condition est vraie", "", "",
         "while i < 3 { i = i + 1 }", K, false},
        {"do", "do { ... } while condition", "Repete au moins une fois", "", "",
         "do { i = i - 1 } while i > 0", K, false},
        {"switch", "switch valeur { case a { ... } case b { ... } }", "Choix selon une valeur",
         "Pas de passage implicite d'un case au suivant.", "", "switch n { case 1 { \"un\" } case 2 { \"deux\" } }",
         K, false},
        {"break", "break", "Sort de la boucle courante", "", "", "break", K, false},
        {"continue", "continue", "Passe a l'iteration suivante", "", "", "continue", K, false},
        {"class", "class Nom<T> extends Parent { ... }", "Definit une classe",
         "Champs (`let x: int = 0`), methodes (`fn m() { ... }`), constructeur `init`, "
         "destructeur `drop` (pointeurs RAII), `static`, `abstract`, heritage avec `extends` et "
         "`super`. Parametres de template facultatifs (help(\"templates\")).", "",
         "class Point { let x = 0 fn init(v) { this.x = v } }", K, false},
        {"new", "new Classe<types>(arguments)", "Cree une instance",
         "Les arguments de template se donnent apres le nom : new Boite<int>().", "",
         "let p = new Point(3)", K, false},
        {"this", "this.champ", "L'objet courant, dans une methode", "", "", "fn init(v) { this.x = v }", K,
         false},
        {"super", "super.methode(arguments)", "Methode de la classe parente", "", "",
         "fn init() { super.init() }", K, false},
        {"static", "static fn nom() { ... }", "Membre de la classe et non de l'instance",
         "Synonyme : factory. Appel par la classe : Nom.methode().", "",
         "class Compteur { static fn zero() { return 0 } }", K, false},
        {"enum", "enum Nom { A, B = 5, C }", "Definit une enumeration",
         "Avec @text, les valeurs se comparent a leur nom (help(\"@text\")).", "",
         "enum Couleur { Rouge, Vert }", K, false},
        {"namespace", "namespace Nom { ... }", "Regroupe des definitions", "", "",
         "namespace Outils { fn f() { return 1 } }", K, false},
        {"is", "valeur is Classe", "Vrai si la valeur est une instance de la classe", "", "", "p is Point", K, false},
        {"own", "own valeur", "Pointeur unique, detruit avec sa variable (RAII)",
         "Sa copie est un emprunt ; `move` transfere la propriete ; `return p` la rend a l'appelant.",
         "", "let p = own new Point(1)", K, false},
        {"share", "share valeur", "Pointeur partage, detruit avec son dernier proprietaire", "", "",
         "let a = share new Point(1)\nlet b = a", K, false},
        {"weak", "weak p", "Pointeur faible : ne retient pas l'objet (voir lock, alive)", "", "",
         "let a = share new Point(1)\nlet w = weak a\nif alive(w) { echo(lock(w).x) }", K, false},
        {"ref", "ref p", "Emprunt : acces sans propriete, verifie a chaque usage", "", "", "let r = ref p", K, false},
        {"move", "move p", "Transfere la propriete ; p devient inutilisable", "", "", "let q = move p", K, false},
        {"drop", "drop p", "Libere tout de suite ; tout usage ulterieur est une erreur",
         "Une methode `fn drop()` d'une classe est son destructeur : elle s'execute quand le "
         "dernier proprietaire disparait.", "", "drop p", K, false},
        {"*", "*p", "Valeur pointee par un pointeur", "Voir help(\"pointeurs\").", "",
         "let p = own 5\n*p + 1", K, false},
        {"@text", "@text enum Nom { A, B }", "Associe chaque valeur d'un enum a son nom",
         "Attribut de declaration (`@nom` devant la declaration). Les valeurs s'affichent par leur "
         "nom, se comparent a un texte (`c == \"Rouge\"`) et `Nom.from(\"Rouge\")` rend la valeur "
         "ou nil.", "", "@text enum Couleur { Rouge, Vert }\nCouleur.Rouge == \"Rouge\"", K, false},
        {"and", "a and b", "Et logique (aussi &&)", "Autres operateurs : or (||), not (!), xor (^), "
         "concatenation (..), tube (|).", "", "x > 0 and x < 10", K, false},
        {"answer", "answer", "Resultat de la derniere commande",
         "Vaut la derniere valeur non nulle produite par une commande reussie, comme la touche "
         "Ans d'une calculatrice. Une affectation ou un appel sans resultat ne l'efface pas ; "
         "une commande en erreur non plus.", "", "6 * 7\nanswer + 1", K, false},

        // --- Types et concepts ---
        {"bool", "nom: bool", "Booleen : true ou false", "", "", "let ok: bool = true", Y, false},
        {"text", "nom: text", "Texte (UTF-8)", "Methodes : texte.upper, texte.split...", "",
         "let nom: text = \"Aura\"", Y, false},
        {"list", "nom: list", "Liste de valeurs", "Methodes : liste.push, liste.get...", "",
         "let l: list = [1, 2, 3]", Y, false},
        {"table", "nom: table", "Table associative", "Methodes : table.keys, table.has...", "",
         "let t: table = {a: 1}", Y, false},
        {"any", "nom: any", "N'importe quelle valeur",
         "Equivaut a ne pas annoter : la valeur est verifiee a l'execution.", "", "fn montrer(x: any) { echo(x) }",
         Y, false},
        {"uint", "nom: uint", "Entier non signe 64 bits (uint64)", "Voir help(\"nombres\").", "",
         "let n: uint = 7", Y, false},
        {"float", "nom: float", "Flottant 64 bits (float64)",
         "float(x) convertit ; voir help(\"nombres\") pour float8 a float128.", "", "let x: float = 1.5", Y,
         false},
        {"comparable", "<T: comparable>", "Concept : valeur ordonnable (nombre ou texte)",
         "Autorise <, <=, >, >= sur T.", "", "fn max<T: comparable>(a: T, b: T) -> T { if a > b { return a } return b }",
         Y, false},
        {"numeric", "<T: numeric>", "Concept : nombre (entier ou flottant)", "", "",
         "fn somme<T: numeric>(a: T, b: T) -> T { return a + b }", Y, false},
        {"equatable", "<T: equatable>", "Concept : valeur comparable par == et !=", "", "",
         "fn egal<T: equatable>(a: T, b: T) { return a == b }", Y, false},
        {"container", "<T: container>", "Concept : liste, table ou texte", "", "",
         "fn taille<T: container>(c: T) -> int { return count(c) }", Y, false},
        {"printable", "<T: printable>", "Concept : valeur affichable", "", "",
         "fn montrer<T: printable>(v: T) { echo(v) }", Y, false},
    };

    constexpr std::size_t COUNT = sizeof(COMMANDS) / sizeof(COMMANDS[0]);

    constexpr const char* KEYWORDS[] = {
        "let", "var", "const", "fn", "func", "class", "extends", "if", "else", "while",
        "do", "for", "in", "break", "continue", "switch", "case", "return", "new", "this",
        "super", "static", "factory", "export", "abstract", "enum", "namespace", "and",
        "or", "not", "xor", "is", "as", "implements", "true", "false", "nil", "answer",
        "own", "share", "weak", "ref", "move", "drop",
    };

    // Types d'annotation (BuiltinTypeKind et NumberKindFromName), puis concepts.
    constexpr const char* TYPE_NAMES[] = {
        "int", "uint", "float", "bool", "text", "list", "table", "fn", "nil", "any",
        "int8", "int16", "int32", "int64", "int128", "uint8", "uint16", "uint32", "uint64",
        "uint128", "float8", "float16", "float32", "float64", "float128",
        "i8", "i16", "i32", "i64", "i128", "u8", "u16", "u32", "u64", "u128",
        "f8", "f16", "f32", "f64", "f128",
    };

    constexpr const char* CONCEPT_NAMES[] = {
        "comparable", "numeric", "equatable", "container", "printable",
    };

    constexpr const char* ATTRIBUTE_NAMES[] = {"text"};

    constexpr const char* BUILTIN_NAMES[] = {
        "echo", "print", "count", "len", "length", "str", "int", "type", "range", "help",
        "assert", "keys", "values", "has", "join", "format", "run", "refs", "alive", "lock",
        "compile", "disasm", "engine", "int8", "int16", "int32", "int64", "int128", "uint8",
        "uint16", "uint32", "uint64", "uint128", "float8", "float16", "float32", "float64",
        "float128",
    };

    constexpr const char* NAMESPACE_NAMES[] = {
        "system", "memory", "file", "directory", "device", "driver", "disk", "task",
        "user", "shell", "mouse", "date", "service", "app", "display", "history",
    };

    struct GroupEntry {
        const char* group;
        const char* title;
    };

    constexpr GroupEntry GROUPS[] = {
        {"system", "Systeme"},       {"memory", "Systeme"},      {"file", "Fichiers"},
        {"directory", "Fichiers"},   {"device", "Materiel"},     {"driver", "Materiel"},
        {"disk", "Materiel"},        {"display", "Affichage"},   {"mouse", "Souris"},
        {"task", "Processus"},       {"service", "Services"},    {"app", "Applications"},
        {"user", "Utilisateurs"},    {"shell", "Shell"},         {"history", "Historique"},
        {"date", "Date et heure"},   {"texte", "Methodes de texte"},
        {"liste", "Methodes de liste"}, {"table", "Methodes de table"},
    };

    [[nodiscard]] char Lower(char character) {
        return character >= 'A' && character <= 'Z' ? static_cast<char>(character + 32) : character;
    }

    /// Position de `needle` dans `haystack`, casse ignoree ; -1 si absent.
    [[nodiscard]] long FindFolded(StringView haystack, StringView needle) {
        if (needle.Empty()) return 0;
        if (needle.Size() > haystack.Size()) return -1;
        for (std::size_t start = 0; start + needle.Size() <= haystack.Size(); ++start) {
            bool match = true;
            for (std::size_t index = 0; index < needle.Size(); ++index) {
                if (Lower(haystack[start + index]) != Lower(needle[index])) {
                    match = false;
                    break;
                }
            }
            if (match) return static_cast<long>(start);
        }
        return -1;
    }

    /// Ecrit `text` en indentant chaque ligne apres la premiere de `indent`.
    void AppendIndented(aura::kernel::lib::Text& output, StringView text, StringView indent) {
        std::size_t start = 0;
        for (std::size_t index = 0; index <= text.Size(); ++index) {
            if (index < text.Size() && text[index] != '\n') continue;
            if (start != 0) output.Append(indent);
            output.Append(text.Sub(start, index - start));
            if (index < text.Size()) output.Append('\n');
            start = index + 1;
        }
    }

    template <std::size_t Count>
    [[nodiscard]] bool Contains(const char* const (&words)[Count], StringView word) {
        for (const char* entry : words) {
            if (StringView{entry} == word) return true;
        }
        return false;
    }

} /* namespace */

StringView CommandInfo::Member() const {
    const StringView full{name};
    for (std::size_t index = full.Size(); index > 0; --index) {
        if (full[index - 1] == '.') return full.Sub(index, full.Size() - index);
    }
    return full;
}

StringView CommandInfo::Group() const {
    const StringView full{name};
    for (std::size_t index = 0; index < full.Size(); ++index) {
        if (full[index] == '.') return full.Sub(0, index);
    }
    return StringView{};
}

std::size_t CommandCount() { return COUNT; }

const CommandInfo& CommandAt(std::size_t index) {
    return COMMANDS[index < COUNT ? index : COUNT - 1];
}

const CommandInfo* FindCommand(StringView name) {
    for (const CommandInfo& info : COMMANDS) {
        if (StringView{info.name} == name) return &info;
    }
    return nullptr;
}

bool NextParameter(const CommandInfo& info, std::size_t& cursor, CommandParameter& parameter) {
    const StringView all{info.parameters != nullptr ? info.parameters : ""};
    if (cursor >= all.Size()) return false;
    std::size_t end = cursor;
    while (end < all.Size() && all[end] != '|') ++end;
    const StringView item = all.Sub(cursor, end - cursor);
    cursor = end < all.Size() ? end + 1 : end;

    std::size_t colon = 0;
    while (colon < item.Size() && item[colon] != ':') ++colon;
    StringView name = item.Sub(0, colon);
    StringView description = colon < item.Size() ? item.Sub(colon + 1, item.Size() - colon - 1)
                                                  : StringView{};
    while (!description.Empty() && description[0] == ' ') description = description.Sub(1, description.Size() - 1);
    parameter.optional = false;
    if (!name.Empty() && name[name.Size() - 1] == '?') {
        parameter.optional = true;
        name = name.Sub(0, name.Size() - 1);
    }
    parameter.name = name;
    parameter.description = description;
    return true;
}

StringView GroupTitle(const CommandInfo& info) {
    switch (info.kind) {
    case CommandKind::Builtin: return StringView{"Fonctions integrees"};
    case CommandKind::Keyword: return StringView{"Langage"};
    case CommandKind::Type: return StringView{"Types et concepts"};
    case CommandKind::Guide: return StringView{"Guides du langage"};
    default: break;
    }
    const StringView group = info.Group();
    for (const GroupEntry& entry : GROUPS) {
        if (StringView{entry.group} == group) return StringView{entry.title};
    }
    return group;
}

bool IsKeyword(StringView word) { return Contains(KEYWORDS, word); }

bool IsLiteralKeyword(StringView word) {
    return word == StringView{"true"} || word == StringView{"false"} || word == StringView{"nil"} ||
           word == StringView{"answer"};
}

bool IsBuiltinName(StringView word) { return Contains(BUILTIN_NAMES, word); }

bool IsNamespaceName(StringView word) { return Contains(NAMESPACE_NAMES, word); }

bool IsTypeName(StringView word) { return Contains(TYPE_NAMES, word); }

bool IsConceptName(StringView word) { return Contains(CONCEPT_NAMES, word); }

bool IsAttributeName(StringView word) { return Contains(ATTRIBUTE_NAMES, word); }

std::size_t TypeNameCount() {
    return sizeof(TYPE_NAMES) / sizeof(TYPE_NAMES[0]) + sizeof(CONCEPT_NAMES) / sizeof(CONCEPT_NAMES[0]);
}

StringView TypeNameAt(std::size_t index) {
    constexpr std::size_t TYPES = sizeof(TYPE_NAMES) / sizeof(TYPE_NAMES[0]);
    if (index < TYPES) return StringView{TYPE_NAMES[index]};
    index -= TYPES;
    return index < sizeof(CONCEPT_NAMES) / sizeof(CONCEPT_NAMES[0]) ? StringView{CONCEPT_NAMES[index]}
                                                                  : StringView{};
}

std::size_t AttributeCount() { return sizeof(ATTRIBUTE_NAMES) / sizeof(ATTRIBUTE_NAMES[0]); }

StringView AttributeAt(std::size_t index) {
    return index < AttributeCount() ? StringView{ATTRIBUTE_NAMES[index]} : StringView{};
}

bool IsHelpTopic(StringView word) {
    if (word.Empty()) return false;
    if (word[0] == '@') return IsAttributeName(word.Sub(1, word.Size() - 1));
    if (IsKeyword(word) || IsTypeName(word) || IsConceptName(word)) return true;
    const CommandInfo* info = FindCommand(word);
    return info != nullptr && (info->kind == CommandKind::Guide || info->kind == CommandKind::Type ||
                               info->kind == CommandKind::Keyword);
}

int MatchCommand(const CommandInfo& info, StringView query) {
    if (query.Empty()) return 3;
    const StringView name{info.name};
    const long in_name = FindFolded(name, query);
    if (in_name == 0) return 3;
    // « read » trouve file.read en tete de membre, comme un nom.
    if (in_name > 0 && name[static_cast<std::size_t>(in_name) - 1] == '.') return 3;
    if (in_name > 0) return 2;
    if (FindFolded(StringView{info.summary}, query) >= 0) return 1;
    return 0;
}

void DescribeCommand(const CommandInfo& info, aura::kernel::lib::Text& output) {
    output.Append(info.signature);
    output.Append('\n');
    output.Append("  ");
    output.Append(info.summary);
    output.Append('\n');
    if (info.details != nullptr && info.details[0] != '\0') {
        output.Append("  ");
        AppendIndented(output, StringView{info.details}, StringView{"  "});
        output.Append('\n');
    }
    std::size_t cursor = 0;
    CommandParameter parameter;
    bool first = true;
    while (NextParameter(info, cursor, parameter)) {
        if (first) {
            output.Append("Parametres :\n");
            first = false;
        }
        output.Append("  ");
        output.Append(parameter.name);
        if (parameter.optional) output.Append(" (facultatif)");
        output.Append(" : ");
        output.Append(parameter.description);
        output.Append('\n');
    }
    if (info.requires_auth) output.Append("Protegee : mot de passe demande\n");
    if (info.example != nullptr && info.example[0] != '\0') {
        output.Append("Exemple : ");
        AppendIndented(output, StringView{info.example}, StringView{"          "});
        output.Append('\n');
    }
}

void DescribeCatalog(StringView query, aura::kernel::lib::Text& output) {
    // Une commande exacte : sa fiche complete.
    if (const CommandInfo* exact = FindCommand(query)) {
        DescribeCommand(*exact, output);
        return;
    }
    StringView previous_group;
    std::size_t shown = 0;
    if (query.Empty()) {
        // Sans filtre, une ligne par groupe : la liste complete tient ainsi
        // dans une reponse, et help("nom") donne le detail.
        output.Append("Commandes Aura Shell (help(\"nom\") pour le detail)\n");
        std::size_t column = 0;
        for (const CommandInfo& info : COMMANDS) {
            const StringView title = GroupTitle(info);
            if (!(title == previous_group)) {
                if (!previous_group.Empty()) output.Append('\n');
                output.Append(title);
                output.Append(" :\n ");
                previous_group = title;
                column = 1;
            }
            const StringView name = info.kind == CommandKind::Native || info.kind == CommandKind::Builtin ||
                                            info.kind == CommandKind::Keyword
                                        ? StringView{info.name}
                                        : info.Member();
            if (column + name.Size() + 1 > 78) {
                output.Append("\n ");
                column = 1;
            }
            output.Append(' ');
            output.Append(name);
            column += name.Size() + 1;
        }
        output.Append("\nGuides : help(\"syntaxe\"), help(\"types\"), help(\"templates\"), "
                      "help(\"pointeurs\")...\n");
        return;
    }
    for (const CommandInfo& info : COMMANDS) {
        if (MatchCommand(info, query) < 2) continue;
        const StringView title = GroupTitle(info);
        if (!(title == previous_group)) {
            output.Append(title);
            output.Append('\n');
            previous_group = title;
        }
        output.Append("  ");
        output.AppendPadded(StringView{info.signature}, 34);
        output.Append(' ');
        output.Append(info.summary);
        output.Append('\n');
        ++shown;
    }
    if (shown == 0) {
        output.Append("aucune commande ne correspond a « ");
        output.Append(query);
        output.Append(" »\n");
    }
}

} /* namespace aura::shell */
