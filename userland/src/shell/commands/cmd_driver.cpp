#include "shell/register_command.hpp"

// Renvoyer les informations d'un ou plsieurs drivers
// driver.info(id|name|{id|name}) -> {string}
// driver.info(id|name|{id|name}).joint('\n') -> string

// Renvoyer la liste des drivers disponibles
// driver.list() -> {string}
// driver.list().joint('\n') -> string