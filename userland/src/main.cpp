/**
 * @file main.cpp
 * @brief Point d'entree du userland AuraOS.
 *
 * Le noyau appelle `UserlandMain` apres avoir mis en service mémoire, fichiers,
 * périphériques, ordonnanceur et appels système. La séquence est volontairement
 * la même que celle du noyau : tests d'abord, services ensuite. Un service qui
 * ne démarre pas est une panne visible, pas une interface qui clignote.
 */

#include "kernel/console.hpp"
#include "core/text.hpp"
#include "systemd/manager.hpp"
#include "test/framework.hpp"
#include "version.hpp"

namespace {

    using kernel::Console::Color;

    void PrintUserBanner() {
        kernel::Console::SetColor(Color::LightCyan, Color::Black);
        kernel::Console::PrintLine("");
        kernel::Console::PrintLine("AuraOS - couche userland");
        kernel::Console::SetColor(Color::DarkGray, Color::Black);
        kernel::Console::PrintLine("-----------------------------------------------");
        kernel::Console::SetColor(Color::LightGray, Color::Black);
        kernel::Console::Printf("Version  : %s %s (%s)\n", AURA_OS_NAME,
                                AURA_OS_VERSION, AURA_OS_CODENAME);
        kernel::Console::PrintLine("Init     : systemd (cibles, services, applications)");
        kernel::Console::PrintLine("");
    }

} /* namespace */

extern "C" void UserlandMain() {
    PrintUserBanner();

    // --- Autotests de la couche userland ---
    // Ils s'executent avant le demarrage des services : le langage, le canevas
    // et les appels systeme sont ainsi verifies sur l'etat initial, sans
    // concurrence avec le compositeur.
    const bool tests_ok = kernel::test::Runner::RunPhase(kernel::test::Phase::Userland);
    if (!tests_ok) {
        kernel::Console::SetColor(Color::LightRed, Color::Black);
        kernel::Console::PrintLine("  Des autotests userland ont echoue (voir ci-dessus).");
        kernel::Console::SetColor(Color::LightGray, Color::Black);
    }

    kernel::Console::SetColor(Color::LightGreen, Color::Black);
    kernel::Console::PrintLine("[USERLAND] amorçage terminé");
    kernel::Console::SetColor(Color::LightGray, Color::Black);
}

extern "C" void UserlandStart() {
    // Les services ne demarrent qu'ici : apres le bilan et le marqueur de boot.
    // A partir de cet instant, le fil d'amorcage n'a plus de travail et peut
    // laisser l'ordonnanceur aux processus de fond.
    aura::core::Text error;
    const bool services_ok = aura::systemd::Boot(error);
    kernel::Console::Status(services_ok, "Demarrage de init et de default.target");
    if (!services_ok) {
        kernel::Console::SetColor(Color::LightRed, Color::Black);
        kernel::Console::PrintLine("  init n'a pas pu demarrer :");
        kernel::Console::PrintLine("  ");
        kernel::Console::PrintLine(error.View().Data());
        kernel::Console::SetColor(Color::LightGray, Color::Black);
    }
}
