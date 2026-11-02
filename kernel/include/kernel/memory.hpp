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
#include <new>   // std::align_val_t, et le placement new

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

// Surcharges alignees, employees par le compilateur des qu'un type demande plus
// que l'alignement fondamental.
void* operator new(std::size_t size, std::align_val_t alignment);
void* operator new[](std::size_t size, std::align_val_t alignment);

void operator delete(void* pointer) noexcept;
void operator delete[](void* pointer) noexcept;

// Depuis C++14, le compilateur privilegie la forme dimensionnee : sans elle,
// l'editeur de liens reclame le symbole correspondant.
void operator delete(void* pointer, std::size_t size) noexcept;
void operator delete[](void* pointer, std::size_t size) noexcept;

void operator delete(void* pointer, std::align_val_t alignment) noexcept;
void operator delete[](void* pointer, std::align_val_t alignment) noexcept;

// Forme à la fois dimensionnee et alignee : c'est celle que le compilateur emet
// pour detruire un objet sur-aligne dont il connait la taille. L'oublier ne se
// voit qu'a l'edition de liens, et seulement si un tel type est employe.
void operator delete(void* pointer, std::size_t size,
                     std::align_val_t alignment) noexcept;
void operator delete[](void* pointer, std::size_t size,
                       std::align_val_t alignment) noexcept;

// ====================================================================
// PLACEMENT NEW
// ====================================================================
// Fourni par <new>, inclus en tete de ce fichier : le definir ici aussi le
// dupliquerait dans toute unite incluant les deux en-tetes.
