#include "gic.hpp"

#include "hal/io.hpp"

namespace aarch64::GIC {

namespace {

    // --- Registres du distributeur (GICD) ---
    constexpr HAL::VirtAddr GICD_CTLR       = DISTRIBUTOR_BASE + 0x000; // Contrôle global
    constexpr HAL::VirtAddr GICD_TYPER      = DISTRIBUTOR_BASE + 0x004; // Nombre de lignes
    constexpr HAL::VirtAddr GICD_ISENABLER  = DISTRIBUTOR_BASE + 0x100; // Set-enable (1 bit/INTID)
    constexpr HAL::VirtAddr GICD_ICENABLER  = DISTRIBUTOR_BASE + 0x180; // Clear-enable
    constexpr HAL::VirtAddr GICD_ICPENDR    = DISTRIBUTOR_BASE + 0x280; // Clear-pending
    constexpr HAL::VirtAddr GICD_IPRIORITYR = DISTRIBUTOR_BASE + 0x400; // Priorité (1 octet/INTID)
    constexpr HAL::VirtAddr GICD_ITARGETSR  = DISTRIBUTOR_BASE + 0x800; // Cœur cible (1 octet/INTID)

    /// Registre d'emission des interruptions logicielles entre coeurs.
    constexpr HAL::VirtAddr GICD_SGIR = DISTRIBUTOR_BASE + 0xF00;

    // --- Registres de l'interface CPU (GICC) ---
    constexpr HAL::VirtAddr GICC_CTLR = CPU_INTERFACE_BASE + 0x00; // Contrôle de l'interface
    constexpr HAL::VirtAddr GICC_PMR  = CPU_INTERFACE_BASE + 0x04; // Seuil de priorité
    constexpr HAL::VirtAddr GICC_BPR  = CPU_INTERFACE_BASE + 0x08; // Binary point
    constexpr HAL::VirtAddr GICC_IAR  = CPU_INTERFACE_BASE + 0x0C; // Acquittement
    constexpr HAL::VirtAddr GICC_EOIR = CPU_INTERFACE_BASE + 0x10; // Fin d'interruption

    /// Nombre d'INTID effectivement implémentés, lu dans GICD_TYPER.
    std::uint32_t g_interrupt_count = 32;

} /* namespace */

bool Init(void) {
    // GICD_TYPER.ITLinesNumber : (valeur + 1) * 32 lignes implémentées.
    const std::uint32_t lines = (HAL::IO::MmioRead32(GICD_TYPER) & 0x1F) + 1;
    g_interrupt_count = lines * 32;
    if (g_interrupt_count > MAX_INTERRUPTS) {
        g_interrupt_count = MAX_INTERRUPTS;
    }

    // Distributeur au repos le temps de la configuration.
    HAL::IO::MmioWrite32(GICD_CTLR, 0);

    // Les 32 premiers INTID (SGI et PPI) sont gérés par banque, propres à chaque
    // cœur : leur configuration est fixée par le matériel et ne se touche pas ici.
    for (std::uint32_t intid = 32; intid < g_interrupt_count; intid += 32) {
        // Tout désactiver et purger les états pendants hérités du firmware.
        HAL::IO::MmioWrite32(GICD_ICENABLER + (intid / 32) * 4, 0xFFFF'FFFF);
        HAL::IO::MmioWrite32(GICD_ICPENDR + (intid / 32) * 4, 0xFFFF'FFFF);
    }

    // Priorité moyenne et routage vers le cœur 0 pour toutes les SPI.
    for (std::uint32_t intid = 32; intid < g_interrupt_count; intid += 4) {
        HAL::IO::MmioWrite32(GICD_IPRIORITYR + intid, 0xA0A0'A0A0);
        HAL::IO::MmioWrite32(GICD_ITARGETSR + intid, 0x0101'0101);
    }

    HAL::IO::MmioWrite32(GICD_CTLR, 1); // Distributeur en service (groupe 0)

    InitLocal();
    return true;
}

void InitLocal(void) {
    // Ces trois registres sont *bancarisés* : chaque cœur voit les siens à la
    // même adresse. Un cœur fraîchement réveillé a donc son interface au repos,
    // quoi qu'ait fait le cœur d'amorçage.
    //
    // PMR = 0xFF : aucune priorité n'est filtrée. Une valeur trop basse ferait
    // silencieusement disparaître toutes les interruptions.
    HAL::IO::MmioWrite32(GICC_PMR, 0xFF);
    HAL::IO::MmioWrite32(GICC_BPR, 0x00);
    HAL::IO::MmioWrite32(GICC_CTLR, 1); // Interface CPU en service

    HAL::IO::Barrier();
}

void Enable(std::uint32_t interrupt_id) {
    if (interrupt_id >= g_interrupt_count) {
        return;
    }

    // Registres « set-enable » : écrire 1 arme la ligne, écrire 0 ne fait rien.
    // Il faut donc écrire un mot ne contenant que le bit visé.
    HAL::IO::MmioWrite32(GICD_ISENABLER + (interrupt_id / 32) * 4,
                         1u << (interrupt_id % 32));
    HAL::IO::Barrier();
}

void Disable(std::uint32_t interrupt_id) {
    if (interrupt_id >= g_interrupt_count) {
        return;
    }

    HAL::IO::MmioWrite32(GICD_ICENABLER + (interrupt_id / 32) * 4,
                         1u << (interrupt_id % 32));
    HAL::IO::Barrier();
}

std::uint32_t Acknowledge(void) {
    // Les bits 0..9 portent l'INTID ; les bits 10..12 identifient le cœur
    // émetteur pour les SGI, dont on n'a pas l'usage ici.
    return HAL::IO::MmioRead32(GICC_IAR) & 0x3FF;
}

void EndOfInterrupt(std::uint32_t interrupt_id) {
    HAL::IO::MmioWrite32(GICC_EOIR, interrupt_id);
}

void SendSoftwareInterrupt(std::uint32_t target_index, std::uint32_t sgi_id) {
    if (sgi_id > 15 || target_index > 7) {
        return;
    }

    // Champ de destinataires explicite (filtre 0), un seul bit arme. Les SGI
    // portent les INTID 0 a 15 et sont les seules interruptions qu'un coeur
    // puisse lever chez un autre.
    const std::uint32_t commande = (1u << (16 + target_index)) | sgi_id;

    // La barriere precede l'envoi : ce que l'emetteur a ecrit en memoire doit
    // etre visible du destinataire avant que celui-ci ne soit interrompu.
    HAL::IO::Barrier();
    HAL::IO::MmioWrite32(GICD_SGIR, commande);
}

void SetPriority(std::uint32_t interrupt_id, std::uint8_t priority) {
    if (interrupt_id >= g_interrupt_count) {
        return;
    }

    HAL::IO::MmioWrite8(GICD_IPRIORITYR + interrupt_id, priority);
}

} /* namespace aarch64::GIC */
