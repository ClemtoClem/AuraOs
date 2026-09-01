#pragma once

/**
 * @brief Mise en service du système de fichiers.
 *
 * Un seul tmpfs, monte sur « / », dont le quota est fixe à une fraction de la
 * memoire utilisable. Ce n'est pas une politique definitive — c'est la seule
 * qui soit sure en l'absence de toute autre source de stockage.
 */

#include "fs/error.hpp"
#include "memory/pma/zone.hpp"

namespace kernel::fs {

    /**
     * @brief Cree le tmpfs racine et le monte sur « / ».
     *
     * @param frames   Gestionnaire physique, source des trames de contenu.
     * @param quota    Nombre maximal de trames que le tmpfs peut retenir.
     *
     * @post Le VFS est utilisable : « / » existe et répond.
     */
    FsStatus InitialiseFileSystem(memory::PhysicalMemoryManager& frames,
                                  std::uint64_t quota);

    /// Le tmpfs racine. Valide apres InitialiseFileSystem.
    [[nodiscard]] class Tmpfs& RootFileSystem();

} /* namespace kernel::fs */
