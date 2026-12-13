#include "lib/storage.hpp"

#include "kernel/memory.hpp"
#include "lib/contract.hpp"

namespace aura::kernel::lib::storage {

namespace {

    /**
     * @brief Alignement que le tas garantit sans qu'on ait à le demander.
     *
     * Les objets d'un slab se suivent a des decalages multiples de leur classe
     * de taille, derriere un en-tete lui-meme aligne : huit octets sont donc
     * toujours acquis. Au-dela, il faut passer par les surcharges alignees, sans
     * quoi un type sur-aligne tomberait à une adresse impaire de son point de
     * vue — ce que le materiel refuse sur AArch64 et RISC-V.
     */
    constexpr std::size_t IMPLICIT_ALIGNMENT = alignof(void*);

} /* namespace */

void* Allocate(std::size_t bytes, std::size_t alignment, const char* what) {
    if (bytes == 0) {
        return nullptr;
    }

    // Les surcharges alignees ne servent que lorsqu'elles sont necessaires : le
    // tas garantit deja l'alignement naturel des tailles qu'il distribue, et
    // passer par la version alignee pour un `char` couterait sans rien apporter.
    void* block = (alignment > IMPLICIT_ALIGNMENT)
                      ? ::operator new(bytes, static_cast<std::align_val_t>(alignment))
                      : ::operator new(bytes);

    // C'est ici que le contrat se joue. Rendre nullptr laisserait l'appelant
    // ecrire a l'adresse zero, ce que faisaient les deux conteneurs avant cette
    // fonction : la panne survenait alors bien plus tard, ailleurs, et sans
    // rapport visible avec sa cause.
    KERNEL_REQUIRE(block != nullptr, what);
    return block;
}

void Release(void* block, std::size_t alignment) {
    if (block == nullptr) {
        return;
    }

    if (alignment > IMPLICIT_ALIGNMENT) {
        ::operator delete(block, static_cast<std::align_val_t>(alignment));
    } else {
        ::operator delete(block);
    }
}

void Copy(void* destination, const void* source, std::size_t bytes) {
    if (bytes != 0) {
        memcpy(destination, source, bytes);
    }
}

void Move(void* destination, const void* source, std::size_t bytes) {
    if (bytes != 0) {
        memmove(destination, source, bytes);
    }
}

std::size_t ByteSize(std::size_t count, std::size_t element_size, const char* what) {
    KERNEL_REQUIRE(element_size == 0 || count <= (~std::size_t{0}) / element_size, what);
    return count * element_size;
}

} /* namespace aura::kernel::lib::storage */
