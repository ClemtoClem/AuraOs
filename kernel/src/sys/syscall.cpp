#include "sys/abi.hpp"

#include "audio/audio.hpp"
#include "dev/manager.hpp"
#include "fs/store.hpp"
#include "fs/vfs.hpp"
#include "gfx/framebuffer.hpp"
#include "hal/power.hpp"
#include "hal/cpu.hpp"
#include "hal/timer.hpp"
#include "gfx/output.hpp"
#include "input/input.hpp"
#include "input/queue.hpp"
#include "kernel/console.hpp"
#include "kernel/string.hpp"
#include "memory/pma/zone.hpp"
#include "proc/process.hpp"
#include "sched/runtime.hpp"
#include "cpu/topology.hpp"

namespace aura::kernel::sys {

namespace {

    using Handler = Result (*)(const Args&);

    constexpr std::size_t MAX_PATH = 1024;

    [[nodiscard]] bool Path(const Args& args, std::uint64_t pointer_arg,
                            std::uint64_t length_arg, lib::StringView& path) {
        const auto address = args.a0;
        const auto length = args.a1;
        if (pointer_arg != 0) {
            // Les appels qui déplacent le pointeur de chemin utilisent une
            // convention explicite : a0/a1 restent le chemin, les autres
            // arguments suivent.
            (void)pointer_arg;
        }
        (void)length_arg;
        if (address == 0 || length == 0 || length > MAX_PATH) {
            return false;
        }
        path = lib::StringView{reinterpret_cast<const char*>(
                                   static_cast<std::uintptr_t>(address)),
                               static_cast<std::size_t>(length)};
        return true;
    }

    void CopyName(char* destination, lib::StringView source, std::size_t capacity) {
        if (capacity == 0) {
            return;
        }
        std::size_t count = source.GetLength();
        if (count > capacity - 1) {
            count = capacity - 1;
        }
        for (std::size_t index = 0; index < count; ++index) {
            destination[index] = source[index];
        }
        destination[count] = '\0';
    }

    Result Version(const Args&) {
        return Result::Success(0x0001);
    }

    Result LogText(const Args& args) {
        const auto* text = reinterpret_cast<const char*>(
            static_cast<std::uintptr_t>(args.a0));
        const std::size_t length = static_cast<std::size_t>(args.a1);
        if (text == nullptr || length > 4096) {
            return Result::Failure(Error::InvalidArgument);
        }

        char chunk[129];
        std::size_t written = 0;
        while (written < length) {
            std::size_t count = length - written;
            if (count > 128) {
                count = 128;
            }
            for (std::size_t index = 0; index < count; ++index) {
                chunk[index] = text[written + index];
            }
            chunk[count] = '\0';
            Console::Print(chunk);
            written += count;
        }
        return Result::Success(static_cast<std::int64_t>(length));
    }

    Result Uptime(const Args&) {
        return Result::Success(static_cast<std::int64_t>(HAL::Timer::UptimeMs()));
    }

    Result MemoryInformation(const Args& args) {
        auto* info = reinterpret_cast<MemoryInfo*>(static_cast<std::uintptr_t>(args.a0));
        if (info == nullptr) {
            return Result::Failure(Error::InvalidArgument);
        }
        info->total_pages = memory::PhysicalMemory().TotalPageCount();
        info->free_pages = memory::PhysicalMemory().FreePageCount();
        info->heap_used_bytes = 0;
        return Result::Success();
    }

    Result DisplayInformation(const Args& args) {
        auto* info = reinterpret_cast<gfx::DisplayInfo*>(
            static_cast<std::uintptr_t>(args.a0));
        if (info == nullptr) {
            return Result::Failure(Error::InvalidArgument);
        }
        // Un affichage hote redimensionne (fenetre QEMU) est constate ici :
        // le compositeur relit DisplayInfo regulierement.
        gfx::Screen().PollBackend();
        if (!gfx::Screen().IsReady()) {
            return Result::Failure(Error::NotReady);
        }
        *info = gfx::Screen().Info();
        return Result::Success();
    }

