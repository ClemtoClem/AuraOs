/**
 * @file main.cpp
 * @brief Point d'entrée C++ du noyau AuraOS.
 *
 * Les stubs de démarrage (kernel/src/arch/<arch>/boot/) sautent ici une fois le
 * processeur amené dans un état exploitable : mode 64 bits, pile installée,
 * .bss effacée. Tout ce qui suit est rigoureusement identique d'une
 * architecture à l'autre : c'est la HAL qui absorbe les différences.
 *
 * Les deux arguments sont ceux que le stub a recueillis du chargeur :
 *   x86_64  : arg0 = magic Multiboot2 (0x36D76289), arg1 = structure MBI2.
 *   AArch64 : arg0 = 0, arg1 = adresse du blob Device Tree.
 */
#include "cpu/ipi.hpp"
#include "cpu/shootdown.hpp"
#include "cpu/smp.hpp"
#include "sched/runtime.hpp"
#include "cpu/topology.hpp"
#include "hal/hal.hpp"
#include "hal/rtc.hpp"
#include "kernel/console.hpp"
#include "lib/crc32.hpp"
#include "kernel/panic.hpp"
#include "audio/audio.hpp"
#include "memory/core/memory_medium.hpp"
#include "memory/pma/bootstrap.hpp"
#include "fs/init.hpp"
#include "gfx/framebuffer.hpp"
#include "gfx/splash.hpp"
#include "fs/store.hpp"
#include "input/input.hpp"
#include "proc/process.hpp"
#include "fs/vfs.hpp"
#include "memory/pma/numa.hpp"
#include "memory/pma/zone.hpp"
#include "dev/dev.hpp"
#include "memory/dma/dma_allocator.hpp"
#include "memory/dma/iommu.hpp"
#include "memory/heap/kernel_heap.hpp"
#include "arch/current_paging.hpp"
#include "memory/vmm/kernel_space.hpp"
#include "test/framework.hpp"

/**
 * @brief Point d'entrée de l'OS, au-dessus du noyau.
 *
 * Le symbole est faible et volontairement déclare hors de tout namespace
 * anonyme : un symbole faible doit avoir une edition de liens externe. Tant que
 * la couche OS ne le définit pas, l'éditeur de liens le résout a zéro et le
 * noyau se contente de sa boucle de repos.
 */
extern "C" [[gnu::weak]] void UserlandMain(void);
extern "C" [[gnu::weak]] void UserlandStart(void);
namespace {

    using aura::kernel::Console::Color;

    /// Fréquence du tick système, en Hertz (1 ms par tick).
    constexpr std::uint32_t TIMER_FREQUENCY_HZ = 250;
    void PrintBanner() {
        aura::kernel::Console::SetColor(Color::LightCyan, Color::Black);
        aura::kernel::Console::PrintLine("");
        aura::kernel::Console::PrintLine("   AuraOS - noyau bare-metal cross-architecture");
        aura::kernel::Console::SetColor(Color::DarkGray, Color::Black);
        aura::kernel::Console::PrintLine("   ------------------------------------------------");
        aura::kernel::Console::SetColor(Color::LightGray, Color::Black);

        const HAL::BootInfo& info = HAL::GetBootInfo();

        aura::kernel::Console::Printf("Architecture : %s\n", HAL::ArchitectureName());
        aura::kernel::Console::Printf("Processeur   : %s (cœur %lu)\n",
                                HAL::CPU::VendorName(),
                                static_cast<unsigned long>(HAL::CPU::CoreId()));
        aura::kernel::Console::Printf("Chargeur     : %s\n", info.bootloader_name);
        aura::kernel::Console::Printf("Ligne de cmd : %s\n",
                                info.command_line[0] != '\0' ? info.command_line : "(vide)");
        aura::kernel::Console::Printf("Image noyau  : 0x%016lx - 0x%016lx (%lu Kio)\n",
                                static_cast<unsigned long>(info.kernel_start),
                                static_cast<unsigned long>(info.kernel_end),
                                static_cast<unsigned long>(
                                    (info.kernel_end - info.kernel_start) / 1024));
        aura::kernel::Console::PrintLine("");
    }

    void PrintMemoryMap() {
        const HAL::BootInfo& info = HAL::GetBootInfo();

        aura::kernel::Console::SetColor(Color::White, Color::Black);
        aura::kernel::Console::PrintLine("Carte mémoire :");
        aura::kernel::Console::SetColor(Color::LightGray, Color::Black);

        for (std::size_t index = 0; index < info.region_count; ++index) {
            const HAL::MemoryRegion& region = info.regions[index];

            aura::kernel::Console::Printf("  0x%016lx - 0x%016lx  %8lu Kio  %s\n",
                                    static_cast<unsigned long>(region.base),
                                    static_cast<unsigned long>(region.End()),
                                    static_cast<unsigned long>(region.length / 1024),
                                    HAL::MemoryTypeName(region.type));
        }

        aura::kernel::Console::Printf("  Total utilisable : %lu Mio\n\n",
                                static_cast<unsigned long>(info.usable_memory / (1024 * 1024)));
    }

