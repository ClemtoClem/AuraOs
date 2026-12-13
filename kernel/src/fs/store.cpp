#include "fs/store.hpp"

#include "fs/path.hpp"
#include "fs/tmpfs.hpp"
#include "fs/vfs.hpp"
#include "kernel/memory.hpp"
#include "lib/crc32.hpp"
#include "sched/runtime.hpp"

namespace aura::kernel::fs {

namespace {

    constexpr std::uint32_t SECTOR = 512;
    constexpr std::uint64_t FIRST_HEADER = 1;
    constexpr std::uint64_t DATA_START = 512;
    /// Un emplacement plus petit ne vaut pas la peine : 32 Kio.
    constexpr std::uint64_t MIN_SLOT_SECTORS = 64;
    /// Plafond d'un emplacement : le tampon de validation est alloué d'un bloc.
    constexpr std::uint64_t MAX_SLOT_SECTORS = 8192;  // 4 Mio
    constexpr std::uint32_t MAX_STORE_DEPTH = 8;

    constexpr char MAGIC[8] = {'A', 'U', 'R', 'A', 'S', 'T', 'O', '1'};
    constexpr std::uint32_t VERSION = 1;

    enum RecordKind : std::uint8_t { END = 0, DIRECTORY = 1, FILE = 2 };
    constexpr std::size_t RECORD_HEADER = 1 + 2 + 4;

    void Put16(std::uint8_t* target, std::uint16_t value) {
        target[0] = static_cast<std::uint8_t>(value);
        target[1] = static_cast<std::uint8_t>(value >> 8);
    }
    void Put32(std::uint8_t* target, std::uint32_t value) {
        for (int index = 0; index < 4; ++index) {
            target[index] = static_cast<std::uint8_t>(value >> (8 * index));
        }
    }
    [[nodiscard]] std::uint16_t Get16(const std::uint8_t* source) {
        return static_cast<std::uint16_t>(source[0] | (source[1] << 8));
    }
    [[nodiscard]] std::uint32_t Get32(const std::uint8_t* source) {
        std::uint32_t value = 0;
        for (int index = 3; index >= 0; --index) {
            value = (value << 8) | source[index];
        }
        return value;
    }

    /// Verrou du magasin. Une validation fait des entrées/sorties disque :
    /// un verrou tournant y masquerait les interruptions pendant des
    /// millisecondes. On cède donc le processeur en attendant.
    class StoreLock {
    public:
        StoreLock() {
            while (__atomic_exchange_n(&s_taken, true, __ATOMIC_ACQUIRE)) {
                (void)sched::Yield();
            }
        }
        ~StoreLock() { __atomic_store_n(&s_taken, false, __ATOMIC_RELEASE); }
        StoreLock(const StoreLock&) = delete;
        StoreLock& operator=(const StoreLock&) = delete;

    private:
        static inline bool s_taken = false;
    };

