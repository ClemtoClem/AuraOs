#include "hal/thread.hpp"

#include "hal/cpu.hpp"
#include "kernel/memory.hpp"

/// Adresse de retour amorcée par CreateContext (voir boot/context.S).
extern "C" void ThreadTrampoline(void);

/**
 * @brief Point de sortie en cas de retour d'un fil d'exécution.
 * 
 * Voir les mêmes fonctions côté x86_64 et AArch64 : un fil qui revient de son
 * point d'entrée n'a plus de pile valide et ne peut pas être recyclé sans
 * ordonnanceur.
 */
extern "C" [[noreturn]] void HalThreadExit(void) {
    HAL::CPU::HaltForever();
}

namespace HAL::Thread {

namespace {

    /// ra puis s0..s11, arrondis à 112 octets pour l'alignement de pile.
    constexpr std::size_t CONTEXT_WORDS = 14;

    /// Position de chaque registre dans le bloc empilé par SwitchContext.
    constexpr std::size_t INDEX_RA = 0;
    constexpr std::size_t INDEX_S0 = 1;
    constexpr std::size_t INDEX_S1 = 2;

} /* namespace */

bool CreateContext(Context& context, void* stack_base, std::size_t stack_size,
                   Entry entry, void* argument) {
    if (stack_base == nullptr || entry == nullptr ||
        stack_size < CONTEXT_WORDS * sizeof(std::uint64_t) + 64) {
        return false;
    }

    // L'ABI RISC-V impose sp aligné sur 16 octets à chaque appel de fonction.
    const auto top = AlignDown(
        reinterpret_cast<std::uint64_t>(stack_base) + stack_size, 16);

    auto* frame = reinterpret_cast<std::uint64_t*>(top) - CONTEXT_WORDS;
    memset(frame, 0, CONTEXT_WORDS * sizeof(std::uint64_t));

    frame[INDEX_RA] = reinterpret_cast<std::uint64_t>(&ThreadTrampoline);
    frame[INDEX_S0] = reinterpret_cast<std::uint64_t>(entry);    // Point d'entrée
    frame[INDEX_S1] = reinterpret_cast<std::uint64_t>(argument); // Argument

    context.stack_pointer = reinterpret_cast<std::uint64_t>(frame);
    return true;
}

} /* namespace HAL::Thread */