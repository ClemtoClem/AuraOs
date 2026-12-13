#pragma once

/**
 * @file storage.hpp
 * @brief Lecture et ecriture atomique des fichiers de configuration.
 *
 * `/etc` est le magasin persistant du noyau (voir kernel/fs/store.hpp). Une
 * ecriture de configuration suit le schema classique qui la rend sure face a
 * une coupure :
 *
 * 1. ecrire le contenu complet dans `<chemin>.tmp` ;
 * 2. `fsync` du fichier temporaire ;
 * 3. `rename` du temporaire sur le chemin final (remplacement atomique) ;
 * 4. `fsync` du repertoire, qui valide l'image du magasin sur le disque.
 *
 * Une coupure avant l'etape 4 laisse l'ancienne image sur le disque, une
 * coupure apres laisse la nouvelle : jamais un fichier tronque.
 */

#include <cstddef>
#include <cstdint>

#include "lib/text.hpp"

namespace aura::config {

    /// Lit un fichier entier. @returns `false` s'il manque ou depasse `capacity`.
    [[nodiscard]] bool ReadFile(aura::kernel::lib::StringView path, char* buffer, std::size_t capacity,
                                std::size_t& length);

    /// Ecrit `data` dans `path` de facon atomique et durable (voir ci-dessus).
    [[nodiscard]] bool WriteAtomic(aura::kernel::lib::StringView path, const void* data, std::size_t size,
                                   aura::kernel::lib::Text* error = nullptr);
    [[nodiscard]] inline bool WriteAtomic(aura::kernel::lib::StringView path, aura::kernel::lib::StringView text,
                                          aura::kernel::lib::Text* error = nullptr) {
        return WriteAtomic(path, text.Data(), text.Size(), error);
    }

    /// Cree un repertoire et ses parents. @returns `true` s'il existe ensuite.
    bool EnsureDirectory(aura::kernel::lib::StringView path);

    [[nodiscard]] bool FileExists(aura::kernel::lib::StringView path);
    bool RemoveFile(aura::kernel::lib::StringView path);

    enum class StorageState : std::uint8_t { Absent, Volatile, Fresh, Loaded };

    /// Etat du magasin persistant : `Volatile` signifie que rien ne survivra
    /// a un redemarrage (pas de disque).
    [[nodiscard]] StorageState Storage();

} /* namespace aura::config */
