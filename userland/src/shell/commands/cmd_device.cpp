// file: userland/src/shell/cmd_device.hpp
#include "shell/register_command.hpp"

// Renvoyer l'id d'un périphérique dont on précise le nom
// device.get_id(name)

// Afficher le nom d'un périphérique dont on précise l'id
// device.get_name(id)

// Renvoyer les informations d'un périphérique dont on précise l'id ou le nom
// device.info(id|name) -> {String}
// device.info(id|name).joint('\n') -> string

// Lister tout les périphériques connectés
// device.list() -> {string}
// device.list().join('\n') -> string