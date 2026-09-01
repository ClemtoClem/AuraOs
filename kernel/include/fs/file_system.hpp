#pragma once

/**
 * @brief Contrat d'un pilote de système de fichiers.
 *
 * Volontairement minuscule : tout ce qui concerne un nœud est sur l'Inode, et
 * un pilote n'a plus a fournir qu'une racine et de quoi se nommer.
 *
 * **Un pilote ne connait pas la table de montage.** Il ne voit que sa propre
 * racine ; c'est le VFS qui traverse les points de montage. Un pilote qui
 * resoudrait lui-meme un chemin absolu se retrouverait a devoir connaitre les
 * autres.
 */

#include "fs/node.hpp"

namespace kernel::fs {

    class FileSystem {
    public:
        FileSystem()                             = default;
        FileSystem(const FileSystem&)            = delete;
        FileSystem& operator=(const FileSystem&) = delete;

        virtual ~FileSystem() = default;

        /// Nom du pilote, pour les diagnostics et la table de montage.
        [[nodiscard]] virtual const char* Name() const = 0;

        /// Racine du système de fichiers. Toujours un repertoire, jamais nulle.
        [[nodiscard]] virtual Inode& Root() = 0;

        /// Detruit un inode dont plus personne ne detient de reference ni de nom.
        virtual void Destroy(Inode& node) = 0;

        // --- Etat, pour le shell et les tests ---

        /// Trames occupees par le contenu, et plafond autorise.
        [[nodiscard]] virtual std::uint64_t UsedPages() const { return 0; }
        [[nodiscard]] virtual std::uint64_t PageQuota() const { return 0; }
    };

} /* namespace kernel::fs */
