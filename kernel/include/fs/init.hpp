#pragma once

/**
 * @file init.hpp
 * @brief Mise en service du système de fichiers.
 *
 * Un seul tmpfs, monté sur « / », dont le quota est fixé à une fraction de la
 * mémoire utilisable. Ce n'est pas une politique définitive — c'est la seule
 * qui soit sûre en l'absence de toute autre source de stockage.
 */

#include "fs/error.hpp"
#include "memory/pma/zone.hpp"

namespace aura::kernel::fs {

    /**
     * @brief Crée le tmpfs racine et le monte sur « / ».
     *
     * @param frames Gestionnaire physique, source des trames de contenu.
     * @param quota  Nombre maximal de trames que le tmpfs peut retenir.
     *
     * @post Le VFS est utilisable : « / » existe et répond.
     */
    FsStatus InitialiseFileSystem(memory::PhysicalMemoryManager& frames,
                                  std::uint64_t quota);

    /// Le tmpfs racine. Valide après InitialiseFileSystem.
    [[nodiscard]] class Tmpfs& RootFileSystem();

}
 // namespace aura::kernel::fs