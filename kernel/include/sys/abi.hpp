#pragma once

/**
 * @file abi.hpp
 * @brief Vocabulaire de la frontiere noyau / userland.
 *
 * ## Une frontiere de source, pas encore de privilege
 * Aujourd'hui les deux couches partagent l'espace d'adressage. Les appels
 * ci-dessous n'en sont pas moins la seule porte autorisee : le userland ne
 * touche ni au VFS, ni au registre de peripheriques, ni au framebuffer
 * directement. Le jour ou Ring 3 arrive, la meme table devient une instruction
 * `syscall` et les services ne changent pas.
 *
 * ## Numeros stables
 * Un numero publie ne change plus de sens. En ajouter un est compatible ;
 * en reutiliser un ne l'est pas, et un binaire userland plus ancien appellerait
 * silencieusement autre chose.
 */

#include <cstddef>
#include <cstdint>

#include "gfx/framebuffer.hpp"
#include "input/event.hpp"

namespace kernel::sys {

    /// Rectangle d'une presentation partielle, en coordonnees de l'image
    /// logique. Les quatre champs sont transmis par pointeur pour ne pas
    /// depasser les six arguments d'un appel systeme.
    struct DisplayDamage {
        std::int32_t x = 0;
        std::int32_t y = 0;
        std::int32_t width = 0;
        std::int32_t height = 0;
    };

    enum class Number : std::uint32_t {
        Version = 1,
        Log,
        UptimeMs,
        MemoryInfo,
        DisplayInfo,
        DisplayPresent,
        DisplayPresentRegion,
        InputPoll,
        ProcessList,
        ProcessStop,
        ProcessSelf,
        SleepMs,
        Yield,
        FileStat,
        FileRead,
        FileWrite,
        FileRemove,
        DirectoryCreate,
        DirectoryList,
        DeviceList,
        DriverList,
        CpuStats,
        Shutdown,
        Restart,
        Count,
    };

    enum class Error : std::int32_t {
        None = 0,
        InvalidArgument = -1,
        NotFound = -2,
        NoSpace = -3,
        NotSupported = -4,
        Fault = -5,
        Busy = -6,
        NotReady = -7,
    };

    const char* Describe(Error error);

    /// Six arguments scalaires. Les pointeurs sont transportes en `uintptr_t`.
    struct Args {
        std::uint64_t a0 = 0;
        std::uint64_t a1 = 0;
        std::uint64_t a2 = 0;
        std::uint64_t a3 = 0;
        std::uint64_t a4 = 0;
        std::uint64_t a5 = 0;

        [[nodiscard]] static Args Of(std::uint64_t a = 0, std::uint64_t b = 0,
                                     std::uint64_t c = 0, std::uint64_t d = 0,
                                     std::uint64_t e = 0, std::uint64_t f = 0) {
            Args args{};
            args.a0 = a; args.a1 = b; args.a2 = c;
            args.a3 = d; args.a4 = e; args.a5 = f;
            return args;
        }
    };

    struct Result {
        std::int64_t value = 0;
        Error error = Error::None;

        [[nodiscard]] bool IsOk() const { return error == Error::None; }
        [[nodiscard]] bool IsError() const { return error != Error::None; }

        [[nodiscard]] static Result Success(std::int64_t value = 0) {
            return Result{value, Error::None};
        }

        [[nodiscard]] static Result Failure(Error error) {
            return Result{0, error};
        }
    };

    // ------------------------------------------------------------------
    // Structures copiees vers le userland
    // ------------------------------------------------------------------

    struct MemoryInfo {
        std::uint64_t total_pages = 0;
        std::uint64_t free_pages = 0;
        std::uint64_t heap_used_bytes = 0;
    };

    struct FileStat {
        std::uint32_t kind = 0;   ///< fs::NodeKind
        std::uint32_t links = 0;
        std::uint64_t size = 0;
    };

