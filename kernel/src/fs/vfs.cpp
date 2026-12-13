#include "fs/vfs.hpp"

#include "memory/sync/lock_guard.hpp"

namespace aura::kernel::fs {

namespace {

    Vfs g_vfs;

    /**
     * @brief Tampons de travail de la resolution des liens symboliques.
     *
     * Statiques, et non sur la pile : un chemin fait jusqu'a MAX_PATH octets, et
     * la resolution en manipule deux à la fois. Un kilo-octet de pile à chaque
     * ouverture de fichier serait cher paye sur les seize dont dispose le noyau.
     *
     * Leur emploi est entierement contenu dans Walk, appelee verrou tenu : c'est
     * ce qui rend cette memoire partagee sure entre cœurs.
     */
    char g_scratch[2][MAX_PATH];

    /// Ajoute un composant au chemin en construction. `false` si le tampon est plein.
    [[nodiscard]] bool AppendComponent(char* buffer, std::size_t& length,
                                       lib::StringView component) {
        if (length + component.GetLength() + 1 >= MAX_PATH) {
            return false;
        }

        buffer[length++] = SEPARATOR;
        for (std::size_t index = 0; index < component.GetLength(); ++index) {
            buffer[length++] = component[index];
        }
        buffer[length] = '\0';
        return true;
    }

} /* namespace */

const char* Describe(NodeKind kind) {
    switch (kind) {
    case NodeKind::File:      return "fichier";
    case NodeKind::Directory: return "repertoire";
    case NodeKind::Device:    return "peripherique";
    case NodeKind::SymLink:   return "lien symbolique";
    case NodeKind::Pipe:      return "tube";
    case NodeKind::Socket:    return "socket";
    }
    return "?";
}

void InodeRef::Reset() {
    if (m_node == nullptr) {
        return;
    }

    Inode* node = m_node;
    m_node      = nullptr;

    // Un nœud dont le dernier nom a disparu ne s'efface qu'une fois le dernier
    // detenteur parti : c'est ce qui rend legitime de garder un fichier ouvert
    // apres sa suppression.
    if (node->Release() == 0 && node->Links() == 0) {
        node->Owner().Destroy(*node);
    }
}

// ============================================================================
// FILE
// ============================================================================

FsResult<std::uint64_t> File::Read(void* destination, std::uint64_t length) {
    if (!IsOpen()) {
        return lib::Err(FsError::InvalidState);
    }
    if (!AllowsRead(m_mode)) {
        return lib::Err(FsError::PermissionDenied);
    }

    const auto read = m_node->Read(m_offset, destination, length);
    if (read.IsError()) {
        return read;
    }

    m_offset += read.Value();
    return read;
}

FsStatus File::Sync() {
    if (!IsOpen()) {
        return lib::Err(FsError::InvalidState);
    }
    return m_node->Sync();
}

FsResult<std::uint64_t> File::Write(const void* source, std::uint64_t length) {
    if (!IsOpen()) {
        return lib::Err(FsError::InvalidState);
    }
    if (!AllowsWrite(m_mode)) {
        return lib::Err(FsError::PermissionDenied);
    }

    const auto written = m_node->Write(m_offset, source, length);
    if (written.IsError()) {
        return written;
    }

    m_offset += written.Value();
    return written;
}

// ============================================================================
// MONTAGE
// ============================================================================

FsStatus Vfs::Mount(lib::StringView path, FileSystem& file_system) {
    NormalisedPath normalised;
    const auto parsed = Normalise(PathView{path}, normalised);
    if (parsed.IsError()) {
        return parsed;
    }

    const memory::LockGuard guard(m_lock);

    for (const MountPoint& mount : m_mounts) {
        if (!mount.IsActive()) {
            continue;
        }
        if (mount.path.Count() != normalised.Count()) {
            continue;
        }

        bool identical = true;
        for (std::size_t index = 0; index < normalised.Count(); ++index) {
            if (!(mount.path[index] == normalised[index])) {
                identical = false;
                break;
            }
        }
        if (identical) {
            return lib::Err(FsError::AlreadyMounted);
        }
    }

    for (MountPoint& mount : m_mounts) {
        if (mount.IsActive()) {
            continue;
        }
        mount.path        = normalised;
        mount.text        = path;
        mount.file_system = &file_system;
        return {};
    }

    return lib::Err(FsError::NoSpace);
}

FsStatus Vfs::Unmount(lib::StringView path) {
    NormalisedPath normalised;
    const auto parsed = Normalise(PathView{path}, normalised);
    if (parsed.IsError()) {
        return parsed;
    }

    const memory::LockGuard guard(m_lock);

    for (MountPoint& mount : m_mounts) {
        if (!mount.IsActive() || mount.path.Count() != normalised.Count()) {
            continue;
        }

        bool identical = true;
        for (std::size_t index = 0; index < normalised.Count(); ++index) {
            if (!(mount.path[index] == normalised[index])) {
                identical = false;
                break;
            }
        }
        if (identical) {
            mount = MountPoint{};
            return {};
        }
    }

    return lib::Err(FsError::NotMounted);
}

std::size_t Vfs::MountCount() const {
    const memory::LockGuard guard(m_lock);

    std::size_t count = 0;
    for (const MountPoint& mount : m_mounts) {
        count += mount.IsActive() ? std::size_t{1} : std::size_t{0};
    }
    return count;
}

const MountPoint* Vfs::FindMount(const NormalisedPath& path) const {
    const MountPoint* best = nullptr;

    for (const MountPoint& mount : m_mounts) {
        if (!mount.IsActive() || mount.path.Count() > path.Count()) {
            continue;
        }

        bool prefixe = true;
        for (std::size_t index = 0; index < mount.path.Count(); ++index) {
            if (!(mount.path[index] == path[index])) {
                prefixe = false;
                break;
            }
        }
        if (!prefixe) {
            continue;
        }

        // Le plus specifique gagne : avec « / » et « /tmp » montes, /tmp/a
        // appartient au second, quel que soit l'ordre des montages.
        if (best == nullptr || mount.path.Count() > best->path.Count()) {
            best = &mount;
        }
    }

    return best;
}

// ============================================================================
// RESOLUTION
// ============================================================================

FsResult<InodeRef> Vfs::Walk(const NormalisedPath& path, std::size_t skip,
                             bool follow_final) const {
    NormalisedPath courant = path;
    std::size_t    hops    = 0;
    std::size_t    tampon  = 0;
    bool           relance = true;

    while (relance) {
        relance = false;

        const MountPoint* mount = FindMount(courant);
        if (mount == nullptr) {
            return lib::Err(FsError::NotMounted);
        }

        Inode* current = &mount->file_system->Root();
        const std::size_t derniere = courant.Count() - skip;

        // Les composants du point de montage sont deja consommes : le pilote ne
        // recoit que le chemin relatif a sa racine.
        for (std::size_t index = mount->path.Count(); index < derniere; ++index) {
            if (!current->IsDirectory()) {
                return lib::Err(FsError::NotADirectory);
            }

            const auto found = current->Lookup(courant[index]);
            if (found.IsError()) {
                return lib::Err(found.Error());
            }
            current = found.Value();

            if (!current->IsSymlink()) {
                continue;
            }
            if (index + 1 == derniere && !follow_final) {
                // Le lien lui-meme est ce qu'on cherche : c'est `lstat`, et
                // c'est ce qui permet d'effacer un lien sans toucher sa cible.
                break;
            }

            // --- Traversee d'un lien ---
            if (++hops > MAX_SYMLINK_HOPS) {
                // Deux liens qui se designent l'un l'autre feraient tourner
                // cette boucle indéfiniment, verrou tenu.
                return lib::Err(FsError::InvalidPath);
            }

            const auto cible = current->ReadLink();
            if (cible.IsError()) {
                return lib::Err(cible.Error());
            }

            // Le nouveau chemin est la cible, suivie de ce qui restait a
            // parcourir. Une cible relative se resout depuis le repertoire qui
            // contient le lien ; une cible absolue repart de la racine.
            char*       sortie   = g_scratch[tampon];
            std::size_t longueur = 0;
            tampon               = 1 - tampon;

            const lib::StringView texte = cible.Value();
            const bool absolue = !texte.IsEmpty() && texte[0] == SEPARATOR;

            if (!absolue) {
                for (std::size_t prefixe = 0; prefixe < index; ++prefixe) {
                    if (!AppendComponent(sortie, longueur, courant[prefixe])) {
                        return lib::Err(FsError::InvalidPath);
                    }
                }
            }

            for (lib::StringView composant : PathView{texte}) {
                if (!AppendComponent(sortie, longueur, composant)) {
                    return lib::Err(FsError::InvalidPath);
                }
            }

            for (std::size_t reste = index + 1; reste < courant.Count(); ++reste) {
                if (!AppendComponent(sortie, longueur, courant[reste])) {
                    return lib::Err(FsError::InvalidPath);
                }
            }

            // La cible peut contenir des « .. » : il faut renormaliser.
            NormalisedPath suivant;
            const auto parsed = Normalise(PathView{lib::StringView{sortie, longueur}},
                                          suivant);
            if (parsed.IsError()) {
                return lib::Err(parsed.Error());
            }

            courant = suivant;
            relance = true;
            break;
        }

        if (!relance) {
            return lib::Ok(InodeRef{current});
        }
    }

    // La boucle ne sort que par un retour ou une erreur ; le plafond de sauts
    // garantit qu'elle s'arrete.
    return lib::Err(FsError::InvalidPath);
}

FsResult<InodeRef> Vfs::Resolve(lib::StringView path, bool follow_final) {
    NormalisedPath normalised;
    const auto parsed = Normalise(PathView{path}, normalised);
    if (parsed.IsError()) {
        return lib::Err(parsed.Error());
    }

    const memory::LockGuard guard(m_lock);
    return Walk(normalised, 0, follow_final);
}

FsResult<InodeRef> Vfs::ResolveParent(lib::StringView path, lib::StringView& name) {
    NormalisedPath normalised;
    const auto parsed = Normalise(PathView{path}, normalised);
    if (parsed.IsError()) {
        return lib::Err(parsed.Error());
    }
    if (normalised.IsEmpty()) {
        // La racine n'a pas de parent : la creer ou l'effacer n'a pas de sens.
        return lib::Err(FsError::InvalidPath);
    }

    name = normalised.Name();
    return Walk(normalised, 1);
}

// ============================================================================
// OPERATIONS
// ============================================================================

FsResult<File> Vfs::Open(lib::StringView path, OpenMode mode) {
    const auto node = Resolve(path);
    if (node.IsError()) {
        return lib::Err(node.Error());
    }
    if (node.Value()->IsDirectory()) {
        return lib::Err(FsError::IsADirectory);
    }

    return lib::Ok(File{node.Value(), mode});
}

FsResult<File> Vfs::Create(lib::StringView path, OpenMode mode) {
    {
        // Un fichier deja la est simplement ouvert : c'est le comportement
        // attendu d'une creation, et le distinguer obligerait chaque appelant a
        // enchainer deux appels.
        const auto existing = Resolve(path);
        if (existing.IsOk()) {
            if (existing.Value()->IsDirectory()) {
                return lib::Err(FsError::IsADirectory);
            }
            return lib::Ok(File{existing.Value(), mode});
        }
    }

    lib::StringView name;
    const auto parent = ResolveParent(path, name);
    if (parent.IsError()) {
        return lib::Err(parent.Error());
    }

    const memory::LockGuard guard(m_lock);

    const auto created = parent.Value()->Create(name, NodeKind::File);
    if (created.IsError()) {
        return lib::Err(created.Error());
    }

    return lib::Ok(File{InodeRef{created.Value()}, mode});
}

FsStatus Vfs::MakeDirectory(lib::StringView path) {
    lib::StringView name;
    const auto parent = ResolveParent(path, name);
    if (parent.IsError()) {
        return lib::Err(parent.Error());
    }

    const memory::LockGuard guard(m_lock);

    const auto created = parent.Value()->Create(name, NodeKind::Directory);
    if (created.IsError()) {
        return lib::Err(created.Error());
    }
    return {};
}

FsStatus Vfs::Remove(lib::StringView path) {
    lib::StringView name;
    const auto parent = ResolveParent(path, name);
    if (parent.IsError()) {
        return lib::Err(parent.Error());
    }

    const memory::LockGuard guard(m_lock);
    return parent.Value()->Unlink(name);
}

FsStatus Vfs::Rename(lib::StringView from, lib::StringView to) {
    lib::StringView from_name;
    const auto from_parent = ResolveParent(from, from_name);
    if (from_parent.IsError()) {
        return lib::Err(from_parent.Error());
    }
    lib::StringView to_name;
    const auto to_parent = ResolveParent(to, to_name);
    if (to_parent.IsError()) {
        return lib::Err(to_parent.Error());
    }
    if (&from_parent.Value()->Owner() != &to_parent.Value()->Owner()) {
        return lib::Err(FsError::NotSupported);
    }

    const memory::LockGuard guard(m_lock);
    return from_parent.Value()->Rename(from_name, *to_parent.Value(), to_name);
}

FsResult<NodeAttributes> Vfs::Stat(lib::StringView path, bool follow) {
    const auto node = Resolve(path, follow);
    if (node.IsError()) {
        return lib::Err(node.Error());
    }
    return lib::Ok(node.Value()->Attributes());
}

FsResult<lib::Option<DirectoryEntry>> Vfs::ReadDirectory(lib::StringView path,
                                                         std::size_t index) {
    const auto node = Resolve(path);
    if (node.IsError()) {
        return lib::Err(node.Error());
    }
    if (!node.Value()->IsDirectory()) {
        return lib::Err(FsError::NotADirectory);
    }
    return lib::Ok(node.Value()->ReadDir(index));
}

FsStatus Vfs::MakeSymlink(lib::StringView path, lib::StringView target) {
    lib::StringView name;
    const auto parent = ResolveParent(path, name);
    if (parent.IsError()) {
        return lib::Err(parent.Error());
    }

    const memory::LockGuard guard(m_lock);

    const auto created = parent.Value()->CreateSymlink(name, target);
    if (created.IsError()) {
        return lib::Err(created.Error());
    }
    return {};
}

FsResult<lib::StringView> Vfs::ReadSymlink(lib::StringView path) {
    // Sans suivre : on veut le lien, pas ce qu'il designe.
    const auto node = Resolve(path, false);
    if (node.IsError()) {
        return lib::Err(node.Error());
    }
    return node.Value()->ReadLink();
}

Vfs& VirtualFileSystem() {
    return g_vfs;
}

} /* namespace aura::kernel::fs */