    void PrintTopology() {
        const aura::kernel::CpuTopology& topology = aura::kernel::Topology();

        // Marqueur destine a l'outillage autant qu'au lecteur : la cible `make
        // test` vérifie que le nombre annonce ici correspond au nombre de cœurs
        // demandes a QEMU. Une détection muette passerait sinon inaperçue.
        aura::kernel::Console::Printf("[SMP] processeurs détectés : %lu (%lu démarrable(s))\n",
                                static_cast<unsigned long>(topology.Count()),
                                static_cast<unsigned long>(topology.UsableCount()));

        for (std::size_t index = 0; index < topology.Count(); ++index) {
            const aura::kernel::CpuLocal* cpu =
                aura::kernel::Topology()
                    .GetCpu(aura::kernel::CpuId{static_cast<aura::kernel::CpuId::ValueType>(index)})
                    .UnwrapOr(nullptr);
            if (cpu == nullptr) {
                continue;
            }

            aura::kernel::Console::Printf("      CPU %-2lu  matériel 0x%-8lx  %s%s\n",
                                    static_cast<unsigned long>(cpu->Id().Value()),
                                    static_cast<unsigned long>(cpu->HardwareId().Value()),
                                    aura::kernel::CpuStatusName(cpu->Status()),
                                    cpu->IsBootCpu() ? "  (amorçage)" : "");
        }
        aura::kernel::Console::PrintLine("");
    }

    void PrintNuma() {
        const auto& numa = aura::kernel::memory::Numa();

        // Marqueur destine a l'outillage autant qu'au lecteur, sur le modèle de
        // celui du SMP : `make test` vérifie que le nombre annonce ici
        // correspond au nombre de nœuds demandes a QEMU.
        aura::kernel::Console::Printf("[NUMA] nœuds détectés : %lu (%lu plage(s))\n",
                                static_cast<unsigned long>(numa.Count()),
                                static_cast<unsigned long>(numa.RangeCount()));

        if (!numa.IsDistributed()) {
            // Un seul nœud : la machine n'est pas NUMA, et le détailler
            // n'apprendrait rien.
            aura::kernel::Console::PrintLine("");
            return;
        }

        const auto& physical = aura::kernel::memory::PhysicalMemory();
        for (std::size_t index = 0; index < numa.Count(); ++index) {
            const aura::kernel::memory::NodeId node{
                static_cast<aura::kernel::memory::NodeId::ValueType>(index)};

            aura::kernel::Console::Printf("       nœud %lu (firmware %lu)  %4lu Mio libres",
                                    static_cast<unsigned long>(index),
                                    static_cast<unsigned long>(numa.FirmwareId(node)),
                                    static_cast<unsigned long>(
                                        physical.FreePageCount(node) * 4096 / (1024 * 1024)));

            aura::kernel::Console::Print("  distances :");
            for (std::size_t other = 0; other < numa.Count(); ++other) {
                aura::kernel::Console::Printf(
                    " %lu",
                    static_cast<unsigned long>(numa.Distance(
                        node, aura::kernel::memory::NodeId{
                                  static_cast<aura::kernel::memory::NodeId::ValueType>(other)})));
            }
            aura::kernel::Console::PrintLine("");
        }
        aura::kernel::Console::PrintLine("");
    }

    /**
     * @brief Rappel de préemption, exécuté sur **chaque** cœur à chaque tick de
     *        sa propre minuterie.
     *
     * Il ne commute rien. Le gestionnaire de tick s'exécute au milieu d'une
     * interruption, avec une pile partiellement déroulée ; basculer ici
     * laisserait un cadre à demi défait. Il lève un drapeau, et la bascule a lieu
     * en sortie d'interruption, en un point sûr — voir `aura::kernel::sched::OnInterruptReturn`.
     */
    void OnPreemptTick() {
        if (aura::kernel::sched::CurrentScheduler().IsReady()) {
            aura::kernel::sched::CurrentScheduler().OnTick();
        }
    }

    /**
     * @brief Rappel de l'horloge murale, sur le seul cœur d'amorçage.
     *
     * Il ne sert plus qu'à l'affichage périodique : l'alimentation de
     * l'ordonnanceur est passée à `OnPreemptTick`, commun à tous les cœurs.
     */
    void OnTimerTick(std::uint64_t ticks) {
        constexpr std::uint64_t TICKS_PER_SECOND = TIMER_FREQUENCY_HZ;

        if (ticks % (TICKS_PER_SECOND * 10) == 0) {
            aura::kernel::Console::Printf("[timer] %lu s écoulées\n",
                                    static_cast<unsigned long>(ticks / TICKS_PER_SECOND));
        }
    }

} /* namespace */