    Result DisplayPresent(const Args& args) {
        const auto* pixels = reinterpret_cast<const void*>(
            static_cast<std::uintptr_t>(args.a0));
        const auto width = static_cast<std::uint32_t>(args.a1);
        const auto height = static_cast<std::uint32_t>(args.a2);
        const auto stride = static_cast<std::uint32_t>(args.a3);
        if (pixels == nullptr || width == 0 || height == 0 ||
            width > 8192 || height > 8192) {
            return Result::Failure(Error::InvalidArgument);
        }
        const auto presented = gfx::Screen().PresentScaled(pixels, width, height, stride);
        if (presented.IsError()) {
            return Result::Failure(gfx::Describe(presented.Error())[0] != '\0'
                                       ? Error::InvalidArgument
                                       : Error::Fault);
        }
        return Result::Success();
    }

    Result AudioInformation(const Args& args) {
        auto* info = reinterpret_cast<AudioInfo*>(
            static_cast<std::uintptr_t>(args.a0));
        if (info == nullptr) {
            return Result::Failure(Error::InvalidArgument);
        }
        *info = AudioInfo{};
        const auto& device = audio::DeviceInfo();
        info->sample_rate = device.sample_rate;
        info->channels    = device.channels;
        info->bits        = device.bits;
        info->ready       = device.ready ? 1u : 0u;
        info->volume      = device.volume;
        info->capacity_frames = device.capacity_frames;
        CopyName(info->name, lib::StringView{device.name}, sizeof(info->name));
        return Result::Success();
    }

    Result AudioSetVolumeCall(const Args& args) {
        const auto percent = static_cast<std::uint32_t>(args.a0);
        if (percent > 100) {
            return Result::Failure(Error::InvalidArgument);
        }
        if (!audio::SetVolume(percent)) {
            return Result::Failure(Error::NotSupported);
        }
        return Result::Success(static_cast<std::int64_t>(percent));
    }

    Result AudioGetVolumeCall(const Args&) {
        return Result::Success(static_cast<std::int64_t>(audio::Volume()));
    }

    Result AudioPlayCall(const Args& args) {
        if (args.a0 == 0 || args.a1 == 0 || args.a1 > 1024u * 1024u) {
            return Result::Failure(Error::InvalidArgument);
        }
        const auto* pcm = reinterpret_cast<const std::int16_t*>(
            static_cast<std::uintptr_t>(args.a0));
        if (!audio::Play(pcm, static_cast<std::uint32_t>(args.a1))) {
            return Result::Failure(Error::NotSupported);
        }
        return Result::Success();
    }

    Result AudioStopCall(const Args&) {
        audio::Stop();
        return Result::Success();
    }

    Result DisplaySetModeCall(const Args& args) {
        if (args.a0 > 8192 || args.a1 > 8192) {
            return Result::Failure(Error::InvalidArgument);
        }
        const auto mode = gfx::Screen().SetMode(
            static_cast<std::uint32_t>(args.a0),
            static_cast<std::uint32_t>(args.a1),
            args.a2 == 0 ? 32u : static_cast<std::uint32_t>(args.a2));
        if (mode.IsError()) {
            return Result::Failure(mode.Error() == gfx::GfxError::NotImplemented
                                       ? Error::NotSupported
                                       : Error::InvalidArgument);
        }
        return Result::Success();
    }

    Result DisplayPresentRegion(const Args& args) {
        const auto* pixels = reinterpret_cast<const void*>(
            static_cast<std::uintptr_t>(args.a0));
        const auto width = static_cast<std::uint32_t>(args.a1);
        const auto height = static_cast<std::uint32_t>(args.a2);
        const auto stride = static_cast<std::uint32_t>(args.a3);
        const auto* damage = reinterpret_cast<const DisplayDamage*>(
            static_cast<std::uintptr_t>(args.a4));
        if (pixels == nullptr || damage == nullptr || width == 0 || height == 0 ||
            width > 8192 || height > 8192) {
            return Result::Failure(Error::InvalidArgument);
        }
        const auto presented = gfx::Screen().PresentScaledRegion(
            pixels, width, height, stride, damage->x, damage->y,
            damage->width, damage->height);
        if (presented.IsError()) {
            return Result::Failure(Error::InvalidArgument);
        }
        return Result::Success();
    }

