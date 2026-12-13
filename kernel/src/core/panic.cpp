#include "kernel/panic.hpp"

#include "hal/hal.hpp"
#include "kernel/console.hpp"

namespace aura::kernel {

namespace {

    /// Empêche une faute survenue *dans* le Panic de relancer un Panic à l'infini.
    bool g_panicking = false;

    void PrintBanner(void) {
        Console::SetColor(Console::Color::White, Console::Color::Red);
        Console::PrintLine("");
        Console::PrintLine("*** PANIQUE NOYAU ***");
        Console::SetColor(Console::Color::LightRed, Console::Color::Black);
    }

} /* namespace */

void Panic(const char* format, ...) {
    HAL::CPU::DisableInterrupts();

    if (!g_panicking) {
        g_panicking = true;
        PrintBanner();

        va_list arguments;
        va_start(arguments, format);
        Console::VPrintf(format, arguments);
        va_end(arguments);

        Console::PrintLine("");
        Console::Printf("Architecture : %s\n", HAL::ArchitectureName());
        Console::Printf("Cœur         : %lu\n",
                        static_cast<unsigned long>(HAL::CPU::CoreId()));
        Console::SetColor(Console::Color::LightGray, Console::Color::Black);
        Console::PrintLine("Le système est arrêté.");
    }

    HAL::CPU::HaltForever();
}

void PanicFrame(const char* reason, const HAL::Interrupt::Frame& frame) {
    HAL::CPU::DisableInterrupts();

    if (!g_panicking) {
        g_panicking = true;
        PrintBanner();

        Console::PrintLine(reason);
        Console::Printf("Vecteur      : %lu (code d'erreur 0x%016lx)\n",
                        static_cast<unsigned long>(frame.vector),
                        static_cast<unsigned long>(frame.error_code));
        Console::Printf("Instruction  : 0x%016lx\n",
                        static_cast<unsigned long>(frame.instruction));
        Console::Printf("Pile         : 0x%016lx\n",
                        static_cast<unsigned long>(frame.stack_pointer));
        Console::Printf("État         : 0x%016lx\n",
                        static_cast<unsigned long>(frame.flags));
        Console::Printf("Adresse faut.: 0x%016lx\n",
                        static_cast<unsigned long>(frame.fault_address));
        Console::SetColor(Console::Color::LightGray, Console::Color::Black);
        Console::PrintLine("Le système est arrêté.");
    }

    HAL::CPU::HaltForever();
}

} /* namespace aura::kernel */