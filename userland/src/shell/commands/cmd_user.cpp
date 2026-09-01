#include "shell/register_command.hpp"

// Renvoyer le nom d'un utilisateur dont on précise le nom ou de l'utilisateur actuel
// user.get_id(optional<name>) -> integer

// Renvoyer l'id d'un utilisateur dont on précise l'id ou de l'utilisateur actuel
// user.get_name(optional<id:integer>) -> string

// Renvoyer les informations d'un utilisateur ou de l'utilisateur actuel
// user.get_info(optional<list{id:integer|name:string}>) -> UserInfo
// user.get_info(...).to_string() -> String

// Renvoyer la liste de tous les utilisateurs
// user.list() -> {UserInfo}
// user.list().to_string() -> {String}

// Renvoyer la liste des noms de tous les utilisateurs
// user.list_name() -> {string}