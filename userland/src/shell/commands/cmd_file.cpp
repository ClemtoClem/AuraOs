#include "shell/register_command.hpp"

// Créer un fichier dans le répertoire courant, retourne true si le fichier a été crée sinon false
// file.create(file_name:string, optional<content:string>) -> bool

// Renvoyer la taille d'un ou plusieurs fichiers
// file_get_size(file_path|{files_paths}) -> {integer}

// Afficher les informations d'un ou plusieurs fichiers
// file.info(file_path|{files_path}) -> {string}
// file.info(file_path|{files_path}).join() -> string

// Lire le contenu d'un fichier (s'affiche dans le terminal ou est réccupéré par une autre commande)
// file.read(file_path, optional<offset>, optional<size>) -> string

// Ecrire dans un ficher, créer le ficheir s'il n'existe pas, retoure true si l'écriture à fonctionnée sinon false
// file.write(file_path, string, optional<"write"|"append"|"insert">, optional<insert position>) -> bool