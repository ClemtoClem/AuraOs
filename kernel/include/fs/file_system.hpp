#pragma once

/**
 * @file file_system.hpp
 * @brief Contrat d'un pilote de système de fichiers.
 *
 * Volontairement minuscule : tout ce qui concerne un nœud est sur l'Inode, et
 * un pilote n'a plus à fournir qu'une racine et de quoi se nommer.
 *
 * **Un pilote ne connaît pas la table de montage.** Il ne voit que sa propre
 * racine ; c'est le VFS qui traverse les points de montage. Un pilote qui
 * résoudrait lui-même un chemin absolu se retrouverait à devoir connaître les
 * autres.
 */

#include "fs/node.hpp"

namespace aura::kernel::fs {

    class FileSystem {
    public:
        FileSystem()                             = default;
        FileSystem(const FileSystem&)            = delete;
        FileSystem& operator=(const FileSystem&) = delete;

        virtual ~FileSystem() = default;

        /// Nom du pilote, pour les diagnostics et la table de montage.
        [[nodiscard]] virtual const char* Name() const = 0;

        /// Racine du système de fichiers. Toujours un répertoire, jamais nulle.
        [[nodiscard]] virtual Inode& Root() = 0;

        /// Détruit un inode dont plus personne ne détient de référence ni de nom.
        virtual void Destroy(Inode& node) = 0;

        // --- État, pour le shell et les tests ---

        /// Trames occupées par le contenu, et plafond autorisé.
        [[nodiscard]] virtual std::uint64_t UsedPages() const { return 0; }
        [[nodiscard]] virtual std::uint64_t PageQuota() const { return 0; }
    };

}
 // namespace aura::kernel::fs