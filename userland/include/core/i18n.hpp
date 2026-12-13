#pragma once

/**
 * @file i18n.hpp
 * @brief Langue de l'interface : francais ou anglais.
 *
 * Les textes sont ecrits sur place dans les deux langues, `L("Ouvrir",
 * "Open")`, plutot que dans un catalogue : l'ecran qui les affiche reste
 * lisible, et une traduction manquante se voit a la relecture du code.
 */

#include <cstdint>

namespace aura::i18n {

    enum class Language : std::uint8_t { French, English };

    /// Langue des parametres systeme (relue seulement quand ils changent).
    [[nodiscard]] Language Current();

    [[nodiscard]] inline const char* L(const char* french, const char* english) {
        return Current() == Language::English ? english : french;
    }

} /* namespace aura::i18n */
