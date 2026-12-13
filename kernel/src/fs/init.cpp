#include "fs/init.hpp"

#include "fs/tmpfs.hpp"
#include "fs/vfs.hpp"

namespace aura::kernel::fs {

namespace {

    /// Le tmpfs racine, en .bss : aucun constructeur statique n'est execute par
    /// le noyau, et l'objet est bati explicitement par InitialiseFileSystem.
    alignas(Tmpfs) std::uint8_t g_root_storage[sizeof(Tmpfs)];
    Tmpfs*                      g_root = nullptr;

} /* namespace */

FsStatus InitialiseFileSystem(memory::PhysicalMemoryManager& frames, std::uint64_t quota) {
    if (g_root != nullptr) {
        return lib::Err(FsError::InvalidState);
    }
    if (quota == 0) {
        return lib::Err(FsError::NoSpace);
    }

    g_root = new (static_cast<void*>(g_root_storage)) Tmpfs(frames, quota);
    if (!g_root->IsReady()) {
        // La racine n'a pas pu etre creee : le tas est trop serre pour un
        // système de fichiers, et pretendre le contraire menerait à une faute
        // au premier acces.
        return lib::Err(FsError::NoSpace);
    }

    return VirtualFileSystem().Mount("/", *g_root);
}

Tmpfs& RootFileSystem() {
    KERNEL_REQUIRE(g_root != nullptr, "RootFileSystem : systeme de fichiers non initialise");
    return *g_root;
}

} /* namespace aura::kernel::fs */
