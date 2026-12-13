/**
 * @file test_store.cpp
 * @brief Magasin persistant : validation atomique, relecture, repli, rename.
 *
 * Exerce `fs::Store` sur `/dev/ram0`, monte sous `/store-test`, pour ne pas
 * toucher a `/etc` ni au disque virtio du systeme.
 */

#include "fs/store.hpp"
#include "fs/tmpfs.hpp"
#include "fs/vfs.hpp"
#include "kernel/memory.hpp"
#include "memory/pma/zone.hpp"
#include "test/framework.hpp"

namespace {

    using aura::kernel::fs::FsError;
    using aura::kernel::fs::OpenMode;
    using aura::kernel::fs::Store;
    using aura::kernel::fs::StoreState;
    using aura::kernel::fs::Tmpfs;
    using aura::kernel::lib::StringView;

    constexpr StringView MOUNT{"/store-test"};
    constexpr StringView DEVICE{"/dev/ram0"};

    alignas(Tmpfs) std::uint8_t g_tmpfs_storage[sizeof(Tmpfs)];

    aura::kernel::fs::Vfs& Vfs() { return aura::kernel::fs::VirtualFileSystem(); }

    Tmpfs* MountFresh() {
        auto* tmpfs = new (static_cast<void*>(g_tmpfs_storage))
            Tmpfs(aura::kernel::memory::PhysicalMemory(), 64);
        if (!tmpfs->IsReady() || Vfs().Mount(MOUNT, *tmpfs).IsError()) return nullptr;
        return tmpfs;
    }

    void Release(Tmpfs* tmpfs) {
        (void)Vfs().Unmount(MOUNT);
        if (tmpfs != nullptr) tmpfs->~Tmpfs();
    }

    bool WriteText(StringView path, StringView text) {
        (void)Vfs().Remove(path);
        auto file = Vfs().Create(path, OpenMode::ReadWrite);
        if (file.IsError()) return false;
        return file.Value().Write(text.GetData(), text.GetLength()).IsOk();
    }

    bool HasText(StringView path, StringView text) {
        auto file = Vfs().Open(path, OpenMode::Read);
        if (file.IsError()) return false;
        char buffer[64]{};
        const auto read = file.Value().Read(buffer, sizeof(buffer));
        return read.IsOk() && StringView{buffer, static_cast<std::size_t>(read.Value())} == text;
    }

    bool WriteZeros(std::uint64_t sector) {
        std::uint8_t zeros[512]{};
        auto disk = Vfs().Open(DEVICE, OpenMode::ReadWrite);
        if (disk.IsError()) return false;
        disk.Value().Seek(sector * 512);
        return disk.Value().Write(zeros, sizeof(zeros)).IsOk();
    }

} /* namespace */

REGISTER_TEST(store, validation_relecture_et_repli, aura::kernel::test::Phase::Late, 40) {
    KTEST_ASSERT_TRUE(Vfs().Stat(DEVICE).IsOk());
    // En-tetes effaces : le magasin part vierge.
    KTEST_ASSERT_TRUE(WriteZeros(1) && WriteZeros(2));

    Tmpfs* tmpfs = MountFresh();
    KTEST_ASSERT_TRUE(tmpfs != nullptr);
    {
        Store store{DEVICE, MOUNT};
        KTEST_ASSERT_TRUE(store.Attach().IsOk());
        KTEST_ASSERT_TRUE(store.Load().IsOk());
        KTEST_EXPECT_EQ(store.Status().state, StoreState::Fresh);

        KTEST_ASSERT_TRUE(Vfs().MakeDirectory("/store-test/aura").IsOk());
        KTEST_ASSERT_TRUE(WriteText("/store-test/aura/users", "alice:admin"));
        KTEST_ASSERT_TRUE(WriteText("/store-test/version", "v1"));
        KTEST_ASSERT_TRUE(store.Commit().IsOk());
        KTEST_EXPECT_EQ(store.Status().sequence, std::uint64_t{1});

        KTEST_ASSERT_TRUE(WriteText("/store-test/version", "v2"));
        KTEST_ASSERT_TRUE(store.Commit().IsOk());
        KTEST_EXPECT_EQ(store.Status().sequence, std::uint64_t{2});
        KTEST_EXPECT_EQ(store.Status().commits, std::uint32_t{2});
    }
    Release(tmpfs);

    // Redemarrage simule : un tmpfs neuf, rempli depuis le disque.
    tmpfs = MountFresh();
    KTEST_ASSERT_TRUE(tmpfs != nullptr);
    std::uint64_t slot_sectors = 0;
    {
        Store store{DEVICE, MOUNT};
        KTEST_ASSERT_TRUE(store.Attach().IsOk());
        KTEST_ASSERT_TRUE(store.Load().IsOk());
        KTEST_EXPECT_EQ(store.Status().state, StoreState::Loaded);
        KTEST_EXPECT_EQ(store.Status().sequence, std::uint64_t{2});
        KTEST_EXPECT_TRUE(HasText("/store-test/version", "v2"));
        KTEST_EXPECT_TRUE(HasText("/store-test/aura/users", "alice:admin"));
        slot_sectors = store.Status().capacity / 512;
    }
    Release(tmpfs);

    // Image la plus recente abimee (emplacement 1) : l'ancienne l'emporte.
    KTEST_ASSERT_TRUE(WriteZeros(512 + slot_sectors));
    tmpfs = MountFresh();
    KTEST_ASSERT_TRUE(tmpfs != nullptr);
    {
        Store store{DEVICE, MOUNT};
        KTEST_ASSERT_TRUE(store.Attach().IsOk());
        KTEST_ASSERT_TRUE(store.Load().IsOk());
        KTEST_EXPECT_EQ(store.Status().sequence, std::uint64_t{1});
        KTEST_EXPECT_TRUE(HasText("/store-test/version", "v1"));
    }
    Release(tmpfs);
}

REGISTER_TEST(store, rename_remplace_atomiquement, aura::kernel::test::Phase::Late, 41) {
    Tmpfs* tmpfs = MountFresh();
    KTEST_ASSERT_TRUE(tmpfs != nullptr);
    KTEST_ASSERT_TRUE(WriteText("/store-test/settings.json", "ancien"));
    KTEST_ASSERT_TRUE(WriteText("/store-test/settings.json.tmp", "nouveau"));
    KTEST_ASSERT_TRUE(Vfs().Rename("/store-test/settings.json.tmp", "/store-test/settings.json").IsOk());
    KTEST_EXPECT_TRUE(HasText("/store-test/settings.json", "nouveau"));
    KTEST_EXPECT_EQ(Vfs().Stat("/store-test/settings.json.tmp").Error(), FsError::NotFound);
    // Vers un nom libre, puis entre montages differents : refuse.
    KTEST_EXPECT_TRUE(Vfs().Rename("/store-test/settings.json", "/store-test/autre").IsOk());
    KTEST_EXPECT_TRUE(HasText("/store-test/autre", "nouveau"));
    KTEST_EXPECT_EQ(Vfs().Rename("/store-test/autre", "/dev/autre").Error(), FsError::NotSupported);
    KTEST_EXPECT_EQ(Vfs().Rename("/store-test/absent", "/store-test/x").Error(), FsError::NotFound);
    Release(tmpfs);
}
