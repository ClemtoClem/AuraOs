#include "kernel/memory.hpp"

extern "C" {

void* memset(void* destination, int value, std::size_t count) {
    auto* bytes = static_cast<std::uint8_t*>(destination);
    const auto pattern = static_cast<std::uint8_t>(value);

    // Remplissage mot a mot une fois l'alignement naturel atteint : sur les
    // grandes zones (tables de pages, bitmaps) le gain est significatif.
    while (count > 0 && (reinterpret_cast<std::uintptr_t>(bytes) & 7u) != 0) {
        *bytes++ = pattern;
        --count;
    }

    std::uint64_t word = pattern;
    word |= word << 8;
    word |= word << 16;
    word |= word << 32;

    auto* words = reinterpret_cast<std::uint64_t*>(bytes);
    while (count >= 8) {
        *words++ = word;
        count -= 8;
    }

    bytes = reinterpret_cast<std::uint8_t*>(words);
    while (count-- > 0) {
        *bytes++ = pattern;
    }

    return destination;
}

void* memcpy(void* destination, const void* source, std::size_t count) {
    auto*       target = static_cast<std::uint8_t*>(destination);
    const auto* origin = static_cast<const std::uint8_t*>(source);

    // La copie par mots n'est tentee que si les deux pointeurs partagent le meme
    // alignement : sur AArch64, un acces non aligne a de la memoire de type
    // Device (cas avant l'activation de la MMU) leve une exception.
    const auto misalignment = reinterpret_cast<std::uintptr_t>(target) & 7u;
    if (misalignment == (reinterpret_cast<std::uintptr_t>(origin) & 7u)) {
        std::size_t lead = (8u - misalignment) & 7u;
        if (lead > count) {
            lead = count;
        }
        count -= lead;
        while (lead-- > 0) {
            *target++ = *origin++;
        }

        auto*       target_words = reinterpret_cast<std::uint64_t*>(target);
        const auto* origin_words = reinterpret_cast<const std::uint64_t*>(origin);
        while (count >= 8) {
            *target_words++ = *origin_words++;
            count -= 8;
        }

        target = reinterpret_cast<std::uint8_t*>(target_words);
        origin = reinterpret_cast<const std::uint8_t*>(origin_words);
    }

    while (count-- > 0) {
        *target++ = *origin++;
    }

    return destination;
}

void* memmove(void* destination, const void* source, std::size_t count) {
    auto*       target = static_cast<std::uint8_t*>(destination);
    const auto* origin = static_cast<const std::uint8_t*>(source);

    if (target == origin || count == 0) {
        return destination;
    }

    // Copie a rebours quand les zones se recouvrent par la gauche.
    if (target < origin) {
        while (count-- > 0) {
            *target++ = *origin++;
        }
    } else {
        target += count;
        origin += count;
        while (count-- > 0) {
            *--target = *--origin;
        }
    }

    return destination;
}

int memcmp(const void* left, const void* right, std::size_t count) {
    const auto* a = static_cast<const std::uint8_t*>(left);
    const auto* b = static_cast<const std::uint8_t*>(right);

    for (std::size_t index = 0; index < count; ++index) {
        if (a[index] != b[index]) {
            return static_cast<int>(a[index]) - static_cast<int>(b[index]);
        }
    }

    return 0;
}

// ====================================================================
// ALLOCATEUR DE DEMARRAGE
// ====================================================================
// En attendant un vrai tas (liste de blocs libres au-dessus du gestionnaire de
// memoire physique), on se contente d'un allocateur « bump » : il avance un
// curseur dans une reserve statique et ne recycle rien. C'est suffisant pour
// les quelques allocations faites pendant l'amorcage, et cela evite que
// `operator new` ne renvoie silencieusement nullptr.

void* malloc(std::size_t size) {
    // Reserve taillee pour l'amorcage uniquement (voir commentaire ci-dessus).
    constexpr std::size_t HEAP_SIZE = 256 * 1024;
    constexpr std::size_t ALIGNMENT = 16;

    alignas(ALIGNMENT) static std::uint8_t heap[HEAP_SIZE];
    static std::size_t used = 0;

    if (size == 0) {
        size = 1;
    }
    size = (size + ALIGNMENT - 1) & ~(ALIGNMENT - 1);

    if (size > HEAP_SIZE - used) {
        return nullptr;
    }

    void* block = &heap[used];
    used += size;
    return block;
}

void free(void* pointer) {
    // L'allocateur « bump » ne sait pas rendre la memoire : la liberation est
    // volontairement sans effet tant que le tas definitif n'existe pas.
    (void)pointer;
}

} /* extern "C" */

// ====================================================================
// OPERATEURS new / delete
// ====================================================================

void* operator new(std::size_t size) {
    // Une allocation de taille nulle doit tout de meme renvoyer une adresse
    // unique : la norme interdit de renvoyer deux fois le meme pointeur.
    return malloc(size == 0 ? 1 : size);
}

void* operator new[](std::size_t size) {
    return malloc(size == 0 ? 1 : size);
}

void operator delete(void* pointer) noexcept {
    free(pointer);
}

void operator delete[](void* pointer) noexcept {
    free(pointer);
}

void operator delete(void* pointer, std::size_t size) noexcept {
    // La taille permettrait a un allocateur segrege de choisir la bonne liste ;
    // le « bump » n'en a aucun usage.
    (void)size;
    free(pointer);
}

void operator delete[](void* pointer, std::size_t size) noexcept {
    (void)size;
    free(pointer);
}