    /// Concatène le montage et un chemin relatif. @returns la longueur, 0 si trop long.
    std::size_t Join(lib::StringView mount, const char* relative, std::size_t length,
                     char (&output)[MAX_PATH + 1]) {
        const std::size_t base = mount.GetLength();
        const std::size_t total = base + (length != 0 ? 1 + length : 0);
        if (total > MAX_PATH) return 0;
        for (std::size_t index = 0; index < base; ++index) output[index] = mount[index];
        std::size_t cursor = base;
        if (length != 0) {
            output[cursor++] = '/';
            for (std::size_t index = 0; index < length; ++index) output[cursor++] = relative[index];
        }
        output[cursor] = '\0';
        return cursor;
    }

} /* namespace */

const char* Describe(StoreState state) {
    switch (state) {
    case StoreState::Absent: return "absent";
    case StoreState::Volatile: return "volatil";
    case StoreState::Fresh: return "vierge";
    case StoreState::Loaded: return "charge";
    }
    return "?";
}

struct Store::Header {
    char magic[8];
    std::uint32_t version;
    std::uint32_t slot;
    std::uint64_t sequence;
    std::uint64_t length;
    std::uint32_t payload_crc;
    std::uint32_t header_crc;
};

FsStatus Store::CheckLayout() {
    static_assert(sizeof(Header) <= SECTOR, "un en-tete tient dans un secteur");
    return {};
}


Store::Store(lib::StringView device, lib::StringView mount) : m_device(device), m_mount(mount) {}

FsStatus Store::ReadSectors(std::uint64_t first, void* destination, std::uint64_t bytes) {
    auto file = VirtualFileSystem().Open(m_device, OpenMode::Read);
    if (file.IsError()) return lib::Err(file.Error());
    file.Value().Seek(first * SECTOR);
    const auto read = file.Value().Read(destination, bytes);
    if (read.IsError()) return lib::Err(read.Error());
    if (read.Value() != bytes) return lib::Err(FsError::IoError);
    return {};
}

FsStatus Store::WriteSectors(std::uint64_t first, const void* source, std::uint64_t bytes) {
    auto file = VirtualFileSystem().Open(m_device, OpenMode::ReadWrite);
    if (file.IsError()) return lib::Err(file.Error());
    file.Value().Seek(first * SECTOR);
    const auto written = file.Value().Write(source, bytes);
    if (written.IsError()) return lib::Err(written.Error());
    if (written.Value() != bytes) return lib::Err(FsError::IoError);
    return {};
}

FsStatus Store::FlushDevice() {
    auto file = VirtualFileSystem().Open(m_device, OpenMode::ReadWrite);
    if (file.IsError()) return lib::Err(file.Error());
    return file.Value().Sync();
}

FsStatus Store::Attach() {
    const auto attributes = VirtualFileSystem().Stat(m_device);
    if (attributes.IsError() || attributes.Value().kind != NodeKind::Device) {
        return lib::Err(FsError::NoDevice);
    }
    const std::uint64_t sectors = attributes.Value().size / SECTOR;
    if (sectors < DATA_START + 2 * MIN_SLOT_SECTORS) {
        return lib::Err(FsError::NoSpace);
    }
    std::uint64_t slot = (sectors - DATA_START) / 2;
    if (slot > MAX_SLOT_SECTORS) slot = MAX_SLOT_SECTORS;
    m_slot_sectors = slot;
    m_status.capacity = slot * SECTOR;
    if (m_image == nullptr) {
        m_image = static_cast<std::uint8_t*>(malloc(static_cast<std::size_t>(m_status.capacity)));
        if (m_image == nullptr) return lib::Err(FsError::NoSpace);
    }
    return {};
}

bool Store::ReadHeader(std::uint32_t slot, Header& header) {
    alignas(8) std::uint8_t sector[SECTOR];
    if (ReadSectors(FIRST_HEADER + slot, sector, SECTOR).IsError()) return false;
    memcpy(&header, sector, sizeof(header));
    if (memcmp(header.magic, MAGIC, sizeof(MAGIC)) != 0) return false;
    if (header.version != VERSION || header.slot != slot) return false;
    const std::uint32_t stored = header.header_crc;
    Header copy = header;
    copy.header_crc = 0;
    if (lib::Crc32(&copy, sizeof(copy)) != stored) return false;
    return header.length <= m_status.capacity;
}

FsStatus Store::LoadSlot(const Header& header) {
    const std::uint64_t bytes = ((header.length + SECTOR - 1) / SECTOR) * SECTOR;
    if (bytes != 0) {
        const auto read = ReadSectors(DATA_START + header.slot * m_slot_sectors, m_image, bytes);
        if (read.IsError()) return read;
    }
    if (lib::Crc32(m_image, static_cast<std::size_t>(header.length)) != header.payload_crc) {
        return lib::Err(FsError::IoError);
    }
    return Restore(m_image, header.length);
}

FsStatus Store::Restore(const std::uint8_t* image, std::uint64_t length) {
    std::uint64_t offset = 0;
    while (offset + RECORD_HEADER <= length) {
        const std::uint8_t kind = image[offset];
        if (kind == END) return {};
        const std::uint16_t path_length = Get16(image + offset + 1);
        const std::uint32_t data_length = Get32(image + offset + 3);
        offset += RECORD_HEADER;
        if (path_length == 0 || offset + path_length + data_length > length) {
            return lib::Err(FsError::IoError);
        }
        char path[MAX_PATH + 1];
        const std::size_t joined =
            Join(m_mount, reinterpret_cast<const char*>(image + offset), path_length, path);
        offset += path_length;
        if (joined == 0) return lib::Err(FsError::InvalidPath);
        const lib::StringView view{path, joined};
        if (kind == DIRECTORY) {
            const auto made = VirtualFileSystem().MakeDirectory(view);
            if (made.IsError() && made.Error() != FsError::AlreadyExists) return made;
        } else if (kind == FILE) {
            auto file = VirtualFileSystem().Create(view, OpenMode::ReadWrite);
            if (file.IsError()) return lib::Err(file.Error());
            if (data_length != 0) {
                const auto written = file.Value().Write(image + offset, data_length);
                if (written.IsError()) return lib::Err(written.Error());
            }
        } else {
            return lib::Err(FsError::IoError);
        }
        offset += data_length;
    }
    return {};
}

FsStatus Store::Load() {
    const StoreLock lock;
    Header headers[2]{};
    bool valid[2] = {ReadHeader(0, headers[0]), ReadHeader(1, headers[1])};
    // La plus récente d'abord ; l'autre sert de repli si son image est abîmée.
    std::uint32_t order[2] = {0, 1};
    if (valid[0] && valid[1] && headers[1].sequence > headers[0].sequence) {
        order[0] = 1;
        order[1] = 0;
    } else if (!valid[0] && valid[1]) {
        order[0] = 1;
        order[1] = 0;
    }
    for (const std::uint32_t slot : order) {
        if (!valid[slot]) continue;
        if (LoadSlot(headers[slot]).IsOk()) {
            m_active_slot = slot;
            m_status.sequence = headers[slot].sequence;
            m_status.used = headers[slot].length;
            m_status.state = StoreState::Loaded;
            return {};
        }
    }
    // Aucune image : premier démarrage. La séquence repart au-dessus de tout
    // en-tête lisible, pour que la première validation l'emporte.
    m_status.sequence = 0;
    for (std::uint32_t slot = 0; slot < 2; ++slot) {
        if (valid[slot] && headers[slot].sequence > m_status.sequence) {
            m_status.sequence = headers[slot].sequence;
        }
    }
    m_status.state = StoreState::Fresh;
    return {};
}

FsStatus Store::Serialise(char* relative, std::size_t length, std::uint64_t& offset,
                          std::uint32_t depth) {
    if (depth > MAX_STORE_DEPTH) return lib::Err(FsError::InvalidPath);
    char directory[MAX_PATH + 1];
    const std::size_t directory_length = Join(m_mount, relative, length, directory);
    if (directory_length == 0) return lib::Err(FsError::InvalidPath);

    for (std::size_t index = 0;; ++index) {
        const auto entry =
            VirtualFileSystem().ReadDirectory(lib::StringView{directory, directory_length}, index);
        if (entry.IsError()) return lib::Err(entry.Error());
        if (entry.Value().IsNone()) break;
        const DirectoryEntry& value = entry.Value().Unwrap();
        if (value.kind != NodeKind::File && value.kind != NodeKind::Directory) continue;

        // Chemin relatif de l'entrée, construit en place dans `relative`.
        const std::size_t name_length = value.name.GetLength();
        const std::size_t child_length = length + (length != 0 ? 1 : 0) + name_length;
        if (child_length > MAX_PATH - m_mount.GetLength() - 1) return lib::Err(FsError::InvalidPath);
        std::size_t cursor = length;
        if (length != 0) relative[cursor++] = '/';
        for (std::size_t c = 0; c < name_length; ++c) relative[cursor++] = value.name[c];
        relative[cursor] = '\0';

        std::uint64_t data_length = 0;
        char absolute[MAX_PATH + 1];
        const std::size_t absolute_length = Join(m_mount, relative, child_length, absolute);
        if (value.kind == NodeKind::File) {
            const auto attributes =
                VirtualFileSystem().Stat(lib::StringView{absolute, absolute_length});
            if (attributes.IsError()) return lib::Err(attributes.Error());
            data_length = attributes.Value().size;
        }
        if (offset + RECORD_HEADER + child_length + data_length + 1 > m_status.capacity) {
            return lib::Err(FsError::NoSpace);
        }
        std::uint8_t* record = m_image + offset;
        record[0] = value.kind == NodeKind::File ? FILE : DIRECTORY;
        Put16(record + 1, static_cast<std::uint16_t>(child_length));
        Put32(record + 3, static_cast<std::uint32_t>(data_length));
        memcpy(record + RECORD_HEADER, relative, child_length);
        offset += RECORD_HEADER + child_length;
        if (value.kind == NodeKind::File) {
            if (data_length != 0) {
                auto file = VirtualFileSystem().Open(lib::StringView{absolute, absolute_length},
                                                     OpenMode::Read);
                if (file.IsError()) return lib::Err(file.Error());
                const auto read = file.Value().Read(m_image + offset, data_length);
                if (read.IsError()) return lib::Err(read.Error());
                if (read.Value() != data_length) return lib::Err(FsError::IoError);
            }
            offset += data_length;
        } else {
            // Le répertoire avant son contenu : la restauration le crée d'abord.
            const auto nested = Serialise(relative, child_length, offset, depth + 1);
            if (nested.IsError()) return nested;
        }
        relative[length] = '\0';
    }
    return {};
}

FsStatus Store::Commit() {
    const StoreLock lock;
    if (m_image == nullptr || m_slot_sectors == 0) return lib::Err(FsError::NoDevice);

    char relative[MAX_PATH + 1]{};
    std::uint64_t length = 0;
    FsStatus serialised = Serialise(relative, 0, length, 0);
    if (serialised.IsError()) {
        ++m_status.failures;
        return serialised;
    }
    m_image[length++] = END;

    const std::uint32_t slot = m_active_slot ^ 1u;
    const std::uint64_t bytes = ((length + SECTOR - 1) / SECTOR) * SECTOR;
    for (std::uint64_t index = length; index < bytes; ++index) m_image[index] = 0;

    Header header{};
    memcpy(header.magic, MAGIC, sizeof(MAGIC));
    header.version = VERSION;
    header.slot = slot;
    header.sequence = m_status.sequence + 1;
    header.length = length;
    header.payload_crc = lib::Crc32(m_image, static_cast<std::size_t>(length));
    header.header_crc = 0;
    header.header_crc = lib::Crc32(&header, sizeof(header));
    alignas(8) std::uint8_t sector[SECTOR]{};
    memcpy(sector, &header, sizeof(header));

    // Image, barrière, en-tête, barrière : l'en-tête n'atteint le disque
    // qu'après une image complète.
    FsStatus status = WriteSectors(DATA_START + slot * m_slot_sectors, m_image, bytes);
    if (status.IsOk()) status = FlushDevice();
    if (status.IsOk()) status = WriteSectors(FIRST_HEADER + slot, sector, SECTOR);
    if (status.IsOk()) status = FlushDevice();
    if (status.IsError()) {
        ++m_status.failures;
        return status;
    }
    m_active_slot = slot;
    m_status.sequence = header.sequence;
    m_status.used = length;
    ++m_status.commits;
    if (m_status.state == StoreState::Fresh) m_status.state = StoreState::Loaded;
    return {};
}

// ============================================================================
// INSTANCE DU SYSTEME : /etc
// ============================================================================

namespace {