extern "C" [[noreturn]] void kmain(std::uint64_t arg0, std::uint64_t arg1) {
    // --- 1. Console de diagnostic et informations de démarrage ---
    // Rien ne doit précéder cet appel : sans console, une erreur survenant plus
    // bas serait parfaitement silencieuse.
    const bool boot_protocol_ok = HAL::EarlyInit(arg0, arg1);
    aura::kernel::Console::Clear();
    PrintBanner();

    if (!boot_protocol_ok) {
        aura::kernel::Console::SetColor(Color::Yellow, Color::Black);
        aura::kernel::Console::PrintLine(
            "Attention : protocole de démarrage non reconnu, carte mémoire par défaut.");
        aura::kernel::Console::SetColor(Color::LightGray, Color::Black);
    }

    // --- 2. Processeur : tables de descripteurs et état de contrôle ---
    const bool cpu_ok = HAL::CPU::Init();
    aura::kernel::Console::Status(cpu_ok, "Initialisation du processeur");
    if (!cpu_ok) {
        aura::kernel::Panic("Le processeur n'est pas dans l'état attendu par la HAL.");
    }

    // --- 3. Interruptions : table des vecteurs puis contrôleur ---
    // Les interruptions restent masquées : les activer avant que le timer et le
    // contrôleur ne soient configurés déclencherait des vecteurs non gérés.
    const bool interrupts_ok = HAL::CPU::InitInterrupts();
    aura::kernel::Console::Status(interrupts_ok, "Table des vecteurs et contrôleur d'interruptions");
    if (!interrupts_ok) {
        aura::kernel::Panic("Impossible d'installer les gestionnaires d'interruption.");
    }

    // --- 2 bis. Topologie des processeurs ---
    // La liste vient du firmware (ACPI sur x86_64, Device Tree ailleurs) ; elle
    // est traduite ici en identifiants logiques denses. Rien n'est encore
    // démarre : seul le cœur d'amorçage est en ligne.
    const bool topology_ok = aura::kernel::Topology().Initialise(
        HAL::GetBootInfo(), aura::kernel::HardwareCpuId{HAL::CPU::CoreId()});
    aura::kernel::Console::Status(topology_ok, "Topologie des processeurs");
    if (!topology_ok) {
        aura::kernel::Panic("Aucun processeur déclare par le firmware.");
    }
    PrintTopology();

    // --- 2 bis (suite). Horloge temps réel ---
    // Le noyau savait compter depuis son propre démarrage ; il ne savait pas
    // quel jour on est. Aucun compteur libre ne le lui dirait : il faut un
    // circuit qui tourne machine éteinte.
    {
        const bool rtc_ok = HAL::Rtc::Init();
        HAL::Rtc::DateTime maintenant{};

        if (rtc_ok && HAL::Rtc::Read(maintenant)) {
            aura::kernel::Console::Printf(
                "Date et heure (UTC)        : %04lu-%02lu-%02lu %02lu:%02lu:%02lu  (%s)\n",
                static_cast<unsigned long>(maintenant.year),
                static_cast<unsigned long>(maintenant.month),
                static_cast<unsigned long>(maintenant.day),
                static_cast<unsigned long>(maintenant.hour),
                static_cast<unsigned long>(maintenant.minute),
                static_cast<unsigned long>(maintenant.second), HAL::Rtc::Name());
        } else {
            aura::kernel::Console::PrintLine("Date et heure (UTC)        : indisponible");
        }
    }

    // --- 2 ter. Jeux d'instructions accessoires du processeur ---
    // Le CRC-32C est exact sans cette détection ; il serait seulement plusieurs
    // fois plus lent. Elle vient donc apres la topologie, dont la lecture du
    // Device Tree sur RISC-V renseigne les extensions ISA.
    aura::kernel::Console::Printf("Somme de contrôle CRC-32C  : %s\n\n",
                            (aura::kernel::lib::InitialiseCrc32(),
                             aura::kernel::lib::Crc32Backend()));

    // --- 3 bis. Tests ne dependant d'aucun sous-système ---
    // Types, arithmétique et manipulation de bits : rien de tout cela n'a besoin
    // de la pagination ni de la minuterie, autant les vérifier au plus tôt.
    aura::kernel::test::Runner::RunPhase(aura::kernel::test::Phase::Core);
    // --- 3 ter. Allocateur d'amorçage ---
    // Il rompt la dépendance circulaire entre le gestionnaire physique et le
    // gestionnaire virtuel : chacun a besoin de mémoire pour ses structures,
    // celui-ci n'a besoin que de la carte mémoire.
    const bool bootstrap_ok =
        aura::kernel::memory::Bootstrap().InitialiseFrom(HAL::GetBootInfo()).IsOk();
    aura::kernel::Console::Status(bootstrap_ok, "Allocateur d'amorçage");
    if (!bootstrap_ok) {
        aura::kernel::Panic("Aucune plage de mémoire physique libre exploitable.");
    }
    aura::kernel::test::Runner::RunPhase(aura::kernel::test::Phase::Bootstrap);

    // --- 3 ter (suite). Supports mémoire ---
    // La carte du firmware décrit des supports de natures différentes : RAM
    // allouable, tables ACPI en lecture seule, fenêtres réservées. Les nommer
    // et les classer une fois évite que chaque pilote réinvente la distinction.
    {
        const auto media = aura::kernel::memory::MemoryMedia().InitialiseFrom(HAL::GetBootInfo());
        aura::kernel::Console::Status(media.IsOk(), "Supports mémoire");
        if (media.IsOk()) {
            aura::kernel::Console::Printf(
                "  Supports                  : %u décrits, %lu Mio de DRAM allouable\n",
                static_cast<unsigned>(aura::kernel::memory::MemoryMedia().Count()),
                static_cast<unsigned long>(
                    aura::kernel::memory::MemoryMedia().TotalBytes(
                        aura::kernel::memory::MemoryMediumKind::Dram) /
                    (1024 * 1024)));
        }
    }

    // --- 3 quater. Gestionnaire de mémoire physique ---
    // Il prend le relais de l'allocateur d'amorçage, dont il absorbe le
    // reliquat : a partir d'ici, toute trame physique passe par lui.
    const bool physical_ok =
        aura::kernel::memory::PhysicalMemory()
            .Initialise(HAL::GetBootInfo(), aura::kernel::memory::Bootstrap())
            .IsOk();
    aura::kernel::Console::Status(physical_ok, "Gestionnaire de mémoire physique");
    if (!physical_ok) {
        aura::kernel::Panic("Le gestionnaire de mémoire physique n'a pas pu démarrer.");
    }
    PrintNuma();
    aura::kernel::test::Runner::RunPhase(aura::kernel::test::Phase::Pma);

    // --- 4. Pagination ---
    // Les tables bâties par le code d'amorçage sont remplacées par celles du
    // gestionnaire virtuel, vérifiées avant d'être activées.
    const bool mmu_ok =
        aura::kernel::memory::InitialiseKernelSpace(HAL::GetBootInfo(),
                                              aura::kernel::memory::PhysicalMemory())
            .IsOk();
    aura::kernel::Console::Status(mmu_ok, "Espace d'adressage du noyau");
    if (!mmu_ok) {
        aura::kernel::Panic("Les tables de traduction du noyau n'ont pas pu être établies.");
    }

    aura::kernel::Console::Status(aura::kernel::memory::InstallPageFaultHandler(),
                            "Gestionnaire de fautes de page");

    // --- 4 bis. Affichage et ecran de demarrage ---
    // La projection MMIO exige l'espace d'adressage du noyau. Un echec n'est
    // pas fatal : le systeme reste pilotable par la console serie. Le splash
    // est deja l'ecran de demarrage du systeme (gfx/boot_screen.hpp) : le
    // service d'affichage le reprendra tel quel.
    (void)aura::kernel::gfx::InitialiseFramebuffer(HAL::GetBootInfo());
    (void)aura::kernel::gfx::Splash::Show();
    aura::kernel::gfx::Splash::Advance(10, "Mémoire virtuelle");
    aura::kernel::test::Runner::RunPhase(aura::kernel::test::Phase::Gfx);
    // Les tests graphiques ecrivent sur l'ecran : il retrouve son image.
    aura::kernel::gfx::Splash::Refresh();

    // --- 4 bis. Tas du noyau ---
    // A partir d'ici, malloc, free, new et delete fonctionnent réellement.
    const bool heap_ok =
        aura::kernel::memory::InitialiseHeap(aura::kernel::memory::PhysicalMemory()).IsOk();
    aura::kernel::Console::Status(heap_ok, "Tas du noyau");
    aura::kernel::gfx::Splash::Advance(22, "Tas du noyau");
    if (!heap_ok) {
        aura::kernel::Panic("Le tas du noyau n'a pas pu être mis en service.");
    }
    aura::kernel::test::Runner::RunPhase(aura::kernel::test::Phase::Heap);

    // --- 4 bis (suite). Système de fichiers ---
    // Un tmpfs monte sur « / ». Son quota est fixe au huitième de la mémoire
    // utilisable : ses pages ne sont pas évinçables, et sans plafond une seule
    // copie épuiserait la RAM.
    {
        const std::uint64_t quota =
            aura::kernel::memory::PhysicalMemory().TotalPageCount() / 8;
        const bool fs_ok =
            aura::kernel::fs::InitialiseFileSystem(aura::kernel::memory::PhysicalMemory(), quota)
                .IsOk();
        aura::kernel::Console::Status(fs_ok, "Système de fichiers (tmpfs sur /)");
        aura::kernel::gfx::Splash::Advance(30, "Système de fichiers");
        if (!fs_ok) {
            aura::kernel::Panic("Le système de fichiers racine n'a pas pu être monte.");
        }
    }

    // --- 4 bis quater. Modèle de périphériques, et énumération du bus PCI ---
    // Après l'espace d'adressage du noyau, dont la projection d'une fenêtre
    // ECAM dépend ; avant l'IOMMU, qui a besoin de savoir quels périphériques
    // existent pour décider lesquels isoler. L'énumération PCI est désormais
    // le travail d'un pilote comme les autres : celui du pont hôte, lié ici.
    {
        const auto devices = aura::kernel::dev::InitialiseDevices();
        aura::kernel::Console::Status(devices.IsOk(), "Modèle de périphériques (/dev)");
        if (devices.IsError()) {
            aura::kernel::Console::Printf("  Erreur                    : %s\n",
                                    aura::kernel::dev::Describe(devices.Error()));
        }
        const auto summary = aura::kernel::dev::Summarise();
        aura::kernel::Console::Printf(
            "  Périphériques             : %u déclarés, %u liés, %u en attente (%u bus, %u pilotes)\n",
            static_cast<unsigned>(summary.devices), static_cast<unsigned>(summary.bound),
            static_cast<unsigned>(summary.deferred), static_cast<unsigned>(summary.buses),
            static_cast<unsigned>(summary.drivers));
        if (summary.rejected != 0 || summary.platform_skipped != 0) {
            aura::kernel::Console::Printf(
                "  Non déclarés              : %u faute de place, %u hors de portée\n",
                static_cast<unsigned>(summary.rejected),
                static_cast<unsigned>(summary.platform_skipped));
        }

        const auto pci = aura::kernel::pci::Pci();
        if (pci.IsSome()) {
            aura::kernel::Console::Printf(
                "  Bus PCI                   : %u fonction(s) sur %u segment(s) (%s)\n",
                static_cast<unsigned>(pci.Value()->DeviceCount()),
                static_cast<unsigned>(pci.Value()->SegmentCount()),
                aura::kernel::pci::Describe(pci.Value()->SegmentAt(0).Mechanism()));
        }
    }
    aura::kernel::gfx::Splash::Advance(48, "Périphériques et bus");
    aura::kernel::test::Runner::RunPhase(aura::kernel::test::Phase::Pci);

    // --- 4 ter. Isolation des accès directs à la mémoire ---
    // Avant l'allocateur DMA, et non après : c'est lui qui demandera des
    // adresses de périphérique, et il ne peut pas le faire à une unité qui
    // n'existe pas encore. L'ordre inverse ouvrirait en outre une fenêtre —
    // courte, mais réelle — pendant laquelle des tampons seraient distribués
    // sans traduction.
    {
        const bool iommu_ok = aura::kernel::memory::InitialiseIommu().IsOk();
        aura::kernel::Console::Status(iommu_ok, "Isolation DMA (IOMMU)");
        if (iommu_ok) {
            const auto& capacites = aura::kernel::memory::Iommu().Capabilities();
            aura::kernel::Console::Printf("  Unite de traduction       : %s\n",
                                    aura::kernel::memory::Iommu().Name());
            if (aura::kernel::memory::Iommu().IsPresent()) {
                aura::kernel::Console::Printf(
                    "  Espace périphérique       : %u bits, %u domaine(s)\n",
                    static_cast<unsigned>(capacites.device_address_bits),
                    static_cast<unsigned>(capacites.max_domains));
            }
        }
    }

    // --- 4 quater. Tampons DMA et projection des périphériques ---
    aura::kernel::Console::Status(
        aura::kernel::memory::InitialiseDma(aura::kernel::memory::PhysicalMemory()).IsOk(),
        "Allocateur DMA");

    // --- 4 quater bis. Liaisons reportées faute de DMA ---
    // Les pilotes virtio ont été proposés à leurs périphériques avant que
    // l'allocateur DMA n'existe, et ont répondu « plus tard ». C'est
    // maintenant : leurs files et leurs tampons peuvent être alloués.
    // virtio-sound en profite pour s'enregistrer comme backend audio.
    {
        aura::kernel::dev::Devices().RetryDeferred();
        const auto summary = aura::kernel::dev::Summarise();
        aura::kernel::Console::Printf(
            "  Liaisons reportées        : relancées, %u lié(s), %u en attente\n",
            static_cast<unsigned>(summary.bound), static_cast<unsigned>(summary.deferred));
    }

    // --- 4 quater ter. Sortie audio ---
    // Les contrôleurs utilisent l'allocateur DMA, désormais en service. La
    // façade choisit HDA, puis virtio-sound, puis AC'97.
    {
        const bool audio_ok = aura::kernel::audio::Initialise();
        if (audio_ok) {
            const auto& info = aura::kernel::audio::DeviceInfo();
            aura::kernel::Console::Status(true, "Sortie audio");
            aura::kernel::Console::Printf(
                "  Contrôleur audio          : %s\n",
                aura::kernel::audio::BackendName());
            aura::kernel::Console::Printf("  Format audio              : %lu Hz, %lu canal(aux), %lu bits\n",
                                    static_cast<unsigned long>(info.sample_rate),
                                    static_cast<unsigned long>(info.channels),
                                    static_cast<unsigned long>(info.bits));
        } else {
            // Une machine sans contrôleur audio reste parfaitement valide.
            aura::kernel::Console::PrintLine("  Sortie audio              : indisponible");
        }
    }
    // Tous les pilotes sont lies, graphiques compris : premiere image de
    // l'ecran de demarrage, a la taille definitive (virtio-gpu l'a deja fait
    // apparaitre en adoptant l'ecran ; sinon, sur le framebuffer du chargeur).
    aura::kernel::gfx::Splash::DriversReady();
    aura::kernel::test::Runner::RunPhase(aura::kernel::test::Phase::Device);
    aura::kernel::test::Runner::RunPhase(aura::kernel::test::Phase::Dma);
    aura::kernel::test::Runner::RunPhase(aura::kernel::test::Phase::Iommu);

    // --- 4 quinquies. Ordonnanceur du cœur d'amorçage ---
    // Il doit exister avant la minuterie : le premier tick cherchera un
    // ordonnanceur à prévenir, et n'en trouvant pas, la préemption ne
    // démarrerait jamais.
    aura::kernel::Console::Status(
        aura::kernel::sched::InitialiseLocalScheduler(aura::kernel::memory::PhysicalMemory()),
        "Ordonnanceur du cœur d'amorçage");
    aura::kernel::gfx::Splash::Advance(62, "Ordonnanceur");

    // --- 4 quinquies bis. Processus et boites aux lettres ---
    aura::kernel::Console::Status(aura::kernel::proc::InitialiseProcesses(),
                            "Gestionnaire de processus");

    // --- 4 sexies. Routage définitif des interruptions de périphériques ---
    // Il vient ici, et pas plus tôt : sur x86_64 il projette le Local APIC et
    // l'IO-APIC, qui vivent bien au-delà de la fenêtre de périphériques que
    // l'espace du noyau couvre à l'identique — il lui faut donc le gestionnaire
    // de mémoire virtuelle. Et pas plus tard : la minuterie démasque sa ligne
    // juste après, et elle doit le faire auprès du contrôleur définitif.
    //
    // Un échec n'est pas fatal : le routage établi par `InitInterrupts` reste
    // en place, et sur x86_64 c'est le PIC 8259A qui continue de servir.
    aura::kernel::Console::Status(HAL::Interrupt::InitRouting(),                            "Routage des interruptions de périphériques");
    aura::kernel::Console::Printf("       contrôleur : %s\n",
                            HAL::Interrupt::ControllerName());

    // --- 5. Source de temps ---
    const bool timer_ok = HAL::Timer::Init(TIMER_FREQUENCY_HZ);
    aura::kernel::Console::Status(timer_ok, "Minuterie système");
    if (timer_ok) {
        HAL::Timer::SetHandler(OnTimerTick);

        // Le rappel de préemption est posé une fois ici, avant tout démarrage de
        // cœur secondaire : chacun le lira tel quel à l'armement de sa minuterie.
        HAL::Timer::SetLocalHandler(OnPreemptTick);
    }

    // --- 6. Les interruptions peuvent enfin être acceptées ---
    HAL::CPU::EnableInterrupts();
    aura::kernel::Console::Status(HAL::CPU::AreInterruptsEnabled(), "Interruptions activées");

    // --- 6 bis. Entrees physiques ---
    // Apres la minuterie et l'activation des interruptions : le pilote installe
    // ses gestionnaires dans la foulée de la configuration du controleur PS/2.
    const bool input_ok = aura::kernel::input::Initialise();
    aura::kernel::Console::Printf("  Entrees                   : %s%s\n",
                            aura::kernel::input::DriverName(),
                            input_ok ? "" : " (aucune entree physique)");

    // --- 6 bis. Tests exigeant les interruptions actives ---
    aura::kernel::test::Runner::RunPhase(aura::kernel::test::Phase::Sync);
    aura::kernel::test::Runner::RunPhase(aura::kernel::test::Phase::Vmm);

    // --- 6 bis (suite). Démarrage des cœurs secondaires ---
    // Apres les interruptions et le tas : un cœur réveille active les tables du
    // noyau et a besoin d'une pile, que seul le gestionnaire physique peut lui
    // donner.
    {
        const std::size_t online = aura::kernel::StartSecondaryCpus();
        aura::kernel::Console::Printf("[SMP] cœurs en ligne : %lu/%lu\n",
                                static_cast<unsigned long>(online),
                                static_cast<unsigned long>(aura::kernel::Topology().Count()));

        // La réception des IPI vient apres le démarrage, et non avant : sur
        // x86_64 elle exige le Local APIC, que seule la preparation du réveil
        // met en service. Les cœurs secondaires, eux, l'arment chacun a leur
        // arrivée.
        aura::kernel::Console::Status(aura::kernel::InitialiseIpi(),                                "Interruptions inter-processeurs");

        // L'invalidation entre cœurs n'à de sens qu'une fois les autres en
        // ligne, et elle devient obligatoire au meme instant : des lors que
        // plusieurs cœurs partagent les tables du noyau, une modification non
        // propagée laisse l'un d'eux traduire par une entrée périmée.
        aura::kernel::InitialiseShootdown();
    }

    // --- 6 ter. Tests de mémoire virtuelle avancée ---
    // Allocation paresseuse, Copy-on-Write et éviction : ils exigent que le
    // gestionnaire de fautes soit installe et les interruptions actives, l'un
    // des tests laissant le matériel fauter pour de bon.
    aura::kernel::test::Runner::RunPhase(aura::kernel::test::Phase::Late);
    // --- 6 quater. Tests multi-cœurs ---
    // La phase descendra a mesure que le SMP s’étoffe : elle devra suivre le
    // démarrage des cœurs secondaires, qui n'existe pas encore.
    aura::kernel::test::Runner::RunPhase(aura::kernel::test::Phase::Smp);
    aura::kernel::test::Runner::RunPhase(aura::kernel::test::Phase::Process);
    aura::kernel::gfx::Splash::Advance(76, "Processus et IPC");
    aura::kernel::Console::PrintLine("");
    PrintMemoryMap();

    aura::kernel::Console::Printf("Format de traduction       : %u niveaux, %u bits de virtuel\n",
                            arch::Paging::LEVELS,
                            arch::Memory::VIRTUAL_ADDRESS_BITS);
    aura::kernel::Console::Printf("Racine des tables de pages : 0x%016lx (%lu zones déclarées)\n",
                            static_cast<unsigned long>(
                                aura::kernel::memory::KernelSpace().Root().physical.Value()),
                            static_cast<unsigned long>(
                                aura::kernel::memory::KernelSpace().AreaCount()));
    {
        // Un bilan chiffre en fin de séquence : c'est la façon la plus directe
        // de repérer une carte mémoire mal interpretee.
        const auto& physical = aura::kernel::memory::PhysicalMemory();
        aura::kernel::Console::Printf(
            "Mémoire physique : %lu Mio libres sur %lu Mio (%lu Kio de métadonnées)\n",
            static_cast<unsigned long>(physical.FreePageCount() * 4096 / (1024 * 1024)),
            static_cast<unsigned long>(physical.TotalPageCount() * 4096 / (1024 * 1024)),
            static_cast<unsigned long>(physical.OverheadBytes() / 1024));
    }
    aura::kernel::Console::Printf("Fréquence de la minuterie  : %lu Hz\n",
                            static_cast<unsigned long>(HAL::Timer::Frequency()));
    {
        // Deux sources de temps, et la seconde n'est pas un luxe : le tick date a
        // la milliseconde, le compteur libre a la dizaine de nanosecondes.
        const std::uint64_t cadence = HAL::Timer::CounterFrequency();
        aura::kernel::Console::Printf(
            "Horloge monotone           : %lu kHz (%lu ns de résolution)\n\n",
            static_cast<unsigned long>(cadence / 1000),
            static_cast<unsigned long>(cadence != 0 ? 1'000'000'000ull / cadence : 0));
    }

    // --- 6 quater bis. Stockage persistant de /etc ---
    // Apres les tests des pilotes (ils ecrivent sur le disque, hors des zones
    // du magasin) et avant le userland, qui y trouve ses parametres et ses
    // comptes. Sans disque, /etc reste en memoire : le systeme le sait.
    {
        const auto store = aura::kernel::fs::InitialisePersistentStore(aura::kernel::memory::PhysicalMemory());
        const auto status = aura::kernel::fs::PersistentStoreStatus();
        aura::kernel::Console::Status(store.IsOk(), "Stockage persistant (/etc sur /dev/vda)");
        aura::kernel::Console::Printf("  Etat                      : %s, sequence %lu, %lu/%lu Kio\n",
                                aura::kernel::fs::Describe(status.state),
                                static_cast<unsigned long>(status.sequence),
                                static_cast<unsigned long>(status.used / 1024),
                                static_cast<unsigned long>(status.capacity / 1024));
    }

    // --- 6 quinquies. Autotests de la couche userland ---
    // Ils tournent avant le bilan pour etre comptes avec ceux du noyau. Les
    // services, eux, ne demarrent qu'apres la derniere ligne du noyau : le fil
    // d'amorcage n'a plus de travail a faire quand ils prennent la main, et
    // l'ordonnanceur n'a donc pas a lui rendre le processeur.
    aura::kernel::gfx::Splash::Advance(90, "Autotests du système");
    if (UserlandMain != nullptr) {
        UserlandMain();
    }

    // --- 6 sexies. Banc d'essai ---
    // Il tourne après les autotests userland pour ne pas modifier l'état dont
    // ceux-ci dépendent, et avant le bilan pour que ses échecs comptent.
    aura::kernel::test::Runner::RunPhase(aura::kernel::test::Phase::Stress);

    aura::kernel::test::Runner::PrintSummary();
    aura::kernel::Console::PrintLine("");

    aura::kernel::Console::SetColor(Color::LightGreen, Color::Black);
    aura::kernel::Console::PrintLine("Kernel initialise. Passage a la couche Userland.");

    // Marqueur destine a l'outillage, et non au lecteur : la cible `make test`
    // le recherche pour conclure que l'amorçage est allé jusqu'au bout. Le
    // reformuler ferait échouer les tests de toutes les architectures, d'où sa
    // forme volontairement mécanique.
    aura::kernel::Console::PrintLine("[BOOT] amorçage terminé");
    aura::kernel::Console::SetColor(Color::LightGray, Color::Black);

    // --- Récapitulatif encadre ---
    //
    // Rien d'indispensable, et c'est justement le point : ce cadre exerce a
    // l'amorçage tout ce dont un affichage un peu soigne aura besoin — trace de
    // bordures, positionnement absolu, accents. Un défaut de rendu s'y voit du
    // premier coup d'œil, la ou il resterait invisible dans un flot de texte.
    if (const auto resSize = aura::kernel::Console::Size(); resSize.IsOk()) {
        constexpr std::uint16_t HAUTEUR = 6;
        constexpr std::uint16_t LARGEUR = 46;

        const auto ligne = static_cast<std::uint16_t>(resSize.Value().rows - HAUTEUR);
        const auto colonne =
            static_cast<std::uint16_t>((resSize.Value().columns - LARGEUR) / 2);

        (void)aura::kernel::Console::Fill(ligne, colonne, HAUTEUR, LARGEUR);

        if (aura::kernel::Console::DrawFrame(ligne, colonne, HAUTEUR, LARGEUR,
                                       "Système prêt",
                                       aura::kernel::Console::BoxStyle::Double)
                .IsOk()) {
            const auto texte = static_cast<std::uint16_t>(colonne + 2);

            if (aura::kernel::Console::MoveTo(static_cast<std::uint16_t>(ligne + 1), texte)
                    .IsOk()) {
                aura::kernel::Console::Printf("Cœurs en ligne  : %lu",
                                        static_cast<unsigned long>(
                                            aura::kernel::Topology().OnlineCount()));
            }
            if (aura::kernel::Console::MoveTo(static_cast<std::uint16_t>(ligne + 2), texte)
                    .IsOk()) {
                aura::kernel::Console::Printf("Mémoire libre   : %lu Mio",
                                        static_cast<unsigned long>(
                                            aura::kernel::memory::PhysicalMemory()
                                                .FreePageCount() * 4096 / (1024 * 1024)));
            }
            if (aura::kernel::Console::MoveTo(static_cast<std::uint16_t>(ligne + 3), texte)
                    .IsOk()) {
                aura::kernel::Console::Printf("Somme CRC-32C   : %s",
                                        aura::kernel::lib::Crc32Backend());
            }
            if (aura::kernel::Console::MoveTo(static_cast<std::uint16_t>(ligne + 4), texte)
                    .IsOk()) {
                aura::kernel::Console::Printf("Horloge         : %s", HAL::Rtc::Name());
            }
        }

        // Le curseur repart sous le cadre : la suite du journal ne doit pas
        // écrire par-dessus.
        (void)aura::kernel::Console::MoveTo(
            static_cast<std::uint16_t>(resSize.Value().rows - 1), 0);
    }


    // --- 7. Demarrage effectif des services ---
    // Apres le bilan et le marqueur de boot : les services sont asynchrones,
    // et le fil d'amorçage n'a plus de progression a garantir.
    aura::kernel::gfx::Splash::Finish();
    if (UserlandStart != nullptr) {
        UserlandStart();
    }

    // --- 8. Boucle de repos ---
    // Le noyau n'a plus rien à faire de lui-même : seules les interruptions le
    // réveilleront désormais.
    for (;;) {
        HAL::CPU::Halt();
    }
}
