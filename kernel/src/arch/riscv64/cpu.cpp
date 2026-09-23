#include "hal/cpu.hpp"

#include "arch/riscv64/arch_registers.hpp"
#include "hal/interrupt.hpp"
#include "hal/types.hpp"
#include "kernel/memory.hpp"
#include "kernel/string.hpp"
#include "sbi.hpp"
#include "trap.hpp"

namespace HAL {

Architecture CurrentArchitecture() {
    return Architecture::RiscV64;
}

const char* ArchitectureName() {
    return "riscv64";
}

} /* namespace HAL */

namespace HAL::CPU {

namespace {

    char g_vendor[48]        = "inconnu";
    bool g_vendor_detected   = false;

    /**
     * @brief Compose le nom du processeur.
     *
     * RISC-V n'a pas d'équivalent de CPUID : les registres d'identification
     * (mvendorid, marchid, mimpid) sont réservés au mode machine. Depuis le mode
     * superviseur, la seule identité accessible est celle du firmware SBI.
     */
    void DetectVendor() {
        g_vendor_detected = true;

        const char* firmware = riscv64::SBI::ImplementationName();
        const std::uint64_t version = riscv64::SBI::SpecificationVersion();

        std::size_t length = 0;
        for (const char* cursor = "RV64 sous ";
             *cursor != '\0' && length < sizeof(g_vendor) - 1; ++cursor) {
            g_vendor[length++] = *cursor;
        }
        for (const char* cursor = firmware;
             *cursor != '\0' && length < sizeof(g_vendor) - 1; ++cursor) {
            g_vendor[length++] = *cursor;
        }

        // La version tient sur deux champs : majeure aux bits 24..31, mineure
        // aux bits 0..23.
        if (version != 0 && length + 6 < sizeof(g_vendor)) {
            g_vendor[length++] = ' ';
            g_vendor[length++] = 'v';
            g_vendor[length++] = static_cast<char>('0' + ((version >> 24) & 0x7F) % 10);
            g_vendor[length++] = '.';
            g_vendor[length++] = static_cast<char>('0' + (version & 0xFFFFFF) % 10);
        }

        g_vendor[length] = '\0';
    }

} /* namespace */

bool Init(void) {
    DetectVendor();

    // Il n'y a ni GDT ni table de descripteurs à construire : le mode superviseur
    // ne connaît pas la segmentation. La seule chose à garantir est que le
    // vecteur de trappes armé par boot.S est bien en place, faute de quoi la
    // première exception partirait dans le vide.
    const auto stvec = RISCV_READ_CSR("stvec");
    if (stvec == 0) {
        return false;
    }

    // SUM interdit au noyau de lire les pages utilisateur par mégarde, MXR de
    // lire une page seulement exécutable : les deux restent désarmés tant qu'il
    // n'y a pas d'espace utilisateur, ce qui est le réglage le plus strict.
    RISCV_CLEAR_CSR("sstatus", riscv64::SSTATUS_SUM | riscv64::SSTATUS_MXR);

    return true;
}

void Halt() {
    // WFI suspend le hart jusqu'à la prochaine interruption. L'état de SIE
    // appartient à l'appelant : avec les interruptions masquées, le hart reste
    // figé, ce dont HaltForever a besoin.
    asm volatile("wfi");
}

void HaltForever(void) {
    for (;;) {
        DisableInterrupts();
        asm volatile("wfi");
    }
}

void Relax(void) {
    // `pause` appartient à l'extension Zihintpause, absente de certains cœurs.
    // Son encodage a été choisi pour être un `fence` inoffensif ailleurs, ce qui
    // le rend sûr à émettre inconditionnellement.
    asm volatile(".insn i 0x0F, 0, x0, x0, 0x010");
}

std::uint64_t CoreId(void) {
    // mhartid est réservé au mode machine : c'est boot.S qui a conservé la
    // valeur transmise par le firmware dans a0.
    return riscv64_boot_hart;
}

/**
 * @brief Définit le pointeur local (per-CPU).
 * @param pointer Pointeur vers la structure locale.
 *
 * Le registre `tp` est réservé par l'ABI au stockage local d'un fil. Le noyau
 * n'ayant pas de TLS, il se l'approprie pour son pointeur per-CPU — c'est ce que
 * fait Linux, et pour la même raison : aucune instruction ne l'écrase.
 */
void SetLocal(void* pointer) {
    asm volatile("mv tp, %0" : : "r"(pointer));
}

void* GetLocal(void) {
    void* pointer = nullptr;
    asm volatile("mv %0, tp" : "=r"(pointer));
    return pointer;
}

const char* VendorName(void) {
    // La détection se fait à la demande : VendorName peut être appelée pour la
    // bannière de démarrage avant même que CPU::Init n'ait eu lieu.
    if (!g_vendor_detected) {
        DetectVendor();
    }
    return g_vendor;
}

std::uint64_t Timestamp(void) {
    // Le CSR `time` est le compteur temps réel, lisible depuis le mode
    // superviseur et commun à tous les harts.
    return RISCV_READ_CSR("time");
}

bool InitInterrupts(void) {
    DisableInterrupts();
    return Interrupt::Init();
}

void DisableInterrupts(void) {
    RISCV_CLEAR_CSR("sstatus", riscv64::SSTATUS_SIE);
}

void EnableInterrupts(void) {
    RISCV_SET_CSR("sstatus", riscv64::SSTATUS_SIE);
}

bool AreInterruptsEnabled(void) {
    return (RISCV_READ_CSR("sstatus") & riscv64::SSTATUS_SIE) != 0;
}

} /* namespace HAL::CPU */