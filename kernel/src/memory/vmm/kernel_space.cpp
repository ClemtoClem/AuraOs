#include "memory/vmm/kernel_space.hpp"

#include "kernel/console.hpp"
#include "kernel/panic.hpp"
#include "memory/pma/memory_map.hpp"
#include "memory/vmm/page_fault.hpp"

namespace aura::kernel::memory {

namespace {

    KernelAddressSpace g_kernel_space;

    /// Adresses dont la traduction conditionne la survie du noyau.
    ///
    /// Si l'une d'elles n'est pas mappee dans les nouvelles tables, la bascule
    /// tuerait la machine sans le moindre message : le processeur fauterait sur
    /// l'instruction suivante, puis en tentant de traiter cette faute.
    struct CriticalProbe {
        VirtualAddress address;
        const char*    what;
    };

    /// Traduit une sonde a travers les tables candidates.
    bool ProbeMaps(PageTableRoot root, const CriticalProbe& probe) {
        const auto physical = arch::Paging::Translate(root, probe.address);
        if (physical.IsNone()) {
            return false;
        }
        // L'identite est exigee : le noyau s'execute a son adresse physique.
        return physical.Unwrap().Value() == probe.address.Value();
    }

    /// Nombre de fautes resolues sans intervention, depuis le demarrage.
    std::uint64_t g_faults_resolved = 0;

