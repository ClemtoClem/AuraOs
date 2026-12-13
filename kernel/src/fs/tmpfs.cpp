#include "fs/tmpfs.hpp"

#include "kernel/memory.hpp"
#include "memory/vmm/page_table.hpp"

namespace aura::kernel::fs {

namespace {

    namespace Page = memory::Page;
    using memory::PhysicalPage;

    /// Allocation faillible : le système de fichiers doit pouvoir rapporter
    /// « plus de place », ce que les conteneurs infaillibles de lib/ ne savent
    /// pas faire. On passe donc par malloc, dont l'echec est verifiable.
    template <typename T, typename... Arguments>
    [[nodiscard]] T* TryNew(Arguments&&... arguments) {
        void* block = malloc(sizeof(T));
        if (block == nullptr) {
            return nullptr;
        }
        return new (block) T(static_cast<Arguments&&>(arguments)...);
    }

    template <typename T>
    void TryDelete(T* object) {
        if (object != nullptr) {
            object->~T();
            free(object);
        }
    }

    /// Nombre de pages necessaires pour `bytes` octets.
    [[nodiscard]] std::size_t PagesFor(std::uint64_t bytes) {
        return static_cast<std::size_t>((bytes + Page::SIZE - 1) / Page::SIZE);
    }

} /* namespace */

// ============================================================================
// NOEUD
// ============================================================================

TmpfsNode::TmpfsNode(Tmpfs& owner, NodeKind kind) : Inode(owner, kind), m_owner(&owner) {
    // Un seul membre de l'union est vivant, celui que la forme du nœud designe.
    switch (kind) {
    case NodeKind::Directory:
        for (Entry& entry : m_entries) {
            entry = Entry{};
        }
        break;

    case NodeKind::SymLink:
        m_link.text[0] = '\0';
        m_link.length  = 0;
        break;

    default:
        m_file.count = 0;
        break;
    }
}

TmpfsNode::~TmpfsNode() {
    ReleasePages();
}

NodeAttributes TmpfsNode::Attributes() const {
    NodeAttributes attributes{};
    attributes.kind  = Kind();
    attributes.size  = m_size;
    attributes.links = Links();
    return attributes;
}

void TmpfsNode::ReleasePages() {
    if (!IsFile()) {
        // Seule la forme fichier possede des trames ; lire m_file sur un
        // repertoire reviendrait a interpreter ses entrees comme des adresses.
        return;
    }

    for (std::size_t index = 0; index < m_file.count; ++index) {
        m_owner->ReleasePage(m_file.pages[index]);
    }
    m_file.count = 0;
    m_size       = 0;
}

FsStatus TmpfsNode::GrowTo(std::size_t pages) {
    if (pages > TMPFS_MAX_PAGES) {
        return lib::Err(FsError::NoSpace);
    }

    while (m_file.count < pages) {
        const auto page = m_owner->AcquirePage();
        if (page.IsError()) {
            // Les trames deja prises sont conservees : elles appartiennent au
            // fichier, dont la taille n'a simplement pas augmente.
            return lib::Err(page.Error());
        }

        // Une page neuve doit etre nulle, comme toute page anonyme : sans cela,
        // une lecture au-dela de la derniere ecriture exposerait ce que le
        // precedent proprietaire de la trame y avait laisse.
        memset(memory::DirectPointer<void>(page.Value().Address()), 0, Page::SIZE);
        m_file.pages[m_file.count++] = page.Value();
    }

    return {};
}

FsResult<std::uint64_t> TmpfsNode::Read(std::uint64_t offset, void* destination,
                                        std::uint64_t length) {
    if (!IsFile()) {
        return lib::Err(FsError::IsADirectory);
    }
    if (offset >= m_size || length == 0) {
        return lib::Ok(std::uint64_t{0});
    }

    // Lire au-dela de la fin n'est pas une erreur : on rend ce qui existe, et
    // l'appelant voit au compte rendu qu'il a atteint le bout.
    const std::uint64_t available = m_size - offset;
    const std::uint64_t total     = (length < available) ? length : available;

    auto* cursor = static_cast<std::uint8_t*>(destination);
    std::uint64_t copied = 0;

    while (copied < total) {
        const std::uint64_t position = offset + copied;
        const std::size_t   page     = static_cast<std::size_t>(position / Page::SIZE);
        const std::uint64_t inside   = position % Page::SIZE;
        const std::uint64_t chunk    = ((Page::SIZE - inside) < (total - copied))
                                           ? (Page::SIZE - inside)
                                           : (total - copied);

        // La RAM est projetee a l'identique : atteindre la trame ne demande
        // aucune projection temporaire.
        const auto* source =
            memory::DirectPointer<const std::uint8_t>(m_file.pages[page].Address()) + inside;
        memcpy(cursor + copied, source, static_cast<std::size_t>(chunk));
        copied += chunk;
    }

    return lib::Ok(copied);
}

FsResult<std::uint64_t> TmpfsNode::Write(std::uint64_t offset, const void* source,
                                         std::uint64_t length) {
    if (!IsFile()) {
        return lib::Err(FsError::IsADirectory);
    }
    if (length == 0) {
        return lib::Ok(std::uint64_t{0});
    }

    const std::uint64_t fin = offset + length;
    const auto grown = GrowTo(PagesFor(fin));
    if (grown.IsError()) {
        return lib::Err(grown.Error());
    }

    const auto* cursor = static_cast<const std::uint8_t*>(source);
    std::uint64_t copied = 0;

    while (copied < length) {
        const std::uint64_t position = offset + copied;
        const std::size_t   page     = static_cast<std::size_t>(position / Page::SIZE);
        const std::uint64_t inside   = position % Page::SIZE;
        const std::uint64_t chunk    = ((Page::SIZE - inside) < (length - copied))
                                           ? (Page::SIZE - inside)
                                           : (length - copied);

        auto* destination =
            memory::DirectPointer<std::uint8_t>(m_file.pages[page].Address()) + inside;
        memcpy(destination, cursor + copied, static_cast<std::size_t>(chunk));
        copied += chunk;
    }

    if (fin > m_size) {
        m_size = fin;
    }
    return lib::Ok(copied);
}

FsStatus TmpfsNode::Truncate(std::uint64_t length) {
    if (!IsFile()) {
        return lib::Err(FsError::IsADirectory);
    }

    const std::size_t needed = PagesFor(length);
    if (needed > m_file.count) {
        const auto grown = GrowTo(needed);
        if (grown.IsError()) {
            return grown;
        }
    } else {
        // Les trames au-dela sont rendues : tronquer doit réellement liberer,
        // sans quoi un fichier vide continuerait d'occuper son quota.
        while (m_file.count > needed) {
            --m_file.count;
            m_owner->ReleasePage(m_file.pages[m_file.count]);
        }
    }

    m_size = length;
    return {};
}

lib::Option<memory::PhysicalPage> TmpfsNode::PageAt(std::uint64_t offset) {
    if (!IsFile()) {
        return lib::NONE;
    }

    const std::size_t page = static_cast<std::size_t>(offset / Page::SIZE);
    if (page >= m_file.count) {
        return lib::NONE;
    }
    return lib::MakeSome(m_file.pages[page]);
}

TmpfsNode::Entry* TmpfsNode::FindEntry(lib::StringView name) {
    KERNEL_REQUIRE(IsDirectory(), "TmpfsNode : parcours d'entrees sur un non-repertoire");

    for (Entry& entry : m_entries) {
        if (entry.IsUsed() && entry.Name() == name) {
            return &entry;
        }
    }
    return nullptr;
}

FsResult<Inode*> TmpfsNode::Lookup(lib::StringView name) {
    if (!IsDirectory()) {
        return lib::Err(FsError::NotADirectory);
    }

    Entry* entry = FindEntry(name);
    if (entry == nullptr) {
        return lib::Err(FsError::NotFound);
    }
    return lib::Ok(static_cast<Inode*>(entry->node));
}

FsResult<Inode*> TmpfsNode::Create(lib::StringView name, NodeKind kind) {
    if (!IsDirectory()) {
        return lib::Err(FsError::NotADirectory);
    }
    if (name.IsEmpty() || name.GetLength() > MAX_NAME) {
        return lib::Err(FsError::InvalidPath);
    }
    if (FindEntry(name) != nullptr) {
        return lib::Err(FsError::AlreadyExists);
    }

    Entry* libre = nullptr;
    for (Entry& entry : m_entries) {
        if (!entry.IsUsed()) {
            libre = &entry;
            break;
        }
    }
    if (libre == nullptr) {
        return lib::Err(FsError::NoSpace);
    }

    TmpfsNode* node = m_owner->CreateNode(kind);
    if (node == nullptr) {
        return lib::Err(FsError::NoSpace);
    }

    // Le nom est copie : le tmpfs ne peut pas retenir une vue sur une chaine
    // dont il ne controle pas la duree de vie — celle-ci appartient a
    // l'appelant, et disparaitra bien avant l'entree.
    for (std::size_t index = 0; index < name.GetLength(); ++index) {
        libre->name[index] = name[index];
    }
    libre->name[name.GetLength()] = '\0';
    libre->length                 = name.GetLength();
    libre->node                   = node;

    node->AddLink();
    return lib::Ok(static_cast<Inode*>(node));
}

FsResult<Inode*> TmpfsNode::CreateSymlink(lib::StringView name, lib::StringView target) {
    if (!IsDirectory()) {
        return lib::Err(FsError::NotADirectory);
    }
    if (target.IsEmpty() || target.GetLength() >= MAX_PATH) {
        return lib::Err(FsError::InvalidPath);
    }

    const auto created = Create(name, NodeKind::SymLink);
    if (created.IsError()) {
        return created;
    }

    auto* lien = static_cast<TmpfsNode*>(created.Value());
    for (std::size_t index = 0; index < target.GetLength(); ++index) {
        lien->m_link.text[index] = target[index];
    }
    lien->m_link.text[target.GetLength()] = '\0';
    lien->m_link.length                   = target.GetLength();
    lien->m_size                          = target.GetLength();

    return created;
}

FsResult<lib::StringView> TmpfsNode::ReadLink() const {
    if (!IsSymlink()) {
        return lib::Err(FsError::NotSupported);
    }
    return lib::Ok(lib::StringView{m_link.text, m_link.length});
}

FsStatus TmpfsNode::Unlink(lib::StringView name) {
    if (!IsDirectory()) {
        return lib::Err(FsError::NotADirectory);
    }

    Entry* entry = FindEntry(name);
    if (entry == nullptr) {
        return lib::Err(FsError::NotFound);
    }

    TmpfsNode* node = entry->node;

    if (node->IsDirectory()) {
        for (const Entry& child : node->m_entries) {
            if (child.IsUsed()) {
                return lib::Err(FsError::NotEmpty);
            }
        }
    }

    *entry = Entry{};
    node->RemoveLink();

    // Le nœud ne s'efface que si plus personne ne le tient ouvert : un fichier
    // supprime pendant sa lecture reste lisible jusqu'a sa fermeture.
    if (node->Links() == 0 && node->References() == 0) {
        m_owner->DestroyNode(*node);
    }
    return {};
}

FsStatus TmpfsNode::Rename(lib::StringView name, Inode& target, lib::StringView new_name) {
    if (!IsDirectory() || !target.IsDirectory()) {
        return lib::Err(FsError::NotADirectory);
    }
    if (&target.Owner() != static_cast<FileSystem*>(m_owner)) {
        return lib::Err(FsError::NotSupported);
    }
    if (new_name.IsEmpty() || new_name.GetLength() > MAX_NAME) {
        return lib::Err(FsError::InvalidPath);
    }
    auto& destination = static_cast<TmpfsNode&>(target);
    Entry* source = FindEntry(name);
    if (source == nullptr) {
        return lib::Err(FsError::NotFound);
    }
    TmpfsNode* moved = source->node;
    if (&destination == this && name == new_name) {
        return {};
    }
    // Un répertoire ne peut pas être déplacé sous lui-même : il deviendrait
    // inaccessible depuis la racine. Ici on se contente de refuser tout
    // déplacement de répertoire vers un autre parent, le seul cas utile étant
    // le renommage de fichiers (écriture atomique).
    if (moved->IsDirectory() && &destination != this) {
        return lib::Err(FsError::NotSupported);
    }

    Entry* existing = destination.FindEntry(new_name);
    if (existing != nullptr) {
        TmpfsNode* replaced = existing->node;
        if (replaced->IsDirectory() != moved->IsDirectory()) {
            return lib::Err(moved->IsDirectory() ? FsError::NotADirectory : FsError::IsADirectory);
        }
        if (replaced->IsDirectory()) {
            for (const Entry& child : replaced->m_entries) {
                if (child.IsUsed()) {
                    return lib::Err(FsError::NotEmpty);
                }
            }
        }
        // Le nom remplacé désigne désormais le nœud déplacé : aucune fenêtre
        // pendant laquelle il n'existerait pas.
        existing->node = moved;
        *source = Entry{};
        replaced->RemoveLink();
        if (replaced->Links() == 0 && replaced->References() == 0) {
            m_owner->DestroyNode(*replaced);
        }
        return {};
    }

    Entry* free_slot = nullptr;
    for (Entry& entry : destination.m_entries) {
        if (!entry.IsUsed()) {
            free_slot = &entry;
            break;
        }
    }
    if (free_slot == nullptr) {
        return lib::Err(FsError::NoSpace);
    }
    for (std::size_t index = 0; index < new_name.GetLength(); ++index) {
        free_slot->name[index] = new_name[index];
    }
    free_slot->name[new_name.GetLength()] = '\0';
    free_slot->length                     = new_name.GetLength();
    free_slot->node                       = moved;
    if (free_slot != source) {
        *source = Entry{};
    }
    return {};
}

lib::Option<DirectoryEntry> TmpfsNode::ReadDir(std::size_t index) {
    if (!IsDirectory()) {
        return lib::NONE;
    }

    std::size_t seen = 0;
    for (const Entry& entry : m_entries) {
        if (!entry.IsUsed()) {
            continue;
        }
        if (seen == index) {
            return lib::MakeSome(DirectoryEntry{entry.Name(), entry.node->Kind()});
        }
        ++seen;
    }
    return lib::NONE;
}

// ============================================================================
// PILOTE
// ============================================================================

Tmpfs::Tmpfs(memory::PhysicalMemoryManager& frames, std::uint64_t quota)
    : m_frames(&frames), m_quota(quota) {
    KERNEL_REQUIRE(quota != 0, "Tmpfs : un quota nul autoriserait a epuiser la RAM");
    m_root = CreateNode(NodeKind::Directory);
    if (m_root != nullptr) {
        // La racine n'a pas d'entree de repertoire qui la nomme, mais elle doit
        // survivre : le lien est pose à la main.
        m_root->AddLink();
    }
}

Tmpfs::~Tmpfs() {
    if (m_root != nullptr) {
        DestroyNode(*m_root);
        m_root = nullptr;
    }
}

FsResult<memory::PhysicalPage> Tmpfs::AcquirePage() {
    if (m_used >= m_quota) {
        // C'est ici que le quota se paie. Sans lui, une seule copie epuiserait
        // la RAM et la machine mourrait sur une allocation sans rapport.
        return lib::Err(FsError::NoSpace);
    }

    const auto page = m_frames->AllocatePage();
    if (page.IsError()) {
        return lib::Err(FsError::NoSpace);
    }

    ++m_used;
    return lib::Ok(page.Value());
}

void Tmpfs::ReleasePage(memory::PhysicalPage page) {
    m_frames->ReleaseReference(page);
    KERNEL_REQUIRE(m_used != 0, "Tmpfs : liberation d'une trame jamais prise");
    --m_used;
}

TmpfsNode* Tmpfs::CreateNode(NodeKind kind) {
    TmpfsNode* node = TryNew<TmpfsNode>(*this, kind);
    if (node != nullptr) {
        ++m_nodes;
    }
    return node;
}

void Tmpfs::DestroyNode(TmpfsNode& node) {
    // Un repertoire detruit emporte ce qu'il contenait encore : c'est le cas de
    // la racine au demontage, jamais celui d'un Unlink, qui refuse un
    // repertoire non vide.
    // Seul un repertoire a des entrees a vider : lire m_entries sur une autre
    // forme reviendrait a interpreter ses trames comme des pointeurs de noeuds.
    if (node.IsDirectory()) {
      for (auto& entry : node.m_entries) {
        if (entry.IsUsed()) {
            TmpfsNode* child = entry.node;
            entry            = TmpfsNode::Entry{};
            child->RemoveLink();
            DestroyNode(*child);
        }
      }
    }

    KERNEL_REQUIRE(m_nodes != 0, "Tmpfs : destruction d'un nœud jamais cree");
    --m_nodes;
    TryDelete(&node);
}

void Tmpfs::Destroy(Inode& node) {
    DestroyNode(static_cast<TmpfsNode&>(node));
}

} /* namespace aura::kernel::fs */
