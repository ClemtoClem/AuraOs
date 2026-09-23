#pragma once

/**
 * @file console_error.hpp
 * @brief Erreurs de la console.
 *
 * Le noyau est compilé en `-fno-exceptions` : ces valeurs voyagent dans un
 * `Result<T, ConsoleError>`. L'énumération est fermée et courte — chaque valeur
 * correspond à une **décision différente de l'appelant**, et non à une nuance de
 * diagnostic.
 *
 * ## Ce qui rend `Result` utile ici, et ce qui ne l'est pas
 *
 * Une console est un cas particulier : c'est le chemin par lequel on rapporte
 * les erreurs des autres. Une écriture qui échoue n'a **nulle part où le dire**.
 *
 * L'API se sépare donc en deux :
 *
 * - Ce dont l'appelant peut faire quelque chose rend un `Result` : la mise en
 *   service, le déplacement du curseur, le tracé d'un cadre, l'interrogation des
 *   dimensions. Un cadre qui déborde de l'écran est une erreur de programmation,
 *   et le dire tôt vaut mieux que dessiner de travers.
 *
 * - L'écriture de diagnostic — `Print`, `Printf` — reste `void`. Elle est
 *   appelée à plus de cent endroits, souvent depuis des chemins de panique ;
 *   exiger un `(void)` partout ajouterait du bruit et aucune sûreté. Les échecs
 *   y sont retenus dans `LastError()`, consultable par qui s'en soucie.
 */
#include <cstdint>

#include "lib/result.hpp"

namespace kernel::Console {

    enum class ConsoleError : std::uint8_t {
        /// Aucun périphérique de sortie n'a pu être mis en service.
        NoOutput,
/// La console n'a pas encore été initialisée.
        NotInitialised,
/// L'opération exige un écran texte ; cette machine n'en a pas.
        NoTextMatrix,
/// Position ou dimension hors des bornes de l'écran.
        OutOfBounds,
/// Argument nul, vide ou hors du domaine attendu.
        InvalidArgument,
/// Octets ne formant pas une séquence UTF-8 valide.
        InvalidUtf8,
/// Séquence d'échappement tronquée ou mal formée.
        MalformedSequence,
/// Le point de code n'a aucune représentation sur cette sortie, pas même
/// un substitut.
        UnsupportedGlyph,
/// La file d'émission ne s'est jamais vidée ; le caractère est perdu.
        TransmitTimeout,
    };

    /// Message lisible, pour les diagnostics et les paniques.
    [[nodiscard]] const char* Describe(ConsoleError error);
    /// Raccourci : la quasi-totalité du module rend cette forme.
    template <typename T>
    using ConsoleResult = lib::Result<T, ConsoleError>;

    /// La dernière erreur rencontrée par un chemin d'écriture qui ne la rend pas.
    [[nodiscard]] lib::Option<ConsoleError> LastError(void);
    /// Oublie la dernière erreur retenue.
    void ClearLastError(void);
} /* namespace kernel::Console */