    /// Gestionnaire de fautes de page.
    void OnPageFault(const HAL::Interrupt::Frame& frame) {
        const PageFault fault = arch::Paging::DecodeFault(frame);

        // Une faute est d'abord une *demande* : allocation paresseuse,
        // duplication d'une page partagee, retour d'une page evincee. Ce n'est
        // qu'apres le refus de l'espace d'adressage qu'elle devient une erreur.
        if (g_kernel_space.HandleFault(fault).IsOk()) {
            ++g_faults_resolved;
            return;
        }

        Console::SetColor(Console::Color::LightRed, Console::Color::Black);
        Console::PrintLine("");
        Console::PrintLine("*** FAUTE DE PAGE ***");
        Console::SetColor(Console::Color::LightGray, Console::Color::Black);

        Console::Printf("Adresse      : 0x%016lx\n",
                        static_cast<unsigned long>(fault.address.Value()));
        Console::Printf("Acces        : %s depuis le mode %s\n", Describe(fault.access),
                        fault.user ? "utilisateur" : "noyau");
        Console::Printf("Cause        : %s\n", Describe(fault.reason));
        Console::Printf("Instruction  : 0x%016lx\n",
                        static_cast<unsigned long>(fault.instruction));

        // La zone concernee, si elle existe, dit beaucoup plus qu'une adresse :
        // elle nomme ce que le noyau croyait avoir la.
        auto area = g_kernel_space.FindArea(fault.address);
        if (area.IsSome()) {
            const auto& found = *area.Unwrap();
            Console::Printf("Zone         : %s [0x%016lx - 0x%016lx] %s%s\n",
                            found.label,
                            static_cast<unsigned long>(found.range.Start().Value()),
                            static_cast<unsigned long>(found.range.End().Value()),
                            Describe(found.attributes.permissions),
                            found.IsGuard() ? " (garde)" : "");
        } else {
            Console::PrintLine("Zone         : aucune — adresse hors de tout mappage declare");
        }

        // L'espace d'adressage a refuse : il n'y a rien a fabriquer ici. Rendre
        // la main rejouerait l'instruction fautive indéfiniment.
        Panic("Faute de page non recuperable.");
    }

} /* namespace */

KernelAddressSpace& KernelSpace() {
    return g_kernel_space;
}

std::uint64_t ResolvedFaultCount() {
    return g_faults_resolved;
}

MemoryStatus InitialiseKernelSpace(const HAL::BootInfo& info,
                                   PhysicalMemoryManager& frames) {
    // Les registres de controle de la traduction doivent etre programmes avant
    // toute activation : sur AArch64, une entree de table ne porte qu'un index
    // vers MAIR, et sans MAIR cet index ne designe rien.
    const auto prepared = arch::Paging::PrepareTranslation();
    if (prepared.IsError()) {
        return prepared;
    }

    const auto created = g_kernel_space.Initialise(frames);
    if (created.IsError()) {
        return created;
    }

    // --- Peripheriques projetes ---
    const auto devices = VirtualRange::FromLength(
        VirtualAddress{0}, arch::Memory::DEVICE_LIMIT);

    const auto mapped_devices = g_kernel_space.MapAt(
        devices, Attributes::DeviceRegisters,
        MemoryBacking::Fixed(PhysicalAddress{0}), VmaFlag::Fixed, "peripheriques");
    if (mapped_devices.IsError()) {
        return mapped_devices;
    }

    // --- Memoire vive ---
    // Chaque region utilisable est mappee a l'identique. Les regions reservees
    // sous DEVICE_LIMIT sont deja couvertes ; celles au-dessus ne le sont pas,
    // et c'est voulu : la carte x86_64 declare une region a 0xFD00000000 dont
    // le mappage couterait des gigaoctets de tables pour rien.
    MemoryStatus outcome{};
    ForEachUsableRegion(info, [&](PhysicalRange region) {
        const PhysicalRange usable = region.AlignedInward(Page::SIZE);
        if (usable.IsEmpty() || outcome.IsError()) {
            return;
        }

        // Ce qui est deja couvert par la fenetre des peripheriques est ignore.
        const PhysicalAddress start =
            (usable.Start().Value() < arch::Memory::DEVICE_LIMIT)
                ? PhysicalAddress{arch::Memory::DEVICE_LIMIT}
                : usable.Start();
        if (start >= usable.End()) {
            return;
        }

        const auto range = VirtualRange::FromBounds(VirtualAddress{start.Value()},
                                                    VirtualAddress{usable.End().Value()});

        // Droits volontairement larges pour l'instant : le noyau s'execute
        // depuis cette plage et ses donnees y sont. Le decoupage par section —
        // code en lecture-execution, donnees en lecture-ecriture sans execution
        // — exige des pages de 4 Kio et viendra avec le durcissement.
        MemoryAttributes attributes{};
        attributes.permissions = MemoryPermissions::ReadWriteExecute;
        attributes.type        = MemoryType::Normal;
        attributes.privilege   = Privilege::Kernel;
        attributes.global      = true;

        outcome = g_kernel_space.MapAt(range, attributes,
                                       MemoryBacking::Fixed(start), VmaFlag::Fixed,
                                       "memoire vive");
    });

    if (outcome.IsError()) {
        return outcome;
    }

    // --- Verification avant bascule ---
    const CriticalProbe probes[] = {
        {VirtualAddress{reinterpret_cast<std::uint64_t>(&InitialiseKernelSpace)},
         "code du noyau"},
        {VirtualAddress{reinterpret_cast<std::uint64_t>(&g_kernel_space)},
         "donnees du noyau"},
        {VirtualAddress{reinterpret_cast<std::uint64_t>(&probes)}, "pile courante"},
        {VirtualAddress{frames.Metadata().FirstPage().Address().Value()},
         "table des metadonnees"},
    };

    const PageTableRoot candidate = g_kernel_space.Root();
    for (const CriticalProbe& probe : probes) {
        if (!ProbeMaps(candidate, probe)) {
            Console::Printf(
                "[FAILED] les nouvelles tables ne couvrent pas : %s (0x%016lx)\n",
                probe.what, static_cast<unsigned long>(probe.address.Value()));
            return lib::Err(MemoryError::InvalidState);
        }
    }

    // --- Bascule ---
    g_kernel_space.Activate();
    return {};
}

bool InstallPageFaultHandler() {
    return arch::Paging::InstallFaultHandler(&OnPageFault);
}

} /* namespace aura::kernel::memory */
