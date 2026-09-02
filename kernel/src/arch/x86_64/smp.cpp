#include "arch/x86_64/smp.hpp"

#include "acpi.hpp"
#include "arch/current_paging.hpp"
#include "cpu/ipi.hpp"
#include "hal/cpu.hpp"
#include "hal/interrupt.hpp"
#include "hal/io.hpp"
#include <new>

#include "kernel/memory.hpp"
#include "memory/mmio/mmio_mapping.hpp"
#include "memory/vmm/kernel_space.hpp"

/// Bornes du trampoline, posees par l'assembleur.
extern "C" const char x86_64_trampoline_start[];
extern "C" const char x86_64_trampoline_end[];

/// Point d'entree generique, appele par le trampoline une fois en 64 bits.
extern "C" void SecondaryEntry(std::uint64_t hardware_id);

namespace x86_64 {

namespace {

    namespace Page = kernel::memory::Page;
    using kernel::memory::PhysicalAddress;
    using kernel::memory::VirtualAddress;

    // --- Registres du Local APIC, en decalage depuis sa base ---
    constexpr std::uint64_t APIC_ID       = 0x020;
    constexpr std::uint64_t APIC_SPURIOUS = 0x0F0;
    constexpr std::uint64_t APIC_ICR_LOW  = 0x300;
    constexpr std::uint64_t APIC_ICR_HIGH = 0x310;

    /// Bit 8 de SPURIOUS : met l'APIC en service.
    constexpr std::uint32_t APIC_ENABLE = 1u << 8;

    /// Registre de fin d'interruption du Local APIC.
    constexpr std::uint64_t APIC_EOI = 0x0B0;

    /**
     * @brief Vecteur reserve aux IPI du noyau.
     *
     * Choisi haut, au-dessus des lignes du PIC remappees en 32..47 : les
     * priorites de l'APIC suivent le numero de vecteur, et un IPI doit passer
     * devant les interruptions de peripheriques.
     */
    constexpr std::uint32_t IPI_VECTOR = 0xF0;

    // --- Champs de l'ICR ---
    constexpr std::uint32_t ICR_INIT           = 0x0500;
    constexpr std::uint32_t ICR_STARTUP        = 0x0600;
    constexpr std::uint32_t ICR_LEVEL_ASSERT   = 0x4000;
    constexpr std::uint32_t ICR_DELIVERY_BUSY  = 0x1000;

    /// Decalages, dans la page du trampoline, des parametres du réveil.
    constexpr std::uint64_t DATA_PML4  = 0xF00;
    constexpr std::uint64_t DATA_STACK = 0xF08;
    constexpr std::uint64_t DATA_ENTRY = 0xF10;

    bool          g_ready = false;
    std::uint64_t g_apic  = 0;

    /**
     * @brief Projection des registres du Local APIC.
     *
     * Batie par placement new dans un tampon brut, et **jamais detruite**. Un
     * objet global a destructeur exigerait `__cxa_atexit`, que le noyau ne
     * fournit pas — et il n'y à de toute facon rien a detruire : relacher cette
     * projection demapperait des registres dont le noyau se sert en permanence.
     */
    alignas(kernel::memory::MmioRegion)
        std::uint8_t g_apic_storage[sizeof(kernel::memory::MmioRegion)];

    [[nodiscard]] std::uint32_t ApicRead(std::uint64_t offset) {
        return HAL::IO::MmioRead32(g_apic + offset);
    }

    void ApicWrite(std::uint64_t offset, std::uint32_t value) {
        HAL::IO::MmioWrite32(g_apic + offset, value);
    }

    /// Attend que la derniere commande inter-processeurs soit partie.
    void WaitDelivery() {
        for (int spins = 0; spins < 1'000'000; ++spins) {
            if ((ApicRead(APIC_ICR_LOW) & ICR_DELIVERY_BUSY) == 0) {
                return;
            }
            HAL::CPU::Relax();
        }
    }

    /// Ecrit une commande brute dans l'ICR, a destination d'un APIC.
    void SendCommand(std::uint32_t apic_id, std::uint32_t command) {
        // Le destinataire s'ecrit en premier : ecrire la partie basse declenche
        // l'envoi, et l'ordre inverse expedierait la commande a l'ancien.
        ApicWrite(APIC_ICR_HIGH, apic_id << 24);
        ApicWrite(APIC_ICR_LOW, command);
        WaitDelivery();
    }

    void OnIpi(const HAL::Interrupt::Frame&) {
        kernel::ServiceIpi();

        // L'acquittement vient **apres** le traitement : ecrire EOI d'abord
        // autoriserait un second IPI a s'imbriquer dans le premier.
        HAL::IO::MmioWrite32(g_apic + APIC_EOI, 0);
    }

