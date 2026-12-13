#include "arch/x86_64/smp.hpp"

#include "arch/current_paging.hpp"
#include "cpu/ipi.hpp"
#include "hal/cpu.hpp"
#include "hal/interrupt.hpp"
#include "hal/timer.hpp"
#include "lapic.hpp"

#include "kernel/memory.hpp"
#include "memory/vmm/kernel_space.hpp"

/// Bornes du trampoline, posées par l'assembleur.
extern "C" const char x86_64_trampoline_start[];
extern "C" const char x86_64_trampoline_end[];

/// Point d'entrée générique, appelé par le trampoline une fois en 64 bits.
extern "C" void SecondaryEntry(std::uint64_t hardware_id);

namespace x86_64 {

namespace {

    namespace Page = aura::kernel::memory::Page;
    using aura::kernel::memory::PhysicalAddress;
    using aura::kernel::memory::VirtualAddress;

    /**
     * @brief Vecteur réservé aux IPI du noyau.
     *
     * Choisi haut, au-dessus des lignes du PIC remappées en 32..47 : les
     * priorités de l'APIC suivent le numéro de vecteur, et un IPI doit passer
     * devant les interruptions de périphériques.
     */
    constexpr std::uint32_t IPI_VECTOR = 0xF0;

    // --- Champs de l'ICR ---
    constexpr std::uint32_t ICR_INIT          = 0x0500;
    constexpr std::uint32_t ICR_STARTUP       = 0x0600;
    constexpr std::uint32_t ICR_LEVEL_ASSERT  = 0x4000;
    constexpr std::uint32_t ICR_DELIVERY_BUSY = 0x1000;

    /// Décalages, dans la page du trampoline, des paramètres du réveil.
    constexpr std::uint64_t DATA_PML4  = 0xF00;
    constexpr std::uint64_t DATA_STACK = 0xF08;
    constexpr std::uint64_t DATA_ENTRY = 0xF10;

    bool g_ready = false;

    // --- Ce que l'adresse du trampoline doit respecter ---
    //
    // Le SIPI ne transporte pas une adresse mais un **numéro de page sur huit
    // bits** : le cœur démarre à `vecteur << 12`. Trois contraintes en découlent,
    // qu'aucun message d'erreur ne rappellerait à l'exécution — un cœur mal
    // adressé démarre simplement ailleurs, et se tait.
    static_assert(Smp::TRAMPOLINE_ADDRESS % Page::SIZE == 0,
                  "Le trampoline doit commencer sur une frontière de page : "
                  "les douze bits de poids faible n'existent pas dans le SIPI.");
    static_assert(Smp::TRAMPOLINE_ADDRESS < (1u << 20),
                  "Le trampoline doit tenir sous le premier méga-octet : le "
                  "vecteur du SIPI ne porte que huit bits de numéro de page.");
    static_assert((Smp::TRAMPOLINE_ADDRESS >> 12) < 0xA0 ||
                      (Smp::TRAMPOLINE_ADDRESS >> 12) > 0xBF,
                  "Les vecteurs 0xA0 à 0xBF sont interdits au SIPI : cette plage "
                  "recouvre la mémoire vidéo du PC/AT. La contrainte ne figure "
                  "que dans la spécification multiprocesseur, pas dans le manuel "
                  "Intel 64.");

    /**
     * @brief Attend que la dernière commande inter-processeurs soit partie.
     *
     * @returns `false` si l'APIC ne l'a jamais acquittée. Le verdict est rendu
     *          plutôt qu me avalé : une commande de réveil qui n'est pas partie
     *          laisse un cœur éteint, et l'appelant doit pouvoir le dire.
     */
    [[nodiscard]] bool WaitDelivery() {
        for (int spins = 0; spins < 1'000'000; ++spins) {
            if ((LocalApic::Read(LocalApic::REG_ICR_LOW) & ICR_DELIVERY_BUSY) == 0) {
                return true;
            }
            HAL::CPU::Relax();
        }
        return false;
    }

    /// Écrit une commande brute dans l'ICR, à destination d'un APIC.
    [[nodiscard]] bool SendCommand(std::uint32_t apic_id, std::uint32_t command) {
        // Le destinataire s'écrit en premier : écrire la partie basse déclenche
        // l'envoi, et l'ordre inverse expédierait la commande à l'ancien.
        LocalApic::Write(LocalApic::REG_ICR_HIGH, apic_id << 24);
        LocalApic::Write(LocalApic::REG_ICR_LOW, command);
        return WaitDelivery();
    }

