#pragma once

/**
 * @brief Primitives allocation memoire
 *
 * Ces symboles ne sont pas un confort : GCC et Clang emettent des appels a
 * `memset`, `memcpy`, `memmove` et `memcmp` meme en `-ffreestanding` (par
 * exemple pour initialiser une structure locale). Il est donc obligatoire de
 * les fournir, avec l'edition de liens C.
 */

#include <cstddef>
#include <cstdint>

extern "C" {

void*  memset(void* destination, int value, std::size_t count);
void*  memcpy(void* destination, const void* source, std::size_t count);
void*  memmove(void* destination, const void* source, std::size_t count);
int    memcmp(const void* left, const void* right, std::size_t count);

void* malloc(std::size_t size);
void free(void* ptr);

} /* extern "C" */

// ====================================================================
// OPERATEURS new / delete
// ====================================================================
// Seules les *declarations* figurent ici : definir ces operateurs dans un
// en-tete les dupliquerait dans chaque unite de compilation et l'edition de
// liens echouerait sur des symboles multiplement definis. Les definitions se
// trouvent dans kernel/src/core/memory.cpp.

void* operator new(std::size_t size);
void* operator new[](std::size_t size);

void operator delete(void* pointer) noexcept;
void operator delete[](void* pointer) noexcept;

// Depuis C++14, le compilateur privilegie la forme dimensionnee : sans elle,
// l'editeur de liens reclame le symbole correspondant.
void operator delete(void* pointer, std::size_t size) noexcept;
void operator delete[](void* pointer, std::size_t size) noexcept;

// ====================================================================
// PLACEMENT NEW
// ====================================================================
// Fourni par <new>, le remplacant freestanding du projet : le definir ici aussi
// le dupliquerait dans toute unite incluant les deux en-tetes.

#include <new>