    /// Attente grossiere, faute d'une source de temps utilisable ici.
    void ShortDelay(int rounds) {
        for (int index = 0; index < rounds * 1000; ++index) {
            HAL::CPU::Relax();
        }
    }

} /* namespace */

bool Smp::Prepare() {
    if (g_ready) {
        return true;
    }

    const std::uint64_t physical = Acpi::LocalApicAddress();
    if (physical == 0) {
        return false;
    }

    // --- Projection des registres du Local APIC ---
    //
    // Ils vivent a 0xFEE0_0000, bien au-dela de la fenetre des peripheriques que
    // l'espace du noyau projette a l'identique. C'est exactement le cas d'usage
    // de MapDevice, qui impose MemoryType::Device : projeter des registres en
    // memoire normale autoriserait le processeur a fusionner deux ecritures ou
    // a les reordonner, et une commande inter-processeurs se perdrait.
    auto region = kernel::memory::MapDevice(PhysicalAddress{physical}, Page::SIZE,
                                            "local apic");
    if (region.IsError()) {
        return false;
    }

    auto* mapped = new (static_cast<void*>(g_apic_storage))
        kernel::memory::MmioRegion(static_cast<kernel::memory::MmioRegion&&>(region.Value()));
    g_apic = mapped->Base().Value();

    // --- La page basse doit devenir executable ---
    //
    // L'espace du noyau projette le premier mega-octet en MemoryType::Device,
    // donc sans droit d'execution : c'est correct pour des registres, et
    // radicalement faux pour du code. Le trampoline y serait recopie puis
    // refuserait de s'executer, sans autre symptome qu'un cœur muet.
    kernel::memory::MemoryAttributes executable{};
    executable.permissions = kernel::memory::MemoryPermissions::ReadWriteExecute;
    executable.type        = kernel::memory::MemoryType::Normal;
    executable.privilege   = kernel::memory::Privilege::Kernel;
    executable.global      = true;

    const auto page = VirtualAddress{TRAMPOLINE_ADDRESS};
    const auto remapped = arch::Paging::Protect(kernel::memory::KernelSpace().Root(),
                                                page, Page::SIZE, executable);
    if (remapped.IsError()) {
        return false;
    }
    kernel::memory::KernelAddressSpace::Tlb::Shootdown(
        kernel::memory::VirtualRange::FromLength(page, Page::SIZE));

    // --- Recopie du trampoline ---
    const auto length = static_cast<std::size_t>(x86_64_trampoline_end -
                                                 x86_64_trampoline_start);
    if (length > DATA_PML4) {
        // Le trampoline empieterait sur les parametres deposes en fin de page.
        return false;
    }
    memcpy(reinterpret_cast<void*>(TRAMPOLINE_ADDRESS), x86_64_trampoline_start, length);

    // --- Parametres du réveil ---
    auto* data = reinterpret_cast<volatile std::uint64_t*>(TRAMPOLINE_ADDRESS);
    data[DATA_PML4 / 8]  = kernel::memory::KernelSpace().Root().physical.Value();
    data[DATA_ENTRY / 8] = reinterpret_cast<std::uint64_t>(&SecondaryEntry);

    g_ready = true;
    return true;
}

bool Smp::Start(kernel::HardwareCpuId hardware, kernel::memory::PhysicalAddress entry,
                kernel::memory::VirtualAddress stack_top) {
    if (!g_ready) {
        return false;
    }

    // La pile change à chaque cœur : elle est deposee juste avant le réveil.
    auto* data = reinterpret_cast<volatile std::uint64_t*>(TRAMPOLINE_ADDRESS);
    data[DATA_STACK / 8] = stack_top.Value();

    const auto apic_id = static_cast<std::uint32_t>(hardware.Value());
    const auto vector  = static_cast<std::uint32_t>(entry.Value() >> 12);

    // --- INIT ---
    SendCommand(apic_id, ICR_INIT | ICR_LEVEL_ASSERT);
    ShortDelay(10);

    // --- SIPI, deux fois ---
    //
    // Le second envoi n'est pas une superstition : la specification d'Intel le
    // prescrit, certains processeurs ignorant le premier. Un cœur deja parti au
    // premier SIPI ignore simplement le second.
    for (int attempt = 0; attempt < 2; ++attempt) {
        SendCommand(apic_id, ICR_STARTUP | vector);
        ShortDelay(2);
    }

    return true;
}

bool Smp::InitialiseIpi() {
    if (g_apic == 0) {
        return false;
    }

    // **Le Local APIC appartient à chaque cœur.** Ses registres sont bancarisés :
    // tous les cœurs les voient à la même adresse, mais chacun voit les siens.
    // Celui d'un cœur fraîchement réveillé est au repos et ne délivrera aucune
    // interruption tant que son bit d'activation n'est pas posé.
    //
    // L'oublier ne se voyait pas : tant que les cœurs secondaires interrogeaient
    // les IPI à la main dans leur boucle d'attente, tout fonctionnait. Le défaut
    // n'est apparu qu'en les faisant dormir sur `hlt`, où seule une vraie
    // interruption peut les réveiller.
    ApicWrite(APIC_SPURIOUS, ApicRead(APIC_SPURIOUS) | APIC_ENABLE | 0xFF);

    // La table des gestionnaires est commune : l'enregistrer plusieurs fois est
    // sans effet, et cela évite de distinguer le cœur d'amorçage des autres.
    return HAL::Interrupt::Register(IPI_VECTOR, &OnIpi);
}

void Smp::SendIpi(kernel::HardwareCpuId target) {
    // Mode de livraison « fixe » : le vecteur est celui que le destinataire a
    // enregistre, et l'APIC le presente comme une interruption ordinaire.
    SendCommand(static_cast<std::uint32_t>(target.Value()), IPI_VECTOR);
}

kernel::HardwareCpuId Smp::CurrentHardwareId() {
    return kernel::HardwareCpuId{HAL::CPU::CoreId()};
}

kernel::memory::PhysicalAddress Smp::Trampoline() {
    return PhysicalAddress{TRAMPOLINE_ADDRESS};
}

} /* namespace x86_64 */
