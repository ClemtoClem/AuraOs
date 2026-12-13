/**
 * @file gic.cpp
 * @brief Gestionnaire d'interruptions générique ARM (GIC v2 / v3).
 */
#include "gic.hpp"

#include "arch/aarch64/arch_registers.hpp"
#include "cpu/topology.hpp"
#include "hal/io.hpp"

namespace aarch64::GIC {

namespace {

    // ========================================================================
    // Registres communs aux deux versions
    // ========================================================================

    constexpr HAL::VirtAddr GICD_CTLR       = DISTRIBUTOR_BASE + 0x0000;
    constexpr HAL::VirtAddr GICD_TYPER      = DISTRIBUTOR_BASE + 0x0004;
    constexpr HAL::VirtAddr GICD_IGROUPR    = DISTRIBUTOR_BASE + 0x0080;
    constexpr HAL::VirtAddr GICD_ISENABLER  = DISTRIBUTOR_BASE + 0x0100;
    constexpr HAL::VirtAddr GICD_ICENABLER  = DISTRIBUTOR_BASE + 0x0180;
    constexpr HAL::VirtAddr GICD_ICPENDR    = DISTRIBUTOR_BASE + 0x0280;
    constexpr HAL::VirtAddr GICD_IPRIORITYR = DISTRIBUTOR_BASE + 0x0400;
    constexpr HAL::VirtAddr GICD_ITARGETSR  = DISTRIBUTOR_BASE + 0x0800;  // v2 seule
    constexpr HAL::VirtAddr GICD_SGIR       = DISTRIBUTOR_BASE + 0x0F00;  // v2 seule
    constexpr HAL::VirtAddr GICD_IROUTER    = DISTRIBUTOR_BASE + 0x6000;  // v3 seule

    /**
     * @brief Registre d'identification périphérique n°2 — **à deux adresses**.
     *
     * Ses bits 7..4 portent la révision de l'architecture : 2 pour un GICv2,
     * 3 pour un GICv3. C'est la façon la plus sûre de reconnaître le contrôleur,
     * le distributeur étant toujours là quoi qu'en dise le Device Tree.
     *
     * Encore faut-il le lire au bon endroit, et les deux versions ne le placent
     * pas au même décalage : 0xFE8 en v2, 0xFFE8 en v3. Ce n'est pas un détail
     * de spécification — le distributeur d'un GICv2 n'occupe que quatre kilo-octets,
     * et lire 0xFFE8 y sort de la région projetée : QEMU répond par un *abort*
     * externe, que rien n'attrape à ce stade du démarrage.
     *
     * D'où l'ordre : on interroge d'abord l'adresse de la v2, qui est sûre sur
     * les deux ; celle de la v3 n'est lue que si la première n'a rien reconnu.
     */
    constexpr HAL::VirtAddr GICD_PIDR2_V2 = DISTRIBUTOR_BASE + 0x0FE8;
    constexpr HAL::VirtAddr GICD_PIDR2_V3 = DISTRIBUTOR_BASE + 0xFFE8;

    constexpr std::uint32_t PIDR2_ARCH_SHIFT = 4;
    constexpr std::uint32_t PIDR2_ARCH_MASK  = 0xF;

    Version       g_version         = Version::None;
    std::uint32_t g_interrupt_count = 32;

    /**
     * @brief Index dense du cœur courant, ou 0 avant que la topologie n'existe.
     * @return Indice du cœur courant.
     */
    [[nodiscard]] std::size_t CurrentSlot() {
        if (!aura::kernel::Topology().IsInitialised()) {
            return 0;
        }
        const std::size_t index = aura::kernel::Topology().Current().Id().Index();
        return (index < aura::kernel::MAX_CPUS) ? index : 0;
    }

    // ========================================================================
    // GICv2 — interface CPU projetée en mémoire
    // ========================================================================

    namespace v2 {

        constexpr HAL::VirtAddr GICC_CTLR = CPU_INTERFACE_BASE + 0x00;
        constexpr HAL::VirtAddr GICC_PMR  = CPU_INTERFACE_BASE + 0x04;
        constexpr HAL::VirtAddr GICC_BPR  = CPU_INTERFACE_BASE + 0x08;
        constexpr HAL::VirtAddr GICC_IAR  = CPU_INTERFACE_BASE + 0x0C;
        constexpr HAL::VirtAddr GICC_EOIR = CPU_INTERFACE_BASE + 0x10;

