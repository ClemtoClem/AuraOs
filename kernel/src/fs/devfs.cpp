#include "fs/devfs.hpp"

#include "fs/vfs.hpp"
#include "hal/cpu.hpp"
#include "kernel/memory.hpp"
#include "memory/sync/lock_guard.hpp"

namespace aura::kernel::fs {

namespace {

    /// Le devfs, en .bss : aucun constructeur statique n'est exécuté par le
    /// noyau, et l'objet est bâti explicitement par InitialiseDeviceFileSystem.
    alignas(DevFs) std::uint8_t g_devfs_storage[sizeof(DevFs)];
    DevFs*                      g_devfs = nullptr;

    /// Allocation faillible, comme dans le tmpfs : un système de fichiers doit
    /// rapporter « plus de place », pas arrêter le noyau.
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

    /// Traduction d'une erreur de périphérique vers le domaine du système de
    /// fichiers — le seul endroit où les deux se rencontrent.
    [[nodiscard]] FsError ToFsError(dev::DeviceError error) {
        using dev::DeviceError;
        switch (error) {
        case DeviceError::NotFound:
        case DeviceError::NotPresent:      return FsError::NoDevice;
        case DeviceError::OutOfRange:
        case DeviceError::NoSpace:
        case DeviceError::NoMemory:        return FsError::NoSpace;
        case DeviceError::Unaligned:
        case DeviceError::InvalidArgument: return FsError::InvalidArgument;
        case DeviceError::ReadOnly:        return FsError::PermissionDenied;
        case DeviceError::NotSupported:    return FsError::NotSupported;
        case DeviceError::AlreadyExists:   return FsError::AlreadyExists;
        case DeviceError::Busy:
        case DeviceError::ProbeDeferred:   return FsError::InvalidState;
        case DeviceError::HardwareError:
        case DeviceError::Timeout:         return FsError::IoError;
        }
        return FsError::IoError;
    }

