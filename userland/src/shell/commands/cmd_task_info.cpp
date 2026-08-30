#include "shell/register_command.hpp"

// Renvoyer les informations d'une ou plusieurs tâches
// task.info(optional<list{id:integer|name:string}>) -> string
// task.info(optional<list{id:integer|name:string}>).split("\n") -> {string}