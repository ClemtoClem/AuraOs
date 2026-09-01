#include "shell/register_command.hpp"

// Renvoyer les informations d'une ou plusieurs tâches
// task.info(optional<list{id:integer|name:string}>) -> string
// task.info(optional<list{id:integer|name:string}>).split("\n") -> {string}

// Tuer une tâche dont on précise l'id ou le nom
// task.kill(id:integer|name:string) -> futur<bool>

// Renvoyer la liste des commandes
// task.list() -> {string}

// Ouvrir un gestionnaire de tâche dynamique
// task.manager() => new task