#include "shell/register_command.hpp"

// Créer un ou plusieurs répertoire en cascade et retourne true si tout les répertoires sont créer sinon retourne false
// directory.create(directory_path)
// exemple: directory.create("./src/lib/std") -> créer les répertoire manquant

// Afficher les informations d'un répertoire ou du répertoire de travail courant
// directory.info(optional<directory_path|{directories_path}>) -> {string}
// directory.info(optional<directory_path|{directories_path}>).join('\n') -> string

// Lister le contenu d'un répertoire ou du répertoire courant
// directory.list(optional<path:string>) -> {string}
// directory.list(optional<path:string>).join('\n') -> string