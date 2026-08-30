#include "shell/register_command.hpp"

// Renvoyer les informations d'un ou plusieurs disk ou du disk utilisé en ce moment
// disk.info(optional<id|name|{id|name}>) -> {string}
// disk.info(optional<id|name|{id|name}>).join('\n') -> string