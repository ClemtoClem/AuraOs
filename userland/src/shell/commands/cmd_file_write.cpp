#include "shell/register_command.hpp"

// Ecrire dans un ficher, créer le ficheir s'il n'existe pas, retoure true si l'écriture à fonctionnée sinon false
// file.write(file_path, string, optional<"write"|"append"|"insert">, optional<insert position>) -> bool