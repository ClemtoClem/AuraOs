#pragma once

/**
 * @file error.hpp
 * @brief Erreurs du modèle de périphériques.
 *
 * Un domaine, un type d'erreur — c'est la règle qu'a posée `FsError`. Un
 * `MemoryResult` obligerait l'appelant d'un `ReadBlocks` à interpréter
 * `MemoryError::OutOfMemory` pour un secteur illisible, et un `FsResult` lui
 * ferait lire « chemin introuvable » pour un disque qui ne répond plus.
 */

#include <cstdint>

#include "lib/result.hpp"

namespace aura::kernel::dev {

    enum class DeviceError : std::uint8_t {
        NotFound,         ///< Aucun périphérique, pilote ou nœud de ce nom.
        NotPresent,       ///< Le périphérique a disparu : retiré, ou son pilote s'est détaché.
        OutOfRange,       ///< Bloc au-delà de la fin du support.
        Unaligned,        ///< Transfert qui ne tombe pas sur une frontière de bloc.
        HardwareError,    ///< Le matériel a signalé une erreur.
        Timeout,          ///< Le matériel n'a pas répondu dans le délai.
        Busy,             ///< Déjà lié, ou sondage en cours sur un autre cœur.
        NoMemory,         ///< Le tas ou le gestionnaire physique est épuisé.
        NoSpace,          ///< Une table de taille fixe est pleine.
        ReadOnly,         ///< Écriture sur un support qui la refuse.
        NotSupported,     ///< Le pilote ne sait pas faire.
        InvalidArgument,  ///< Paramètre mal formé : vue vide, nom trop long.
        AlreadyExists,    ///< Un périphérique ou un nœud porte déjà ce nom.

        /**
         * @brief Rendu par `Driver::Bind` : une dépendance manque encore.
         *
         * Ce n'est pas un échec. Le périphérique reste libre et le gestionnaire
         * retentera l'appariement à chaque liaison réussie ailleurs — c'est le
         * `-EPROBE_DEFER` de Linux, et il existe pour la même raison : l'ordre
         * de découverte des bus ne suit pas celui des dépendances entre pilotes.
         */
        ProbeDeferred,
    };

    /// Message lisible, pour les diagnostics et le shell.
    const char* Describe(DeviceError error);

    template <typename T>
    using DeviceResult = lib::Result<T, DeviceError>;

    using DeviceStatus = lib::Result<void, DeviceError>;

} // namespace aura::kernel::dev
