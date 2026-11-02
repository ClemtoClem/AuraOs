#include "hal/thread.hpp"

#include "hal/cpu.hpp"
#include "kernel/memory.hpp"

/// Adresse de retour amorcée par CreateContext (voir boot/context.asm).
extern "C" void ThreadTrampoline(void);

/// Filet de sécurité : un fil qui revient de sa fonction d'entrée n'a plus de
/// pile valide. Tant qu'aucun ordonnanceur ne peut le recycler, on fige le cœur.
extern "C" [[noreturn]] void HalThreadExit(void) {
    HAL::CPU::HaltForever();
}

namespace HAL::Thread {

namespace {

    /// Nombre de mots empilés par SwitchContext : RFLAGS, r15..r12, rbx, rbp,
    /// puis l'adresse de retour.
    constexpr std::size_t CONTEXT_WORDS = 8;

    /// RFLAGS initial : bit 1 réservé (toujours à 1) + IF, pour qu'un fil neuf
    /// démarre avec les interruptions autorisées.
    constexpr std::uint64_t INITIAL_RFLAGS = 0x202;

} /* namespace */

bool CreateContext(Context& context, void* stack_base, std::size_t stack_size,
                   Entry entry, void* argument) {
    if (stack_base == nullptr || entry == nullptr ||
        stack_size < CONTEXT_WORDS * sizeof(std::uint64_t) + 64) {
        return false;
    }

    // L'ABI SysV exige RSP aligné sur 16 octets à l'entrée d'une fonction, une
    // fois l'adresse de retour empilée.
    const auto top = AlignDown(
        reinterpret_cast<std::uint64_t>(stack_base) + stack_size, 16);

    auto* frame = reinterpret_cast<std::uint64_t*>(top) - CONTEXT_WORDS;
    memset(frame, 0, CONTEXT_WORDS * sizeof(std::uint64_t));

    frame[0] = INITIAL_RFLAGS;                                     // popfq
    frame[1] = 0;                                                  // r15
    frame[2] = 0;                                                  // r14
    frame[3] = 0;                                                  // r13
    frame[4] = reinterpret_cast<std::uint64_t>(argument);          // r12 -> argument
    frame[5] = reinterpret_cast<std::uint64_t>(entry);             // rbx -> point d'entrée
    frame[6] = 0;                                                  // rbp
    frame[7] = reinterpret_cast<std::uint64_t>(&ThreadTrampoline); // ret

    context.stack_pointer = reinterpret_cast<std::uint64_t>(frame);
    return true;
}

} /* namespace HAL::Thread */