    Result InputPoll(const Args& args) {
        auto* event = reinterpret_cast<input::RawEvent*>(
            static_cast<std::uintptr_t>(args.a0));
        if (event == nullptr) {
            return Result::Failure(Error::InvalidArgument);
        }
        // Les pilotes sans interruption deposent leurs evenements maintenant.
        input::PollDevices();
        return Result::Success(input::Events().Pop(*event) ? 1 : 0);
    }

    Result ProcessList(const Args& args) {
        auto* record = reinterpret_cast<ProcessRecord*>(
            static_cast<std::uintptr_t>(args.a1));
        const std::size_t index = static_cast<std::size_t>(args.a0);
        if (record == nullptr) {
            return Result::Failure(Error::InvalidArgument);
        }
        const proc::Process* process = proc::Processes().At(index);
        if (process == nullptr) {
            return Result::Success(0);
        }
        proc::Process::Snapshot snapshot{};
        process->TakeSnapshot(snapshot);
        record->pid = snapshot.id.Value();
        record->state = static_cast<std::uint32_t>(snapshot.state);
        record->task_class = static_cast<std::uint32_t>(process->TaskClass());
        record->exit_code = snapshot.exit_code;
        record->mailbox = static_cast<std::uint32_t>(snapshot.mailbox);
        CopyName(record->name, lib::StringView{snapshot.name}, sizeof(record->name));
        return Result::Success(1);
    }

    Result ProcessStop(const Args& args) {
        const auto pid = proc::Pid{
            static_cast<proc::Pid::ValueType>(args.a0)};
        if (!pid.IsValid()) {
            return Result::Failure(Error::InvalidArgument);
        }
        // `init` porte le PID 1 : l'arrêter emporterait la supervision et,
        // avec elle, tous les services qu'elle redémarre. Les applications,
        // elles, restent arrêtables librement.
        if (pid.Value() == 1) {
            return Result::Failure(Error::NotSupported);
        }
        proc::Process* process = proc::Processes().Find(pid);
        if (process == nullptr || process->State() == proc::ProcessState::Exited ||
            process->State() == proc::ProcessState::Failed) {
            return Result::Failure(Error::NotFound);
        }
        process->RequestStop();
        return Result::Success();
    }

    Result ProcessSelf(const Args&) {
        proc::Process* process = proc::Processes().Current();
        return Result::Success(process != nullptr
                                   ? static_cast<std::int64_t>(process->Id().Value())
                                   : 0);
    }

    Result Sleep(const Args& args) {
        const std::uint64_t milliseconds = args.a0;
        if (milliseconds > 60000) {
            return Result::Failure(Error::InvalidArgument);
        }
        sched::SleepMs(milliseconds);
        return Result::Success();
    }

    Result Yield(const Args&) {
        return Result::Success(sched::Yield() ? 1 : 0);
    }

    Result FileStatCall(const Args& args) {
        lib::StringView path;
        if (!Path(args, 0, 0, path)) {
            return Result::Failure(Error::InvalidArgument);
        }
        auto* record = reinterpret_cast<FileStat*>(
            static_cast<std::uintptr_t>(args.a2));
        if (record == nullptr) {
            return Result::Failure(Error::InvalidArgument);
        }
        const auto attributes = fs::VirtualFileSystem().Stat(path);
        if (attributes.IsError()) {
            return Result::Failure(Error::NotFound);
        }
        record->kind = static_cast<std::uint32_t>(attributes.Value().kind);
        record->links = attributes.Value().links;
        record->size = attributes.Value().size;
        return Result::Success();
    }

    Result FileReadCall(const Args& args) {
        lib::StringView path;
        if (!Path(args, 0, 0, path)) {
            return Result::Failure(Error::InvalidArgument);
        }
        void* destination = reinterpret_cast<void*>(
            static_cast<std::uintptr_t>(args.a3));
        const std::uint64_t size = args.a4;
        if (destination == nullptr || size > MAX_IO) {
            return Result::Failure(Error::InvalidArgument);
        }

        auto file = fs::VirtualFileSystem().Open(path, fs::OpenMode::Read);
        if (file.IsError()) {
            return Result::Failure(Error::NotFound);
        }
        file.Value().Seek(args.a2);
        const auto read = file.Value().Read(destination, size);
        if (read.IsError()) {
            return Result::Failure(Error::Fault);
        }
        return Result::Success(static_cast<std::int64_t>(read.Value()));
    }

