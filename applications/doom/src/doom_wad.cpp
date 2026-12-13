/**
 * @file doom_wad.cpp
 * @brief Incrustation du WAD shareware dans l'image de l'application.
 *
 * Le fichier `assets/doom1.wad` est deja present dans le depot. L'assembleur
 * l'inclut tel quel dans `.rodata` : aucun tableau C++ geant n'est genere, et
 * les trois architectures partagent exactement les memes donnees.
 */

extern "C" {
    extern const unsigned char aura_doom_wad_start[];
    extern const unsigned char aura_doom_wad_end[];
}

__asm__(
    ".section .rodata\n"
    ".balign 64\n"
    ".global aura_doom_wad_start\n"
    "aura_doom_wad_start:\n"
    ".incbin \"assets/doom1.wad\"\n"
    ".global aura_doom_wad_end\n"
    "aura_doom_wad_end:\n"
    ".previous\n");
