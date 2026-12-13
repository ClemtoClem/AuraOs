#pragma once

/**
 * @file version.hpp
 * @brief Nom et version du systeme, communs au noyau et au userland.
 *
 * Le noyau en a besoin pour l'ecran de demarrage, qu'il dessine avant que le
 * userland n'existe (voir gfx/boot_screen.hpp).
 */

#define AURA_OS_NAME "AuraOS"
#define AURA_OS_VERSION "0.2.0"
#define AURA_OS_CODENAME "Nova"