    Result FileWriteCall(const Args& args) {
        lib::StringView path;
        if (!Path(args, 0, 0, path)) {
            return Result::Failure(Error::InvalidArgument);
        }
        const void* source = reinterpret_cast<const void*>(
            static_cast<std::uintptr_t>(args.a3));
        const std::uint64_t size = args.a4;
        if (source == nullptr || size > MAX_IO) {
            return Result::Failure(Error::InvalidArgument);
        }

        auto file = (args.a5 != 0)
                        ? fs::VirtualFileSystem().Create(path, fs::OpenMode::ReadWrite)
                        : fs::VirtualFileSystem().Open(path, fs::OpenMode::Write);
        if (file.IsError()) {
            return Result::Failure(Error::NotFound);
        }
        file.Value().Seek(args.a2);
        const auto written = file.Value().Write(source, size);
        if (written.IsError()) {
            return Result::Failure(Error::Fault);
        }
        return Result::Success(static_cast<std::int64_t>(written.Value()));
    }

    Result FileRemoveCall(const Args& args) {
        lib::StringView path;
        if (!Path(args, 0, 0, path)) {
            return Result::Failure(Error::InvalidArgument);
        }
        const auto removed = fs::VirtualFileSystem().Remove(path);
        return removed.IsOk() ? Result::Success() : Result::Failure(Error::Fault);
    }

    Result DirectoryCreateCall(const Args& args) {
        lib::StringView path;
        if (!Path(args, 0, 0, path)) {
            return Result::Failure(Error::InvalidArgument);
        }
        // Création en cascade : chaque préfixe est essayé, les échecs
        // « existe déjà » sont ignorés. Le VFS n'a pas de `mkdir -p`.
        std::size_t length = path.GetLength();
        char buffer[MAX_PATH + 1];
        for (std::size_t index = 0; index < length; ++index) {
            buffer[index] = path[index];
        }
        buffer[length] = '\0';

        for (std::size_t index = 1; index <= length; ++index) {
            if (index != length && buffer[index] != '/') {
                continue;
            }
            const char saved = buffer[index];
            buffer[index] = '\0';
            if (buffer[0] != '\0') {
                (void)fs::VirtualFileSystem().MakeDirectory(
                    lib::StringView{buffer, index});
            }
            buffer[index] = saved;
        }
        return Result::Success();
    }

    Result DirectoryListCall(const Args& args) {
        lib::StringView path;
        if (!Path(args, 0, 0, path)) {
            return Result::Failure(Error::InvalidArgument);
        }
        auto* record = reinterpret_cast<DirectoryRecord*>(
            static_cast<std::uintptr_t>(args.a3));
        if (record == nullptr) {
            return Result::Failure(Error::InvalidArgument);
        }
        const auto entry = fs::VirtualFileSystem().ReadDirectory(path,
                                                                  static_cast<std::size_t>(args.a2));
        if (entry.IsError()) {
            return Result::Failure(Error::NotFound);
        }
        if (entry.Value().IsNone()) {
            return Result::Success(0);
        }
        const fs::DirectoryEntry& value = entry.Value().Unwrap();
        CopyName(record->name, value.name, sizeof(record->name));
        record->kind = static_cast<std::uint32_t>(value.kind);
        return Result::Success(1);
    }

    Result DeviceListCall(const Args& args) {
        auto* record = reinterpret_cast<DeviceRecord*>(
            static_cast<std::uintptr_t>(args.a1));
        if (record == nullptr) {
            return Result::Failure(Error::InvalidArgument);
        }
        const auto device = dev::Devices().DeviceAt(static_cast<std::size_t>(args.a0));
        if (device.IsNone()) {
            return Result::Success(0);
        }
        const dev::Device* value = device.Unwrap();
        *record = DeviceRecord{};
        CopyName(record->name, value->Name(), sizeof(record->name));
        if (const auto compatible = value->CompatibleAt(0); compatible.IsSome()) {
            CopyName(record->compatible, compatible.Unwrap(),
                     sizeof(record->compatible));
        }
        record->bus          = static_cast<std::uint32_t>(value->Bus());
        record->device_class = static_cast<std::uint32_t>(value->Class());
        record->state        = static_cast<std::uint32_t>(value->State());
        record->resources = static_cast<std::uint32_t>(value->Resources().Size());
        if (value->Bus() == dev::BusKind::Pci) {
            record->vendor = value->Pci().vendor;
            record->device = value->Pci().device;
        }
        return Result::Success(1);
    }