        void InitLocal() {
            // Ces trois registres sont *bancarisés* : chaque cœur voit les siens
            // à la même adresse. Un cœur fraîchement réveillé a donc son
            // interface au repos, quoi qu'ait fait le cœur d'amorçage.
            //
            // PMR = 0xFF : aucune priorité n'est filtrée. Une valeur trop basse
            // ferait silencieusement disparaître toutes les interruptions.
            HAL::IO::MmioWrite32(GICC_PMR, 0xFF);
            HAL::IO::MmioWrite32(GICC_BPR, 0x00);
            HAL::IO::MmioWrite32(GICC_CTLR, 1); // Interface CPU en service

            HAL::IO::Barrier();
        }

        void Init() {
            // Distributeur au repos le temps de la configuration.
            HAL::IO::MmioWrite32(GICD_CTLR, 0);

            // Les 32 premiers INTID (SGI et PPI) sont gérés par banque, propres
            // à chaque cœur : leur configuration ne se touche pas ici.
            for (std::uint32_t intid = 32; intid < g_interrupt_count; intid += 32) {
                HAL::IO::MmioWrite32(GICD_ICENABLER + (intid / 32) * 4, 0xFFFF'FFFF);
                HAL::IO::MmioWrite32(GICD_ICPENDR + (intid / 32) * 4, 0xFFFF'FFFF);
            }

            // Priorité moyenne et routage vers le cœur 0 pour toutes les SPI.
            for (std::uint32_t intid = 32; intid < g_interrupt_count; intid += 4) {
                HAL::IO::MmioWrite32(GICD_IPRIORITYR + intid, 0xA0A0'A0A0);
                HAL::IO::MmioWrite32(GICD_ITARGETSR + intid, 0x0101'0101);
            }

            HAL::IO::MmioWrite32(GICD_CTLR, 1); // Distributeur en service (groupe 0)
        }

        void Enable(std::uint32_t intid) {
            // Registres « set-enable » : écrire 1 arme la ligne, écrire 0 ne fait
            // rien. Il faut donc écrire un mot ne contenant que le bit visé.
            HAL::IO::MmioWrite32(GICD_ISENABLER + (intid / 32) * 4,
                                 1u << (intid % 32));
            HAL::IO::Barrier();
        }

        void Disable(std::uint32_t intid) {
            HAL::IO::MmioWrite32(GICD_ICENABLER + (intid / 32) * 4,
                                 1u << (intid % 32));
            HAL::IO::Barrier();
        }

        std::uint32_t Acknowledge() {
            // Les bits 0..9 portent l'INTID ; les bits 10..12 identifient le cœur
            // émetteur pour les SGI, dont on n'a pas l'usage ici.
            return HAL::IO::MmioRead32(GICC_IAR) & 0x3FF;
        }

        void EndOfInterrupt(std::uint32_t intid) {
            HAL::IO::MmioWrite32(GICC_EOIR, intid);
        }

        void SetPriority(std::uint32_t intid, std::uint8_t priority) {
            HAL::IO::MmioWrite8(GICD_IPRIORITYR + intid, priority);
        }

        void SendSoftwareInterrupt(std::uint32_t target_index, std::uint32_t sgi_id) {
            // Champ de destinataires explicite (filtre 0), un seul bit armé.
            const std::uint32_t commande = (1u << (16 + target_index)) | sgi_id;

            // La barrière précède l'envoi : ce que l'émetteur a écrit en mémoire
            // doit être visible du destinataire avant qu'il ne soit interrompu.
            HAL::IO::Barrier();
            HAL::IO::MmioWrite32(GICD_SGIR, commande);
        }

    } /* namespace v2 */

    // ========================================================================
    // GICv3 — interface CPU en registres système, redistributeur par cœur
    // ========================================================================

    namespace v3 {

        // --- Bits de GICD_CTLR en v3 ---
        /// Affinity Routing Enable : sans lui, `GICD_IROUTER` est ignoré.
        constexpr std::uint32_t CTLR_ARE_NS      = 1u << 4;
        
        /// Autorise le groupe 1 non sécurisé, celui où vit tout ce que le noyau voit.
        constexpr std::uint32_t CTLR_ENABLE_GRP1 = 1u << 1;

        // --- Registres d'un redistributeur ---
        constexpr std::uint64_t GICR_TYPER  = 0x0008;  ///< 64 bits : affinité servie
        constexpr std::uint64_t GICR_WAKER  = 0x0014;

        /// Le second cadre de 64 Kio d'un redistributeur porte SGI et PPI.
        constexpr std::uint64_t GICR_SGI_OFFSET = 0x1'0000;
        
        /// Pas entre deux redistributeurs : deux cadres de 64 Kio.
        constexpr std::uint64_t GICR_STRIDE = 0x2'0000;

        constexpr std::uint64_t GICR_IGROUPR0   = GICR_SGI_OFFSET + 0x0080;
        constexpr std::uint64_t GICR_ISENABLER0 = GICR_SGI_OFFSET + 0x0100;
        constexpr std::uint64_t GICR_ICENABLER0 = GICR_SGI_OFFSET + 0x0180;
        constexpr std::uint64_t GICR_IPRIORITYR = GICR_SGI_OFFSET + 0x0400;

        /// GICR_WAKER : le cœur dort, et ses enfants aussi.
        constexpr std::uint32_t WAKER_PROCESSOR_SLEEP = 1u << 1;
        constexpr std::uint32_t WAKER_CHILDREN_ASLEEP = 1u << 2;

        /// GICR_TYPER : ce redistributeur est le dernier de la chaîne.
        constexpr std::uint64_t TYPER_LAST = 1ull << 4;

        /**
         * @brief Redistributeur de chaque cœur, retenu à sa première recherche.
         *
         * Le trouver demande de parcourir la chaîne en comparant les affinités :
         * c'est bon marché une fois, absurde à chaque autorisation de PPI.
         */
        HAL::VirtAddr g_redistributor[aura::kernel::MAX_CPUS] = {};

        /**
         * @brief Affinité du cœur courant, recollée depuis MPIDR_EL1.
         * @return Valeur d'affinité sur 32 bits.
         */
        [[nodiscard]] std::uint32_t CurrentAffinity() {
            const std::uint64_t mpidr = AARCH64_READ_SYSREG("mpidr_el1");

            return static_cast<std::uint32_t>(
                ((mpidr >> 32) & 0xFFull) << 24 |   // Aff3
                ((mpidr >> 16) & 0xFFull) << 16 |   // Aff2
                ((mpidr >> 8) & 0xFFull) << 8 |     // Aff1
                (mpidr & 0xFFull));                 // Aff0
        }

        /**
         * @brief Le redistributeur du cœur courant.
         *
         * Les cadres se succèdent à pas fixe ; chacun déclare dans son
         * `GICR_TYPER` l'affinité du cœur qu'il sert, et le dernier porte un
         * drapeau. On parcourt jusqu'à retrouver la sienne.
         *
         * @returns 0 si aucun cadre ne réclame ce cœur — ce qui ne devrait pas
         *          arriver, et vaut mieux qu'écrire dans celui d'un autre.
         */
        [[nodiscard]] HAL::VirtAddr FindRedistributor() {
            const std::size_t slot = CurrentSlot();
            if (g_redistributor[slot] != 0) {
                return g_redistributor[slot];
            }

            const std::uint32_t wanted = CurrentAffinity();

            HAL::VirtAddr frame = REDISTRIBUTOR_BASE;
            for (std::size_t guard = 0; guard < aura::kernel::MAX_CPUS; ++guard) {
                const std::uint64_t typer = HAL::IO::MmioRead64(frame + GICR_TYPER);

                if (static_cast<std::uint32_t>(typer >> 32) == wanted) {
                    g_redistributor[slot] = frame;
                    return frame;
                }
                if ((typer & TYPER_LAST) != 0) {
                    break;
                }
                frame += GICR_STRIDE;
            }

            return 0;
        }

        void InitLocal() {
            // 1. Autoriser l'accès à l'interface CPU **par registres système**.
            //    Sans ce bit, tout `msr ICC_*` lève une exception : la v3 laisse
            //    le choix d'une interface MMIO compatible v2, et refuse les deux
            //    à la fois.
            AARCH64_WRITE_SYSREG("icc_sre_el1",
                                 AARCH64_READ_SYSREG("icc_sre_el1") | 1ull);

            // 2. Réveiller le redistributeur de ce cœur. Tant qu'il dort, aucune
            //    interruption ne lui parvient — et rien ne le signale.
            const HAL::VirtAddr frame = FindRedistributor();
            if (frame != 0) {
                std::uint32_t waker = HAL::IO::MmioRead32(frame + GICR_WAKER);
                waker &= ~WAKER_PROCESSOR_SLEEP;
                HAL::IO::MmioWrite32(frame + GICR_WAKER, waker);

                // Le réveil n'est pas instantané : il faut attendre que le
                // contrôleur le confirme, sinon les écritures qui suivent
                // portent dans le vide.
                for (std::size_t guard = 0; guard < 1'000'000; ++guard) {
                    if ((HAL::IO::MmioRead32(frame + GICR_WAKER) &
                         WAKER_CHILDREN_ASLEEP) == 0) {
                        break;
                    }
                }

                // SGI et PPI dans le groupe 1 non sécurisé : c'est le seul que le
                // noyau active. Les y oublier revient à ne jamais les recevoir.
                HAL::IO::MmioWrite32(frame + GICR_IGROUPR0, 0xFFFF'FFFF);
            }

            // 3. L'interface elle-même. PMR à fond : aucune priorité filtrée.
            AARCH64_WRITE_SYSREG("icc_pmr_el1", 0xFF);
            AARCH64_WRITE_SYSREG("icc_bpr1_el1", 0);
            AARCH64_WRITE_SYSREG("icc_igrpen1_el1", 1);

            HAL::IO::Barrier();
        }

        void Init() {
            // L'ordre compte : le routage par affinité doit être armé **avant**
            // que le groupe ne soit activé, sinon `GICD_IROUTER` reste lettre
            // morte et les SPI partent au hasard.
            HAL::IO::MmioWrite32(GICD_CTLR, CTLR_ARE_NS);
            HAL::IO::Barrier();

            for (std::uint32_t intid = 32; intid < g_interrupt_count; intid += 32) {
                HAL::IO::MmioWrite32(GICD_ICENABLER + (intid / 32) * 4, 0xFFFF'FFFF);
                HAL::IO::MmioWrite32(GICD_ICPENDR + (intid / 32) * 4, 0xFFFF'FFFF);
                // Toutes les SPI dans le groupe 1 non sécurisé.
                HAL::IO::MmioWrite32(GICD_IGROUPR + (intid / 32) * 4, 0xFFFF'FFFF);
            }

            for (std::uint32_t intid = 32; intid < g_interrupt_count; intid += 4) {
                HAL::IO::MmioWrite32(GICD_IPRIORITYR + intid, 0xA0A0'A0A0);
            }

            // Routage : toutes les SPI vers l'affinité 0, c'est-à-dire le cœur
            // d'amorçage. Un champ de 64 bits par ligne, là où la v2 se
            // contentait d'un masque de huit bits — c'est ce qui lui permettait
            // de ne pas dépasser huit cœurs.
            for (std::uint32_t intid = 32; intid < g_interrupt_count; ++intid) {
                HAL::IO::MmioWrite64(GICD_IROUTER + intid * 8, 0);
            }

            HAL::IO::MmioWrite32(GICD_CTLR, CTLR_ARE_NS | CTLR_ENABLE_GRP1);
            HAL::IO::Barrier();
        }

        void Enable(std::uint32_t intid) {
            if (intid < 32) {
                // SGI et PPI vivent dans le redistributeur du cœur appelant, et
                // n'y concernent que lui : c'est la contrepartie exacte des
                // banques de la v2.
                const HAL::VirtAddr frame = FindRedistributor();
                if (frame != 0) {
                    HAL::IO::MmioWrite32(frame + GICR_ISENABLER0, 1u << intid);
                    HAL::IO::Barrier();
                }
                return;
            }

            HAL::IO::MmioWrite32(GICD_ISENABLER + (intid / 32) * 4,
                                 1u << (intid % 32));
            HAL::IO::Barrier();
        }

        void Disable(std::uint32_t intid) {
            if (intid < 32) {
                const HAL::VirtAddr frame = FindRedistributor();
                if (frame != 0) {
                    HAL::IO::MmioWrite32(frame + GICR_ICENABLER0, 1u << intid);
                    HAL::IO::Barrier();
                }
                return;
            }

            HAL::IO::MmioWrite32(GICD_ICENABLER + (intid / 32) * 4,
                                 1u << (intid % 32));
            HAL::IO::Barrier();
        }

        std::uint32_t Acknowledge() {
            // Un `mrs`, là où la v2 traversait le bus pour lire GICC_IAR.
            return static_cast<std::uint32_t>(
                AARCH64_READ_SYSREG("icc_iar1_el1") & 0xFF'FFFF);
        }

        void EndOfInterrupt(std::uint32_t intid) {
            AARCH64_WRITE_SYSREG("icc_eoir1_el1", intid);
        }

        void SetPriority(std::uint32_t intid, std::uint8_t priority) {
            if (intid < 32) {
                const HAL::VirtAddr frame = FindRedistributor();
                if (frame != 0) {
                    HAL::IO::MmioWrite8(frame + GICR_IPRIORITYR + intid, priority);
                }
                return;
            }

            HAL::IO::MmioWrite8(GICD_IPRIORITYR + intid, priority);
        }

        void SendSoftwareInterrupt(std::uint32_t target_index, std::uint32_t sgi_id) {
            // Le destinataire se désigne par son affinité, et non plus par un
            // rang dans un masque : Aff1..Aff3 nuls sur la machine `virt`, et le
            // rang du cœur dans les seize bits de liste.
            const std::uint64_t commande =
                (static_cast<std::uint64_t>(sgi_id & 0xF) << 24) |
                (1ull << (target_index & 0xF));

            // La barrière précède l'envoi : ce que l'émetteur a écrit en mémoire
            // doit être visible du destinataire avant qu'il ne soit interrompu.
            HAL::IO::Barrier();
            AARCH64_WRITE_SYSREG("icc_sgi1r_el1", commande);
        }

    } /* namespace v3 */

} /* namespace */

bool Init(void) {
    // Le distributeur se décrit lui-même : inutile de demander au Device Tree ce
    // que le matériel sait dire, et inutile de figer la version à la compilation.
    //
    // L'adresse de la v2 d'abord : elle est lisible sur les deux versions, là où
    // celle de la v3 tombe hors de la région d'un v2 (voir GICD_PIDR2_V2).
    auto revision_at = [](HAL::VirtAddr address) {
        return (HAL::IO::MmioRead32(address) >> PIDR2_ARCH_SHIFT) & PIDR2_ARCH_MASK;
    };

    if (revision_at(GICD_PIDR2_V2) == 2) {
        g_version = Version::V2;
    } else {
        // Un GICv4 se comporte comme un v3 tant qu'on n'utilise pas les
        // interruptions virtuelles directes, dont le noyau n'a pas l'usage.
        const std::uint32_t revision = revision_at(GICD_PIDR2_V3);
        if (revision != 3 && revision != 4) {
            g_version = Version::None;
            return false;
        }
        g_version = Version::V3;
    }

    // GICD_TYPER.ITLinesNumber : (valeur + 1) * 32 lignes implémentées.
    const std::uint32_t lines = (HAL::IO::MmioRead32(GICD_TYPER) & 0x1F) + 1;
    g_interrupt_count = lines * 32;
    if (g_interrupt_count > MAX_INTERRUPTS) {
        g_interrupt_count = MAX_INTERRUPTS;
    }

    if (g_version == Version::V3) {
        v3::Init();
    } else {
        v2::Init();
    }

    InitLocal();
    return true;
}

Version DetectedVersion(void) {
    return g_version;
}

const char* VersionName(void) {
    switch (g_version) {
    case Version::V2: return "GICv2 (interface CPU projetée)";
    case Version::V3: return "GICv3 (registres système)";
    default:          return "aucun";
    }
}

void InitLocal(void) {
    if (g_version == Version::V3) {
        v3::InitLocal();
    } else {
        v2::InitLocal();
    }
}

void Enable(std::uint32_t interrupt_id) {
    if (interrupt_id >= g_interrupt_count) {
        return;
    }
    (g_version == Version::V3) ? v3::Enable(interrupt_id) : v2::Enable(interrupt_id);
}

void Disable(std::uint32_t interrupt_id) {
    if (interrupt_id >= g_interrupt_count) {
        return;
    }
    (g_version == Version::V3) ? v3::Disable(interrupt_id) : v2::Disable(interrupt_id);
}

std::uint32_t Acknowledge(void) {
    return (g_version == Version::V3) ? v3::Acknowledge() : v2::Acknowledge();
}

void EndOfInterrupt(std::uint32_t interrupt_id) {
    (g_version == Version::V3) ? v3::EndOfInterrupt(interrupt_id)
                               : v2::EndOfInterrupt(interrupt_id);
}

void SetPriority(std::uint32_t interrupt_id, std::uint8_t priority) {
    if (interrupt_id >= g_interrupt_count) {
        return;
    }
    (g_version == Version::V3) ? v3::SetPriority(interrupt_id, priority)
                               : v2::SetPriority(interrupt_id, priority);
}

void SendSoftwareInterrupt(std::uint32_t target_index, std::uint32_t sgi_id) {
    if (sgi_id > 15 || target_index > 15) {
        return;
    }
    (g_version == Version::V3) ? v3::SendSoftwareInterrupt(target_index, sgi_id)
                               : v2::SendSoftwareInterrupt(target_index, sgi_id);
}

} /* namespace aarch64::GIC */