    inline constexpr std::size_t NAME_CAPACITY = 64;

    struct DirectoryRecord {
        char name[NAME_CAPACITY]{};
        std::uint32_t kind = 0;
    };

    struct DeviceRecord {
        char name[NAME_CAPACITY]{};
        char compatible[96]{};
        std::uint32_t bus = 0;
        std::uint32_t device_class = 0;
        std::uint32_t state = 0;
        std::uint32_t resources = 0;
        std::uint16_t vendor = 0;
        std::uint16_t device = 0;
    };

    struct DriverRecord {
        char name[NAME_CAPACITY]{};
    };

    /// Instantane des compteurs par coeur (maximum MAX_CPUS).
    inline constexpr std::size_t MAX_CPU_RECORDS = 64;

    struct CpuStats {
        std::uint32_t count = 0;
        std::uint32_t online = 0;
        std::uint64_t interrupts[MAX_CPU_RECORDS]{};
        std::uint64_t switches[MAX_CPU_RECORDS]{};
        std::uint64_t idle_ticks[MAX_CPU_RECORDS]{};
    };

    struct ProcessRecord {
        std::uint32_t pid = 0;
        std::uint32_t state = 0;
        std::uint32_t task_class = 0;
        std::int32_t exit_code = 0;
        std::uint32_t mailbox = 0;
        char name[NAME_CAPACITY]{};
    };

    /// Longueur maximale d'un transfert de fichier en un appel.
    inline constexpr std::uint64_t MAX_IO = 64 * 1024;

    /// Appelle une primitive noyau. Ne leve jamais d'exception.
    [[nodiscard]] Result Invoke(Number number, const Args& args);

    /// Raccourcis types, utilises par le userland et les tests.
    inline Result Log(const char* text, std::size_t length) {
        return Invoke(Number::Log, Args::Of(reinterpret_cast<std::uintptr_t>(text),
                                            length));
    }

    inline Result UptimeMs() {
        return Invoke(Number::UptimeMs, Args{});
    }

    inline Result Memory(MemoryInfo& info) {
        return Invoke(Number::MemoryInfo,
                      Args::Of(reinterpret_cast<std::uintptr_t>(&info)));
    }

    inline Result Display(gfx::DisplayInfo& info) {
        return Invoke(Number::DisplayInfo,
                      Args::Of(reinterpret_cast<std::uintptr_t>(&info)));
    }

    /// Presente une image logique : le noyau la met a l'echelle de l'ecran
    /// physique en conservant le rapport d'aspect (lettrage si necessaire).
    inline Result Present(const void* pixels, std::uint32_t width,
                          std::uint32_t height, std::uint32_t stride) {
        return Invoke(Number::DisplayPresent,
                      Args::Of(reinterpret_cast<std::uintptr_t>(pixels), width,
                               height, stride));
    }

    /// Presente uniquement un rectangle logique de l'image.
    inline Result PresentRegion(const void* pixels, std::uint32_t width,
                                std::uint32_t height, std::uint32_t stride,
                                const DisplayDamage& damage) {
        return Invoke(Number::DisplayPresentRegion,
                      Args::Of(reinterpret_cast<std::uintptr_t>(pixels), width,
                               height, stride,
                               reinterpret_cast<std::uintptr_t>(&damage)));
    }

    inline Result CpuInformation(CpuStats& stats) {
        return Invoke(Number::CpuStats,
                      Args::Of(reinterpret_cast<std::uintptr_t>(&stats)));
    }

    inline Result PollInput(input::Event& event) {
        return Invoke(Number::InputPoll,
                      Args::Of(reinterpret_cast<std::uintptr_t>(&event)));
    }

    inline Result Sleep(std::uint64_t milliseconds) {
        return Invoke(Number::SleepMs, Args::Of(milliseconds));
    }

    inline Result Yield() {
        return Invoke(Number::Yield, Args{});
    }

} /* namespace kernel::sys */