    Result DriverListCall(const Args& args) {
        auto* record = reinterpret_cast<DriverRecord*>(
            static_cast<std::uintptr_t>(args.a1));
        if (record == nullptr) {
            return Result::Failure(Error::InvalidArgument);
        }
        const auto driver = dev::Devices().DriverAt(static_cast<std::size_t>(args.a0));
        if (driver.IsNone()) {
            return Result::Success(0);
        }
        *record = DriverRecord{};
        CopyName(record->name, lib::StringView{driver.Unwrap()->Name()},
                 sizeof(record->name));
        return Result::Success(1);
    }

    Result CpuStatsCall(const Args& args) {
        auto* stats = reinterpret_cast<CpuStats*>(static_cast<std::uintptr_t>(args.a0));
        if (stats == nullptr) {
            return Result::Failure(Error::InvalidArgument);
        }
        *stats = CpuStats{};
        auto& topology = aura::kernel::Topology();
        stats->count = static_cast<std::uint32_t>(topology.Count());
        stats->online = static_cast<std::uint32_t>(topology.OnlineCount());
        const std::size_t limit = topology.Count() < MAX_CPU_RECORDS
                                      ? topology.Count()
                                      : MAX_CPU_RECORDS;
        for (std::size_t index = 0; index < limit; ++index) {
            const auto cpu = topology.GetCpu(
                aura::kernel::CpuId{static_cast<aura::kernel::CpuId::ValueType>(index)});
            if (cpu.IsNone()) {
                continue;
            }
            const auto& statistics = cpu.Unwrap()->Statistics();
            stats->interrupts[index] = statistics.interrupts;
            stats->switches[index] = statistics.context_switch;
            stats->idle_ticks[index] = statistics.idle_ticks;
        }
        return Result::Success();
    }

    Result ShutdownCall(const Args&) {
        // Les pilotes rangent leurs caches et leurs files avant que
        // l'alimentation ne disparaisse. Ce n'est pas `Unbind` : le
        // peripherique reste lie, mais le materiel doit etre dans un etat sur.
        dev::Devices().ShutdownAll();

        // Une reussite ne revient jamais ; un retour signifie que le firmware
        // n'expose ni ACPI PM1, ni PSCI, ni SBI SRST.
        if (HAL::Power::Shutdown()) {
            return Result::Success();
        }
        return Result::Failure(Error::NotSupported);
    }

    Result RestartCall(const Args&) {
        // Meme discipline qu'a l'extinction : un redemarrage brutal peut
        // laisser un disque avec des ecritures en cache non acquittees.
        dev::Devices().ShutdownAll();

        if (HAL::Power::Restart()) {
            return Result::Success();
        }
        return Result::Failure(Error::NotSupported);
    }

    Result OutputListCall(const Args& args) {
        auto* info = reinterpret_cast<gfx::OutputInfo*>(static_cast<std::uintptr_t>(args.a1));
        if (info == nullptr) {
            return Result::Failure(Error::InvalidArgument);
        }
        // Les evenements de l'affichage hote (fenetre redimensionnee) sont
        // constates ici aussi : le serveur d'affichage interroge cette liste.
        gfx::Screen().PollBackend();
        if (!gfx::OutputAt(static_cast<std::size_t>(args.a0), *info)) {
            return Result::Success(0);
        }
        return Result::Success(static_cast<std::int64_t>(gfx::OutputGeneration()));
    }

    Result OutputConfigureCall(const Args& args) {
        const auto* configuration =
            reinterpret_cast<const gfx::DisplayConfiguration*>(static_cast<std::uintptr_t>(args.a0));
        if (configuration == nullptr || configuration->count > gfx::MAX_OUTPUTS) {
            return Result::Failure(Error::InvalidArgument);
        }
        return gfx::ConfigureOutputs(*configuration) ? Result::Success()
                                                     : Result::Failure(Error::NotSupported);
    }

