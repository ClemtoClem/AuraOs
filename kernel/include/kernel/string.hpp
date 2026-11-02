#pragma once

/**
 * @brief Primitives memoire et chaines minimales du noyau.
 *
 * Ces symboles ne sont pas un confort : GCC et Clang emettent des appels a
 * `memset`, `memcpy`, `memmove` et `memcmp` meme en `-ffreestanding` (par
 * exemple pour initialiser une structure locale). Il est donc obligatoire de
 * les fournir, avec l'edition de liens C.
 */

#include <cstddef>
#include <cstdint>

extern "C" {

std::size_t strlen(const char* text);
int         strcmp(const char* left, const char* right);
int         strncmp(const char* left, const char* right, std::size_t count);
char*       strcpy(char* destination, const char* source);

} /* extern "C" */