    void OnIpi(const HAL::Interrupt::Frame&) {
        aura::kernel::ServiceIpi();

        // L'acquittement vient **après** le traitement : écrire EOI d'abord
        // autoriserait un second IPI à s'imbriquer dans le premier.
        LocalApic::EndOfInterrupt();
    }

    /**
     * @brief Attente d'une durée **réelle**, mesurée sur l'horloge monotone.
     *
     * La séquence de réveil d'Intel donne des délais en millisecondes et en
     * microsecondes ; ils ne sont pas indicatifs. Un AP à qui l'on envoie le
     * SIPI trop tôt après l'INIT ne démarre pas, et rien ne le dit.
     *
     * La version précédente comptait des instructions `pause` : dix mille tours
     * pour « dix millisecondes ». Sur un processeur à trois gigahertz, un
     * `pause` coûte quelques dizaines de cycles — soit un dixième de
     * milliseconde pour la boucle entière, **cent fois moins que le délai
     * requis**. Cela passait sous émulation, où l'AP répond instantanément, et
     * aurait échoué sur du matériel réel sans le moindre message.
     *
     * L'horloge monotone existe depuis que le HPET est projeté, et elle est en
     * service bien avant le démarrage des cœurs : autant s'en servir.
     */
    void Delay(std::uint64_t microseconds) {
        const std::uint64_t duration = microseconds * 1000ull;

        if (HAL::Timer::CounterFrequency() == 0) {
            // Aucune source de temps : on retombe sur un comptage d'instructions,
            // faute de mieux. Généreux à dessein — trop attendre au démarrage ne
            // coûte qu'un instant, pas assez coûte un cœur.
            for (std::uint64_t spin = 0; spin < microseconds * 10'000ull; ++spin) {
                HAL::CPU::Relax();
            }
            return;
        }

        const std::uint64_t deadline = HAL::Timer::Nanoseconds() + duration;
        while (HAL::Timer::Nanoseconds() < deadline) {
            HAL::CPU::Relax();
        }
    }

} /* namespace */

bool Smp::Prepare() {
    if (g_ready) {
        return true;
    }

    // --- Les registres du Local APIC ---
    //
    // Idempotent : le routage des interruptions de périphériques les a
    // vraisemblablement déjà projetés, la bascule du PIC vers l'IO-APIC ayant
    // lieu bien avant le démarrage des cœurs. C'est le même APIC, et il n'y a
    // aucune raison d'en avoir deux projections.
    if (!LocalApic::Map()) {
        return false;
    }

    // --- La page basse doit devenir exécutable ---
    //
    // L'espace du noyau projette le premier méga-octet en MemoryType::Device,
    // donc sans droit d'exécution : c'est correct pour des registres, et
    // radicalement faux pour du code. Le trampoline y serait recopie puis
    // refuserait de s'exécuter, sans autre symptôme qu'un cœur muet.
    aura::kernel::memory::MemoryAttributes executable{};
    executable.permissions = aura::kernel::memory::MemoryPermissions::ReadWriteExecute;
    executable.type        = aura::kernel::memory::MemoryType::Normal;
    executable.privilege   = aura::kernel::memory::Privilege::Kernel;
    executable.global      = true;

    const auto page = VirtualAddress{TRAMPOLINE_ADDRESS};
    const auto remapped = arch::Paging::Protect(aura::kernel::memory::KernelSpace().Root(),
                                                page, Page::SIZE, executable);
    if (remapped.IsError()) {
        return false;
    }
    aura::kernel::memory::KernelAddressSpace::Tlb::Shootdown(
        aura::kernel::memory::VirtualRange::FromLength(page, Page::SIZE));

    // --- Recopie du trampoline ---
    const auto length = static_cast<std::size_t>(x86_64_trampoline_end -
                                                 x86_64_trampoline_start);
    if (length > DATA_PML4) {
        // Le trampoline empiéterait sur les paramètres déposés en fin de page.
        return false;
    }
    memcpy(reinterpret_cast<void*>(TRAMPOLINE_ADDRESS), x86_64_trampoline_start, length);

    // --- Paramètres du réveil ---
    auto* data = reinterpret_cast<volatile std::uint64_t*>(TRAMPOLINE_ADDRESS);
    data[DATA_PML4 / 8]  = aura::kernel::memory::KernelSpace().Root().physical.Value();
    data[DATA_ENTRY / 8] = reinterpret_cast<std::uint64_t>(&SecondaryEntry);

    g_ready = true;
    return true;
}

bool Smp::Start(aura::kernel::HardwareCpuId hardware, aura::kernel::memory::PhysicalAddress entry,
                aura::kernel::memory::VirtualAddress stack_top) {
    if (!g_ready) {
        return false;
    }

    // La pile change à chaque cœur : elle est déposée juste avant le réveil.
    auto* data = reinterpret_cast<volatile std::uint64_t*>(TRAMPOLINE_ADDRESS);
    data[DATA_STACK / 8] = stack_top.Value();

    const auto apic_id = static_cast<std::uint32_t>(hardware.Value());
    const auto vector  = static_cast<std::uint32_t>(entry.Value() >> 12);

    // --- INIT ---
    //
    // La spécification multiprocesseur d'Intel demande dix millisecondes entre
    // l'INIT et le SIPI. Ce n'est pas une marge de confort : un AP qui n'a pas
    // fini de se réinitialiser ignore le SIPI, et reste éteint sans un mot.
    if (!SendCommand(apic_id, ICR_INIT | ICR_LEVEL_ASSERT)) {
        return false;
    }
    Delay(10'000);

    // --- SIPI, une seule fois ---
    //
    // La spécification en prescrit deux, le second couvrant les processeurs qui
    // ignoreraient le premier. En pratique un seul suffit, et le second est
    // **dangereux** ici : un AP qui n'a pas encore quitté son état d'attente le
    // recevrait comme un second réveil.
    //
    // Le démarrage sérialisé d'AuraOS repose entièrement sur le fait qu'un
    // réveil vaut un cœur : le cœur réveillé lit `g_starting` pour savoir quel
    // CpuLocal lui revient, et incrémente le compteur des cœurs en ligne. Un
    // double réveil ferait compter deux fois le même processeur, et rejouerait
    // sur lui une initialisation d'ordonnanceur qu'il a déjà faite.
    //
    // Si le SIPI se perdait malgré tout, la couche générique le verrait : elle
    // attend que le cœur se déclare en ligne, et le laisse hors ligne sinon.
    if (!SendCommand(apic_id, ICR_STARTUP | vector)) {
        return false;
    }
    Delay(200);

    return true;
}

bool Smp::InitialiseIpi() {
    // **Le Local APIC appartient à chaque cœur.** Ses registres sont bancarisés :
    // tous les cœurs les voient à la même adresse, mais chacun voit les siens.
    // Celui d'un cœur fraîchement réveillé est au repos et ne délivrera aucune
    // interruption tant que son bit d'activation n'est pas posé.
    //
    // L'oublier ne se voyait pas : tant que les cœurs secondaires interrogeaient
    // les IPI à la main dans leur boucle d'attente, tout fonctionnait. Le défaut
    // n'est apparu qu'en les faisant dormir sur `hlt`, où seule une vraie
    // interruption peut les réveiller.
    if (!LocalApic::EnableLocal()) {
        return false;
    }

    // La table des gestionnaires est commune : l'enregistrer plusieurs fois est
    // sans effet, et cela évite de distinguer le cœur d'amorçage des autres.
    return HAL::Interrupt::Register(IPI_VECTOR, &OnIpi);
}

void Smp::SendIpi(aura::kernel::HardwareCpuId target) {
    // Mode de livraison « fixe » : le vecteur est celui que le destinataire a
    // enregistré, et l'APIC le présente comme une interruption ordinaire.
    (void)SendCommand(static_cast<std::uint32_t>(target.Value()), IPI_VECTOR);
}

aura::kernel::HardwareCpuId Smp::CurrentHardwareId() {
    return aura::kernel::HardwareCpuId{HAL::CPU::CoreId()};
}

aura::kernel::memory::PhysicalAddress Smp::Trampoline() {
    return PhysicalAddress{TRAMPOLINE_ADDRESS};
}

} /* namespace x86_64 */