    [[nodiscard]] bool ValidName(lib::StringView name) {
        if (name.IsEmpty() || name.GetLength() > MAX_NAME) {
            return false;
        }
        // Un nom de nœud est un composant, jamais un chemin : `/dev/a/b` ne
        // désigne rien dans un devfs plat.
        for (char character : name) {
            if (character == '/' || character == '\0') {
                return false;
            }
        }
        return !(name == lib::StringView{"."}) && !(name == lib::StringView{".."});
    }

} /* namespace */

// ============================================================================
// NŒUD
// ============================================================================

DevFsNode::DevFsNode(DevFs& owner, NodeKind kind) : Inode(owner, kind), m_owner(&owner) {}

NodeAttributes DevFsNode::Attributes() const {
    NodeAttributes attributes{};
    attributes.kind  = Kind();
    attributes.links = Links();

    if (IsDirectory()) {
        attributes.size = m_owner->NodeCount();
    } else if (IsSymlink()) {
        attributes.size = m_target_length;
    } else if (IsBlock() && Enter()) {
        attributes.size = m_block->Capacity();
        Leave();
    }
    return attributes;
}

bool DevFsNode::Enter() const {
    // L'ordre est celui de Dekker, et il est symétrique de celui de Withdraw :
    // chacun publie son intention avant de lire celle de l'autre. En ordre
    // séquentiel, au moins l'un des deux voit l'autre — soit l'opération voit
    // le retrait et renonce, soit le retrait voit l'opération et l'attend.
    m_active.FetchAdd(1);
    if (m_detached.Load()) {
        m_active.FetchSub(1);
        return false;
    }
    return true;
}

void DevFsNode::Leave() const {
    m_active.FetchSub(1);
}

FsResult<std::uint64_t> DevFsNode::Read(std::uint64_t offset, void* destination,
                                        std::uint64_t length) {
    if (IsDirectory()) {
        return lib::Err(FsError::IsADirectory);
    }
    if (m_interface == Interface::None) {
        return lib::Err(FsError::NotSupported);
    }
    if (length == 0) {
        return lib::Ok(std::uint64_t{0});
    }
    if (!Enter()) {
        return lib::Err(FsError::NoDevice);
    }

    FsResult<std::uint64_t> result = lib::Ok(std::uint64_t{0});
    if (IsBlock()) {
        result = ReadBlock(offset, destination, length);
    } else {
        // Un flux n'a pas de position : le curseur du fichier ouvert est ignoré.
        const auto read = m_char->Read(
            lib::Span<std::uint8_t>{static_cast<std::uint8_t*>(destination),
                                    static_cast<std::size_t>(length)});
        result = read.IsOk() ? FsResult<std::uint64_t>{lib::Ok(std::uint64_t{read.Value()})}
                             : FsResult<std::uint64_t>{lib::Err(ToFsError(read.Error()))};
    }

    Leave();
    return result;
}

FsStatus DevFsNode::Sync() {
    if (!IsBlock()) {
        return {};
    }
    if (!Enter()) {
        return lib::Err(FsError::NoDevice);
    }
    const auto flushed = m_block->Flush();
    Leave();
    if (flushed.IsError()) {
        return lib::Err(FsError::IoError);
    }
    return {};
}

FsResult<std::uint64_t> DevFsNode::Write(std::uint64_t offset, const void* source,
                                         std::uint64_t length) {
    if (IsDirectory()) {
        return lib::Err(FsError::IsADirectory);
    }
    if (m_interface == Interface::None) {
        return lib::Err(FsError::NotSupported);
    }
    if (length == 0) {
        return lib::Ok(std::uint64_t{0});
    }
    if (!Enter()) {
        return lib::Err(FsError::NoDevice);
    }

    FsResult<std::uint64_t> result = lib::Ok(std::uint64_t{0});
    if (IsBlock()) {
        result = WriteBlock(offset, source, length);
    } else {
        const auto written = m_char->Write(
            lib::Span<const std::uint8_t>{static_cast<const std::uint8_t*>(source),
                                          static_cast<std::size_t>(length)});
        result = written.IsOk()
                     ? FsResult<std::uint64_t>{lib::Ok(std::uint64_t{written.Value()})}
                     : FsResult<std::uint64_t>{lib::Err(ToFsError(written.Error()))};
    }

    Leave();
    return result;
}

FsResult<std::uint64_t> DevFsNode::ReadBlock(std::uint64_t offset, void* destination,
                                             std::uint64_t length) {
    const std::uint64_t block_size = m_block->BlockSize();
    if (block_size == 0 || offset % block_size != 0 || length % block_size != 0) {
        return lib::Err(FsError::InvalidArgument);
    }

    // Lire au-delà de la fin n'est pas une erreur, comme pour un fichier : on
    // rend ce qui existe, et zéro signale le bout.
    const std::uint64_t capacity = m_block->Capacity();
    if (offset >= capacity) {
        return lib::Ok(std::uint64_t{0});
    }
    const std::uint64_t available = capacity - offset;
    const std::uint64_t total     = (length < available) ? length : available;

    const auto read = m_block->ReadBlocks(
        offset / block_size,
        lib::Span<std::uint8_t>{static_cast<std::uint8_t*>(destination),
                                static_cast<std::size_t>(total)});
    if (read.IsError()) {
        return lib::Err(ToFsError(read.Error()));
    }
    return lib::Ok(total);
}

FsResult<std::uint64_t> DevFsNode::WriteBlock(std::uint64_t offset, const void* source,
                                              std::uint64_t length) {
    const std::uint64_t block_size = m_block->BlockSize();
    if (block_size == 0 || offset % block_size != 0 || length % block_size != 0) {
        return lib::Err(FsError::InvalidArgument);
    }

    // Écrire au-delà de la fin, en revanche, en est une : le support ne
    // grandit pas. Une écriture qui déborde est écourtée, la suivante refusée.
    const std::uint64_t capacity = m_block->Capacity();
    if (offset >= capacity) {
        return lib::Err(FsError::NoSpace);
    }
    const std::uint64_t available = capacity - offset;
    const std::uint64_t total     = (length < available) ? length : available;

    const auto written = m_block->WriteBlocks(
        offset / block_size,
        lib::Span<const std::uint8_t>{static_cast<const std::uint8_t*>(source),
                                      static_cast<std::size_t>(total)});
    if (written.IsError()) {
        return lib::Err(ToFsError(written.Error()));
    }
    return lib::Ok(total);
}

FsStatus DevFsNode::Truncate(std::uint64_t /*length*/) {
    if (IsDirectory()) {
        return lib::Err(FsError::IsADirectory);
    }
    // La taille d'un périphérique est celle du matériel.
    return lib::Err(FsError::NotSupported);
}

FsResult<Inode*> DevFsNode::Lookup(lib::StringView name) {
    if (!IsDirectory()) {
        return lib::Err(FsError::NotADirectory);
    }
    DevFsNode** slot = m_owner->FindSlot(name);
    if (slot == nullptr) {
        return lib::Err(FsError::NotFound);
    }
    return lib::Ok(static_cast<Inode*>(*slot));
}

FsResult<Inode*> DevFsNode::Create(lib::StringView /*name*/, NodeKind /*kind*/) {
    if (!IsDirectory()) {
        return lib::Err(FsError::NotADirectory);
    }
    // Un nœud naît d'un pilote qui se saisit d'un périphérique, jamais d'un
    // appel : il n'aurait personne pour répondre à ses lectures.
    return lib::Err(FsError::PermissionDenied);
}

FsResult<Inode*> DevFsNode::CreateSymlink(lib::StringView name, lib::StringView target) {
    if (!IsDirectory()) {
        return lib::Err(FsError::NotADirectory);
    }
    if (target.IsEmpty() || target.GetLength() >= MAX_PATH) {
        return lib::Err(FsError::InvalidPath);
    }

    const auto inserted = m_owner->Insert(name, NodeKind::SymLink);
    if (inserted.IsError()) {
        return lib::Err(inserted.Error());
    }

    DevFsNode* link = inserted.Value();
    memcpy(link->m_target, target.GetData(), target.GetLength());
    link->m_target[target.GetLength()] = '\0';
    link->m_target_length              = target.GetLength();
    return lib::Ok(static_cast<Inode*>(link));
}

FsStatus DevFsNode::Unlink(lib::StringView name) {
    if (!IsDirectory()) {
        return lib::Err(FsError::NotADirectory);
    }
    DevFsNode** slot = m_owner->FindSlot(name);
    if (slot == nullptr) {
        return lib::Err(FsError::NotFound);
    }

    // Un lien s'efface librement ; un nœud de périphérique appartient au
    // pilote qui l'a publié, et lui seul le retire, par Withdraw.
    DevFsNode* node = *slot;
    if (!node->IsSymlink()) {
        return lib::Err(FsError::PermissionDenied);
    }

    *slot = nullptr;
    node->RemoveLink();
    if (node->Links() == 0 && node->References() == 0) {
        m_owner->DestroyNode(*node);
    }
    return {};
}

lib::Option<DirectoryEntry> DevFsNode::ReadDir(std::size_t index) {
    if (!IsDirectory()) {
        return lib::NONE;
    }

    std::size_t seen = 0;
    for (DevFsNode* entry : m_owner->m_entries) {
        if (entry == nullptr) {
            continue;
        }
        if (seen == index) {
            return lib::Some{DirectoryEntry{entry->Name(), entry->Kind()}};
        }
        ++seen;
    }
    return lib::NONE;
}

FsResult<lib::StringView> DevFsNode::ReadLink() const {
    if (!IsSymlink()) {
        return lib::Err(FsError::NotSupported);
    }
    return lib::Ok(lib::StringView{m_target, m_target_length});
}

// ============================================================================
// PILOTE
// ============================================================================

DevFs::DevFs() {
    m_root = TryNew<DevFsNode>(*this, NodeKind::Directory);
    if (m_root != nullptr) {
        // La racine porte un nom — celui que le montage lui donne — et ne doit
        // jamais s'effacer d'elle-même quand le dernier détenteur la relâche.
        m_root->AddLink();
    }
}

DevFs::~DevFs() {
    for (DevFsNode*& entry : m_entries) {
        if (entry != nullptr) {
            DevFsNode* node = entry;
            entry           = nullptr;
            node->RemoveLink();
            DestroyNode(*node);
        }
    }
    TryDelete(m_root);
}

void DevFs::Destroy(Inode& node) {
    DestroyNode(static_cast<DevFsNode&>(node));
}

void DevFs::DestroyNode(DevFsNode& node) {
    TryDelete(&node);
}

DevFsNode** DevFs::FindSlot(lib::StringView name) {
    for (DevFsNode*& entry : m_entries) {
        if (entry != nullptr && entry->Name() == name) {
            return &entry;
        }
    }
    return nullptr;
}

std::size_t DevFs::NodeCount() const {
    std::size_t count = 0;
    for (const DevFsNode* entry : m_entries) {
        if (entry != nullptr) {
            ++count;
        }
    }
    return count;
}

FsResult<DevFsNode*> DevFs::Insert(lib::StringView name, NodeKind kind) {
    if (!ValidName(name)) {
        return lib::Err(FsError::InvalidPath);
    }
    if (FindSlot(name) != nullptr) {
        return lib::Err(FsError::AlreadyExists);
    }

    DevFsNode** free_slot = nullptr;
    for (DevFsNode*& entry : m_entries) {
        if (entry == nullptr) {
            free_slot = &entry;
            break;
        }
    }
    if (free_slot == nullptr) {
        return lib::Err(FsError::NoSpace);
    }

    DevFsNode* node = TryNew<DevFsNode>(*this, kind);
    if (node == nullptr) {
        return lib::Err(FsError::NoSpace);
    }

    memcpy(node->m_name, name.GetData(), name.GetLength());
    node->m_name[name.GetLength()] = '\0';
    node->m_name_length            = name.GetLength();
    node->AddLink();

    *free_slot = node;
    return lib::Ok(node);
}

FsResult<Publication> DevFs::Publish(lib::StringView name, dev::CharDevice& device) {
    {
        const memory::LockGuard guard(VirtualFileSystem().NamespaceLock());

        const auto inserted = Insert(name, NodeKind::Device);
        if (inserted.IsError()) {
            return lib::Err(inserted.Error());
        }
        inserted.Value()->m_interface = DevFsNode::Interface::Char;
        inserted.Value()->m_char      = &device;
    }
    return lib::Ok(Publication{*this, name});
}

FsResult<Publication> DevFs::Publish(lib::StringView name, dev::BlockDevice& device) {
    {
        const memory::LockGuard guard(VirtualFileSystem().NamespaceLock());

        const auto inserted = Insert(name, NodeKind::Device);
        if (inserted.IsError()) {
            return lib::Err(inserted.Error());
        }
        inserted.Value()->m_interface = DevFsNode::Interface::Block;
        inserted.Value()->m_block     = &device;
    }
    return lib::Ok(Publication{*this, name});
}

FsResult<Publication> DevFs::Alias(lib::StringView name, lib::StringView target) {
    {
        const memory::LockGuard guard(VirtualFileSystem().NamespaceLock());

        const auto created = m_root->CreateSymlink(name, target);
        if (created.IsError()) {
            return lib::Err(created.Error());
        }
    }
    return lib::Ok(Publication{*this, name});
}

// ============================================================================
// PUBLICATION
// ============================================================================

Publication::Publication(DevFs& owner, lib::StringView name) : m_owner(&owner) {
    // Le nom a déjà été accepté par Insert, qui refuse tout ce qui dépasse
    // MAX_NAME : il tient forcément.
    m_name.Append(name);
}

Publication::Publication(Publication&& other) noexcept
    : m_owner(other.m_owner), m_name(other.m_name) {
    other.m_owner = nullptr;
}

Publication& Publication::operator=(Publication&& other) noexcept {
    if (this != &other) {
        Reset();
        m_owner       = other.m_owner;
        m_name        = other.m_name;
        other.m_owner = nullptr;
    }
    return *this;
}

void Publication::Reset() {
    if (m_owner != nullptr) {
        DevFs* owner = m_owner;
        m_owner      = nullptr;
        (void)owner->Withdraw(m_name.View());
    }
}

FsStatus DevFs::Withdraw(lib::StringView name) {
    DevFsNode* node = nullptr;
    {
        const memory::LockGuard guard(VirtualFileSystem().NamespaceLock());

        DevFsNode** slot = FindSlot(name);
        if (slot == nullptr) {
            return lib::Err(FsError::NotFound);
        }
        node  = *slot;
        *slot = nullptr;

        // Plus aucune opération ne peut entrer à partir d'ici. Une référence
        // est prise pour la durée de l'attente : sans elle, le dernier fichier
        // ouvert pourrait se fermer et détruire le nœud sous nos yeux.
        node->m_detached.Store(true);
        node->Acquire();
        node->RemoveLink();
    }

    // L'attente se fait verrou rendu et interruptions ouvertes : l'opération
    // attendue peut appartenir à un fil préempté sur ce même cœur, qui ne
    // reprendrait jamais la main sous un verrou masquant.
    while (node->m_active.Load() != 0) {
        HAL::CPU::Relax();
    }

    const memory::LockGuard guard(VirtualFileSystem().NamespaceLock());
    node->m_char  = nullptr;
    node->m_block = nullptr;
    if (node->Release() == 0 && node->Links() == 0) {
        DestroyNode(*node);
    }
    return {};
}

// ============================================================================
// MISE EN SERVICE
// ============================================================================

FsStatus InitialiseDeviceFileSystem() {
    if (g_devfs != nullptr) {
        return lib::Err(FsError::InvalidState);
    }

    g_devfs = new (static_cast<void*>(g_devfs_storage)) DevFs();
    if (!g_devfs->IsReady()) {
        return lib::Err(FsError::NoSpace);
    }

    const auto directory = VirtualFileSystem().MakeDirectory("/dev");
    if (directory.IsError() && directory.Error() != FsError::AlreadyExists) {
        return directory;
    }
    return VirtualFileSystem().Mount("/dev", *g_devfs);
}

dev::DeviceError ToDeviceError(FsError error) {
    switch (error) {
    case FsError::AlreadyExists:   return dev::DeviceError::AlreadyExists;
    case FsError::NoSpace:         return dev::DeviceError::NoSpace;
    case FsError::InvalidPath:
    case FsError::InvalidArgument: return dev::DeviceError::InvalidArgument;
    case FsError::NotFound:
    case FsError::NoDevice:        return dev::DeviceError::NotFound;
    case FsError::IoError:         return dev::DeviceError::HardwareError;
    default:                       return dev::DeviceError::NotSupported;
    }
}

DevFs& DeviceFileSystem() {
    KERNEL_REQUIRE(g_devfs != nullptr, "DeviceFileSystem : devfs non initialisé");
    return *g_devfs;
}

} // namespace aura::kernel::fs
