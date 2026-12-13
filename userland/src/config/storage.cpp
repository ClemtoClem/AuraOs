#include "config/storage.hpp"

#include "sys/abi.hpp"

namespace aura::config {

namespace {

    [[nodiscard]] aura::kernel::sys::Result Stat(aura::kernel::lib::StringView path, aura::kernel::sys::FileStat& stat) {
        return aura::kernel::sys::Invoke(
            aura::kernel::sys::Number::FileStat,
            aura::kernel::sys::Args::Of(reinterpret_cast<std::uintptr_t>(path.Data()), path.Size(),
                                  reinterpret_cast<std::uintptr_t>(&stat)));
    }

    void Fail(aura::kernel::lib::Text* error, aura::kernel::lib::StringView message, aura::kernel::lib::StringView path) {
        if (error == nullptr) return;
        error->Assign(message);
        error->Append(' ');
        error->Append(path);
    }

} /* namespace */

bool ReadFile(aura::kernel::lib::StringView path, char* buffer, std::size_t capacity, std::size_t& length) {
    length = 0;
    aura::kernel::sys::FileStat stat;
    if (!Stat(path, stat).IsOk() || stat.size > capacity) return false;
    std::size_t done = 0;
    while (done < stat.size) {
        std::size_t chunk = static_cast<std::size_t>(stat.size) - done;
        if (chunk > aura::kernel::sys::MAX_IO) chunk = aura::kernel::sys::MAX_IO;
        const auto read = aura::kernel::sys::Invoke(
            aura::kernel::sys::Number::FileRead,
            aura::kernel::sys::Args::Of(reinterpret_cast<std::uintptr_t>(path.Data()), path.Size(), done,
                                  reinterpret_cast<std::uintptr_t>(buffer + done), chunk));
        if (!read.IsOk() || read.value <= 0) return false;
        done += static_cast<std::size_t>(read.value);
    }
    length = done;
    return true;
}

bool WriteAtomic(aura::kernel::lib::StringView path, const void* data, std::size_t size, aura::kernel::lib::Text* error) {
    aura::kernel::lib::BasicText<256> temporary;
    temporary.Assign(path);
    temporary.Append(".tmp");
    if (temporary.Size() != path.Size() + 4) {
        Fail(error, "chemin trop long :", path);
        return false;
    }
    const auto* bytes = static_cast<const char*>(data);

    // 1. Contenu complet dans le temporaire, recree vide.
    (void)RemoveFile(temporary.View());
    std::size_t done = 0;
    do {
        std::size_t chunk = size - done;
        if (chunk > aura::kernel::sys::MAX_IO) chunk = aura::kernel::sys::MAX_IO;
        const auto written = aura::kernel::sys::Invoke(
            aura::kernel::sys::Number::FileWrite,
            aura::kernel::sys::Args::Of(reinterpret_cast<std::uintptr_t>(temporary.CStr()),
                                  temporary.Size(), done,
                                  reinterpret_cast<std::uintptr_t>(bytes + done), chunk, 1));
        if (!written.IsOk() || static_cast<std::size_t>(written.value) != chunk) {
            (void)RemoveFile(temporary.View());
            Fail(error, "ecriture impossible :", temporary.View());
            return false;
        }
        done += chunk;
    } while (done < size);

    // 2. fsync du temporaire (sans effet sur le tmpfs, utile hors magasin).
    (void)aura::kernel::sys::Sync(temporary.CStr(), temporary.Size());

    // 3. Remplacement atomique.
    if (!aura::kernel::sys::Rename(temporary.CStr(), temporary.Size(), path.Data(), path.Size()).IsOk()) {
        (void)RemoveFile(temporary.View());
        Fail(error, "renommage impossible :", path);
        return false;
    }

    // 4. fsync du repertoire parent : valide l'image du magasin.
    std::size_t slash = path.Size();
    while (slash > 0 && path[slash - 1] != '/') --slash;
    const aura::kernel::lib::StringView directory =
        slash > 1 ? path.Sub(0, slash - 1) : aura::kernel::lib::StringView{"/"};
    if (!aura::kernel::sys::Sync(directory.Data(), directory.Size()).IsOk()) {
        Fail(error, "validation sur disque impossible :", path);
        return false;
    }
    return true;
}

bool EnsureDirectory(aura::kernel::lib::StringView path) {
    (void)aura::kernel::sys::Invoke(
        aura::kernel::sys::Number::DirectoryCreate,
        aura::kernel::sys::Args::Of(reinterpret_cast<std::uintptr_t>(path.Data()), path.Size()));
    aura::kernel::sys::FileStat stat;
    return Stat(path, stat).IsOk() && stat.kind == 1;  // fs::NodeKind::Directory
}

bool FileExists(aura::kernel::lib::StringView path) {
    aura::kernel::sys::FileStat stat;
    return Stat(path, stat).IsOk();
}

bool RemoveFile(aura::kernel::lib::StringView path) {
    return aura::kernel::sys::Invoke(
               aura::kernel::sys::Number::FileRemove,
               aura::kernel::sys::Args::Of(reinterpret_cast<std::uintptr_t>(path.Data()), path.Size()))
        .IsOk();
}

StorageState Storage() {
    aura::kernel::sys::StoreInfo info;
    if (!aura::kernel::sys::Store(info).IsOk()) return StorageState::Absent;
    switch (info.state) {
    case 1: return StorageState::Volatile;
    case 2: return StorageState::Fresh;
    case 3: return StorageState::Loaded;
    default: return StorageState::Absent;
    }
}

} /* namespace aura::config */
