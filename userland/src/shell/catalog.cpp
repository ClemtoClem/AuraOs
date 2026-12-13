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

    // Ordre d'affichage : fonctions integrees, namespaces systeme, methodes
    // des valeurs, puis le langage. Dans un groupe, l'ordre est celui d'usage.
    constexpr CommandInfo COMMANDS[] = {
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
        {"int", "int(valeur)", "Convertit un texte ou un booleen en entier", "",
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
        {"let", "let nom = valeur", "Declare une variable", "Synonyme : var.", "",
         "let total = 0", K, false},
        {"var", "var nom = valeur", "Declare une variable", "", "", "var n = 1", K, false},
        {"const", "const nom = valeur", "Declare une constante", "Une constante ne peut pas etre reassignee.",
         "", "const max = 10", K, false},
        {"fn", "fn nom(parametres) { ... }", "Definit une fonction",
         "Synonyme : func. `fn(x) { ... }` sans nom cree une fonction anonyme.", "",
         "fn double(n) { return n * 2 }", K, false},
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
        {"class", "class Nom extends Parent { ... }", "Definit une classe",
         "Champs (`let x = 0`), methodes (`fn m() { ... }`), constructeur `init`, `static`, "
         "`abstract`, heritage avec `extends` et `super`.", "",
         "class Point { let x = 0 fn init(v) { this.x = v } }", K, false},
        {"new", "new Classe(arguments)", "Cree une instance", "", "", "let p = new Point(3)", K, false},
        {"enum", "enum Nom { A, B = 5, C }", "Definit une enumeration", "", "", "enum Couleur { Rouge, Vert }", K, false},
        {"namespace", "namespace Nom { ... }", "Regroupe des definitions", "", "",
         "namespace Outils { fn f() { return 1 } }", K, false},
        {"is", "valeur is Classe", "Vrai si la valeur est une instance de la classe", "", "", "p is Point", K, false},
        {"and", "a and b", "Et logique (aussi &&)", "Autres operateurs : or (||), not (!), xor (^), "
         "concatenation (..), tube (|).", "", "x > 0 and x < 10", K, false},
        {"answer", "answer", "Resultat de la derniere commande",
         "Vaut la derniere valeur non nulle produite par une commande reussie, comme la touche "
         "Ans d'une calculatrice. Une affectation ou un appel sans resultat ne l'efface pas ; "
         "une commande en erreur non plus.", "", "6 * 7\nanswer + 1", K, false},
    };

    constexpr std::size_t COUNT = sizeof(COMMANDS) / sizeof(COMMANDS[0]);

    constexpr const char* KEYWORDS[] = {
        "let", "var", "const", "fn", "func", "class", "extends", "if", "else", "while",
        "do", "for", "in", "break", "continue", "switch", "case", "return", "new", "this",
        "super", "static", "factory", "export", "abstract", "enum", "namespace", "and",
        "or", "not", "xor", "is", "as", "implements", "true", "false", "nil", "answer",
    };

    constexpr const char* BUILTIN_NAMES[] = {
        "echo", "print", "count", "len", "length", "str", "int", "type", "range", "help",
        "assert", "keys", "values", "has", "join", "format", "run",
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
        output.Append(info.details);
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
        output.Append(info.example);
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
        output.Append('\n');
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
