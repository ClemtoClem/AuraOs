#include "hal/thread.hpp"

#include "hal/cpu.hpp"
#include "kernel/memory.hpp"

/// Adresse de retour amorcée par CreateContext (voir boot/context.S).
extern "C" void ThreadTrampoline(void);

/**
 * @brief Point de sortie en cas de retour d'un fil d'exécution.
 *
 * Voir la même fonction côté x86_64 : un fil qui revient de son point d'entrée
 * n'a plus de pile valide et ne peut pas être recyclé sans ordonnanceur.
 */
extern "C" [[noreturn]] void HalThreadExit(void) {
    HAL::CPU::HaltForever();
}

namespace HAL::Thread {

namespace {

    /// x19..x28, x29 (FP) et x30 (LR) : 12 registres, soit 96 octets.
    constexpr std::size_t CONTEXT_WORDS = 12;

    /// Position de chaque registre dans le bloc empilé par SwitchContext.
    constexpr std::size_t INDEX_X19 = 0;
    constexpr std::size_t INDEX_X20 = 1;
    constexpr std::size_t INDEX_X29 = 10;
    constexpr std::size_t INDEX_X30 = 11;

} /* namespace */

bool CreateContext(Context& context, void* stack_base, std::size_t stack_size,
                   Entry entry, void* argument) {
    if (stack_base == nullptr || entry == nullptr ||
        stack_size < CONTEXT_WORDS * sizeof(std::uint64_t) + 64) {
        return false;
    }

    // L'architecture exige SP aligné sur 16 octets à chaque utilisation, et pas
    // seulement aux appels de fonction : un SP mal aligné lève une exception.
    const auto top = AlignDown(
        reinterpret_cast<std::uint64_t>(stack_base) + stack_size, 16);

    auto* frame = reinterpret_cast<std::uint64_t*>(top) - CONTEXT_WORDS;
    memset(frame, 0, CONTEXT_WORDS * sizeof(std::uint64_t));

    frame[INDEX_X19] = reinterpret_cast<std::uint64_t>(entry);    // Point d'entrée
    frame[INDEX_X20] = reinterpret_cast<std::uint64_t>(argument); // Argument
    frame[INDEX_X29] = 0;                                         // Fin du chaînage de piles
    frame[INDEX_X30] = reinterpret_cast<std::uint64_t>(&ThreadTrampoline);

    context.stack_pointer = reinterpret_cast<std::uint64_t>(frame);
    return true;
}

} /* namespace HAL::Thread */