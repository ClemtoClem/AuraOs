#include "shell/register_command.hpp"

// Renvoyer les informations d'un ou plusieurs disk ou du disk utilisé en ce moment
// disk.info(optional<id|name|{id|name}>) -> {string}
// disk.info(optional<id|name|{id|name}>).join('\n') -> string

// Renvoyer la liste de tous les disks
// disk.list() -> {string}
// disk.list().joint('\n') -> string

// Renvoyer le nom d'un disque don on préscise l'id ou du disque du répertoire courant
// disk.get_name(id) -> string