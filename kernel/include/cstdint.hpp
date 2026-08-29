#pragma once

/**
 * @brief Remplacant bare-metal de <cstdint>.
 *
 * La libstdc++ de l'hote n'est pas utilisable en cross-compilation (elle est
 * generee pour l'architecture de la machine de build). On se contente donc du
 * <stdint.h> *freestanding* fourni par le compilateur lui-meme, que l'on
 * reexporte dans le namespace std pour rester compatible avec la syntaxe
 * standard `std::uint32_t`.
 */

#include <stdint.h>
#include <stddef.h>

namespace std {

using ::int8_t;
using ::int16_t;
using ::int32_t;
using ::int64_t;

using ::uint8_t;
using ::uint16_t;
using ::uint32_t;
using ::uint64_t;

using ::int_least8_t;
using ::int_least16_t;
using ::int_least32_t;
using ::int_least64_t;

using ::uint_least8_t;
using ::uint_least16_t;
using ::uint_least32_t;
using ::uint_least64_t;

using ::int_fast8_t;
using ::int_fast16_t;
using ::int_fast32_t;
using ::int_fast64_t;

using ::uint_fast8_t;
using ::uint_fast16_t;
using ::uint_fast32_t;
using ::uint_fast64_t;

using ::intptr_t;
using ::uintptr_t;
using ::intmax_t;
using ::uintmax_t;

using ::size_t;

} /* namespace std */