    Result FileRenameCall(const Args& args) {
        lib::StringView from;
        if (!Path(args, 0, 0, from)) {
            return Result::Failure(Error::InvalidArgument);
        }
        if (args.a2 == 0 || args.a3 == 0 || args.a3 > MAX_PATH) {
            return Result::Failure(Error::InvalidArgument);
        }
        const lib::StringView to{reinterpret_cast<const char*>(static_cast<std::uintptr_t>(args.a2)),
                                 static_cast<std::size_t>(args.a3)};
        const auto renamed = fs::VirtualFileSystem().Rename(from, to);
        if (renamed.IsOk()) return Result::Success();
        return Result::Failure(renamed.Error() == fs::FsError::NotFound ? Error::NotFound
                                                                         : Error::Fault);
    }

    Result FileSyncCall(const Args& args) {
        lib::StringView path;
        if (!Path(args, 0, 0, path)) {
            return Result::Failure(Error::InvalidArgument);
        }
        if (fs::IsPersistentPath(path)) {
            if (fs::CommitPersistentStore().IsError()) return Result::Failure(Error::Fault);
            return Result::Success(fs::PersistentStoreStatus().state == fs::StoreState::Volatile ? 0
                                                                                                  : 1);
        }
        const auto attributes = fs::VirtualFileSystem().Stat(path);
        if (attributes.IsError()) return Result::Failure(Error::NotFound);
        // Un repertoire hors magasin (tmpfs) n'a rien a pousser.
        if (attributes.Value().kind == fs::NodeKind::Directory) return Result::Success(0);
        auto file = fs::VirtualFileSystem().Open(path, fs::OpenMode::Read);
        if (file.IsError()) return Result::Failure(Error::NotFound);
        if (file.Value().Sync().IsError()) return Result::Failure(Error::Fault);
        return Result::Success(0);
    }

    Result StoreInfoCall(const Args& args) {
        auto* info = reinterpret_cast<StoreInfo*>(static_cast<std::uintptr_t>(args.a0));
        if (info == nullptr) return Result::Failure(Error::InvalidArgument);
        const fs::StoreStatus status = fs::PersistentStoreStatus();
        info->state = static_cast<std::uint32_t>(status.state);
        info->commits = status.commits;
        info->failures = status.failures;
        info->sequence = status.sequence;
        info->used = status.used;
        info->capacity = status.capacity;
        return Result::Success();
    }

    constexpr Handler HANDLERS[static_cast<std::size_t>(Number::Count)] = {
        nullptr, // index 0 : numero invalide
        &Version,
        &LogText,
        &Uptime,
        &MemoryInformation,
        &DisplayInformation,
        &DisplayPresent,
        &DisplayPresentRegion,
        &DisplaySetModeCall,
        &AudioInformation,
        &AudioPlayCall,
        &AudioStopCall,
        &InputPoll,
        &ProcessList,
        &ProcessStop,
        &ProcessSelf,
        &Sleep,
        &Yield,
        &FileStatCall,
        &FileReadCall,
        &FileWriteCall,
        &FileRemoveCall,
        &DirectoryCreateCall,
        &DirectoryListCall,
        &DeviceListCall,
        &DriverListCall,
        &CpuStatsCall,
        &ShutdownCall,
        &RestartCall,
        &OutputListCall,
        &OutputConfigureCall,
        &FileRenameCall,
        &FileSyncCall,
        &StoreInfoCall,
        &AudioSetVolumeCall,
        &AudioGetVolumeCall,
    };

} /* namespace */

const char* Describe(Error error) {
    switch (error) {
    case Error::None:
        return "succes";
    case Error::InvalidArgument:
        return "argument invalide";
    case Error::NotFound:
        return "introuvable";
    case Error::NoSpace:
        return "plus de place";
    case Error::NotSupported:
        return "non pris en charge";
    case Error::Fault:
        return "echec d'entree/sortie";
    case Error::Busy:
        return "occupe";
    case Error::NotReady:
        return "sous-systeme non pret";
    }
    return "erreur inconnue";
}

Result Invoke(Number number, const Args& args) {
    const auto index = static_cast<std::size_t>(number);
    if (index == 0 || index >= static_cast<std::size_t>(Number::Count)) {
        return Result::Failure(Error::InvalidArgument);
    }
    const Handler handler = HANDLERS[index];
    if (handler == nullptr) {
        return Result::Failure(Error::NotSupported);
    }
    return handler(args);
}

} /* namespace aura::kernel::sys */