    constexpr lib::StringView MOUNT{"/etc"};
    /// 4 Mio de contenu : bien au-dessus d'un emplacement sur le disque de 1 Mio.
    constexpr std::uint64_t QUOTA_PAGES = 1024;

    alignas(Tmpfs) std::uint8_t g_tmpfs_storage[sizeof(Tmpfs)];
    alignas(Store) std::uint8_t g_store_storage[sizeof(Store)];
    Tmpfs* g_tmpfs = nullptr;
    Store* g_store = nullptr;

} /* namespace */

FsStatus InitialisePersistentStore(memory::PhysicalMemoryManager& frames,
                                   lib::StringView device) {
    if (g_store != nullptr) return lib::Err(FsError::InvalidState);
    g_tmpfs = new (static_cast<void*>(g_tmpfs_storage)) Tmpfs(frames, QUOTA_PAGES);
    if (!g_tmpfs->IsReady()) return lib::Err(FsError::NoSpace);
    const auto mounted = VirtualFileSystem().Mount(MOUNT, *g_tmpfs);
    if (mounted.IsError()) return mounted;

    g_store = new (static_cast<void*>(g_store_storage)) Store(device, MOUNT);
    if (g_store->Attach().IsError()) {
        g_store->SetState(StoreState::Volatile);
        return {};
    }
    const auto loaded = g_store->Load();
    if (loaded.IsError()) g_store->SetState(StoreState::Fresh);
    return {};
}

FsStatus CommitPersistentStore() {
    if (g_store == nullptr) return lib::Err(FsError::InvalidState);
    if (g_store->Status().state == StoreState::Volatile) return {};
    return g_store->Commit();
}

bool IsPersistentPath(lib::StringView path) {
    const std::size_t length = MOUNT.GetLength();
    if (path.GetLength() < length) return false;
    for (std::size_t index = 0; index < length; ++index) {
        if (path[index] != MOUNT[index]) return false;
    }
    return path.GetLength() == length || path[length] == '/';
}

StoreStatus PersistentStoreStatus() {
    return g_store != nullptr ? g_store->Status() : StoreStatus{};
}

} /* namespace aura::kernel::fs */
