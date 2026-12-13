#include "kernel/memory.hpp"

#include "memory/heap/kernel_heap.hpp"

extern "C" {

void* memset(void* destination, int value, std::size_t count) {
    auto* bytes = static_cast<std::uint8_t*>(destination);
    const auto pattern = static_cast<std::uint8_t>(value);

    // Remplissage mot à mot une fois l'alignement naturel atteint : sur les
    // grandes zones (tables de pages, bitmaps) le gain est significatif.
    while (count > 0 && (reinterpret_cast<std::uintptr_t>(bytes) & 7u) != 0) {
        *bytes++ = pattern;
        --count;
    }

    std::uint64_t word = pattern;
    word |= word << 8;
    word |= word << 16;
    word |= word << 32;

    // L'alignement sur huit octets vient d'être établi par la boucle
    // précédente. Le passage par uintptr_t l'affirme au compilateur, qui ne
    // peut pas le déduire d'un cast de pointeur à pointeur.
    auto* words = reinterpret_cast<std::uint64_t*>(reinterpret_cast<std::uintptr_t>(bytes));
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

    // La copie par mots n'est tentée que si les deux pointeurs partagent le même
    // alignement : sur AArch64, un accès non aligné à de la mémoire de type
    // Device (cas avant l'activation de la MMU) lève une exception.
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

        // Même raison : les deux pointeurs viennent d'être amenés sur une
        // frontière de huit octets, et partagent le même alignement.
        auto* target_words =
            reinterpret_cast<std::uint64_t*>(reinterpret_cast<std::uintptr_t>(target));
        const auto* origin_words = reinterpret_cast<const std::uint64_t*>(
            reinterpret_cast<std::uintptr_t>(origin));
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

    // Copie à rebours quand les zones se recouvrent par la gauche.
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
// ALLOCATION DYNAMIQUE
// ====================================================================
//
// Ces fonctions ne font que rediriger vers le tas du noyau. Elles restent ici,
// dans le cœur, parce que le compilateur les réclame par ces noms précis — et
// parce que rien ne garantit qu'elles ne soient appelées avant que le tas
// n'existe : le repli explicite vaut mieux qu'une faute silencieuse.

void* malloc(std::size_t size) {
    if (!aura::kernel::memory::IsHeapReady()) {
        // Avant la mise en service du tas — donc avant même le gestionnaire de
        // mémoire physique — il n'y a rien à distribuer. Renvoyer nullptr est la
        // seule réponse honnête ; l'appelant doit le vérifier.
        return nullptr;
    }
    return aura::kernel::memory::Heap().Allocate(size);
}

void free(void* pointer) {
    if (pointer == nullptr || !aura::kernel::memory::IsHeapReady()) {
        return;
    }
    aura::kernel::memory::Heap().Deallocate(pointer);
}

} /* extern "C" */

// ====================================================================
// OPÉRATEURS new / delete
// ====================================================================

void* operator new(std::size_t size) {
    // Une allocation de taille nulle doit tout de même renvoyer une adresse
    // unique : la norme interdit de renvoyer deux fois la même.
    return malloc(size == 0 ? 1 : size);
}

void* operator new[](std::size_t size) {
    return malloc(size == 0 ? 1 : size);
}

void* operator new(std::size_t size, std::align_val_t alignment) {
    if (!aura::kernel::memory::IsHeapReady()) {
        return nullptr;
    }
    return aura::kernel::memory::Heap().Allocate(size == 0 ? 1 : size,
                                           static_cast<std::size_t>(alignment));
}

void* operator new[](std::size_t size, std::align_val_t alignment) {
    return operator new(size, alignment);
}

void operator delete(void* pointer) noexcept {
    free(pointer);
}

void operator delete[](void* pointer) noexcept {
    free(pointer);
}

void operator delete(void* pointer, std::size_t size) noexcept {
    // Le tas retrouve lui-même la taille par les métadonnées de la trame : la
    // valeur transmise ici serait une seconde source de vérité, donc une
    // occasion de divergence.
    (void)size;
    free(pointer);
}

void operator delete[](void* pointer, std::size_t size) noexcept {
    (void)size;
    free(pointer);
}

void operator delete(void* pointer, std::align_val_t) noexcept {
    free(pointer);
}

void operator delete[](void* pointer, std::align_val_t) noexcept {
    free(pointer);
}

void operator delete(void* pointer, std::size_t, std::align_val_t) noexcept {
    free(pointer);
}

void operator delete[](void* pointer, std::size_t, std::align_val_t) noexcept {
    free(pointer);
}