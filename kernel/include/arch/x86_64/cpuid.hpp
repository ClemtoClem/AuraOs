#pragma once

/**
 * @file cpuid.hpp
 * @brief Identification et capacités du processeur, par l'instruction `CPUID`.
 *
 * ## Pourquoi un module, et non trois appels épars
 *
 * `CPUID` était interrogée en trois endroits sans rapport : le nom du modèle
 * pour la bannière, l'identifiant de cœur pour la topologie, la présence du
 * SSE 4.2 pour le CRC. Chacun redéclarait sa propre structure de retour et son
 * propre bloc d'assembleur.
 *
 * Ce n'est pas seulement inélégant. Une capacité matérielle est une **propriété
 * de la machine**, pas de son consommateur : la découvrir trois fois, c'est
 * s'exposer à ce que les trois réponses divergent le jour où l'une des lectures
 * se raffine. La HAL d'Intel pour Zephyr fait le même choix — un bloc qui décrit
 * le matériel, et des pilotes qui l'interrogent.
 *
 * ## Ce que le module ne fait pas
 *
 * Il n'active rien et ne configure rien : il **répond**. Poser `CR4.OSXSAVE`
 * parce que `XSAVE` est annoncé serait une décision, et les décisions
 * appartiennent à qui saura les défaire.
 *
 * ## Freestanding
 *
 * Tout est `static` et sans état : la lecture d'un bit de capacité doit rester
 * utilisable depuis n'importe quel point du démarrage, y compris avant que la
 * moindre structure du noyau n'existe.
 */

#include <cstddef>
#include <cstdint>

namespace x86_64 {

    /// Les quatre registres que rend `CPUID`.
    struct CpuidRegisters {
        std::uint32_t eax = 0;
        std::uint32_t ebx = 0;
        std::uint32_t ecx = 0;
        std::uint32_t edx = 0;
    };

    /**
     * @brief Capacités interrogeables.
     *
     * Chaque entrée nomme une feuille, un registre et un bit. Les valeurs ne
     * sont pas les bits eux-mêmes : deux capacités de feuilles différentes
     * pourraient porter le même rang, et un simple masque les confondrait.
     */
    enum class CpuFeature : std::uint8_t {
        // --- Feuille 1, ECX ---
        Sse42,        ///< Instruction `crc32` (bit 20)
        Pclmulqdq,    ///< Multiplication sans retenue 128 bits (bit 1)
        Monitor,      ///< `MONITOR`/`MWAIT` : repos plus profond que `hlt` (bit 3)
        Aes,          ///< Chiffrement AES matériel (bit 25)
        Xsave,        ///< Sauvegarde d'état étendue (bit 26)
        Rdrand,       ///< Générateur aléatoire matériel (bit 30)
        X2Apic,       ///< APIC local en mode x2, par MSR (bit 21)
        Tsc_Deadline, ///< Minuterie de l'APIC en mode échéance absolue (bit 24)

        // --- Feuille 1, EDX ---
        Tsc,          ///< Compteur d'horodatage `RDTSC` (bit 4)
        Msr,          ///< `RDMSR`/`WRMSR` (bit 5)
        Apic,         ///< APIC local intégré (bit 9)
        Pat,          ///< Page Attribute Table (bit 16)
        Clflush,      ///< Vidage d'une ligne de cache (bit 19)

        // --- Feuille 7 sous-feuille 0, EBX ---
        Smep,         ///< Interdit au noyau d'exécuter une page utilisateur (bit 7)
        Smap,         ///< ...et d'y accéder (bit 20)
        Invpcid,      ///< Invalidation par contexte de processus (bit 10)

        // --- Feuille 0x8000'0001, EDX ---
        Nx,           ///< Bit « non exécutable » des tables de pages (bit 20)
        Gigabyte,     ///< Pages de 1 Gio (bit 26)

        // --- Feuille 0x8000'0007, EDX ---
        InvariantTsc, ///< Le TSC bat à cadence fixe, quel que soit l'état d'énergie (bit 8)

        Count
    };

    class Cpuid {
    public:
        /// Exécute `CPUID` pour une feuille et une sous-feuille données.
        [[nodiscard]] static CpuidRegisters Query(std::uint32_t leaf,
                                                  std::uint32_t subleaf = 0) {
            CpuidRegisters result{};

            // `cpuid` écrase EBX, que l'ABI réserve à l'appelant en code
            // indépendant de la position : on l'échange plutôt que de le
            // déclarer écrasé, ce que le compilateur refuserait en PIC.
            asm volatile("xchgq %%rbx, %q1\n\t"
                         "cpuid\n\t"
                         "xchgq %%rbx, %q1"
                         : "=a"(result.eax), "=&r"(result.ebx), "=c"(result.ecx),
                           "=d"(result.edx)
                         : "a"(leaf), "c"(subleaf));

            return result;
        }

        /// Plus haute feuille standard reconnue par ce processeur.
        [[nodiscard]] static std::uint32_t MaxLeaf() { return Query(0).eax; }

        /// Plus haute feuille étendue (0x8000'0000 et au-delà).
        [[nodiscard]] static std::uint32_t MaxExtendedLeaf() {
            return Query(0x8000'0000).eax;
        }

        /**
         * @brief La capacité est-elle présente sur ce processeur ?
         *
         * La feuille est interrogée à chaque appel. C'est délibéré : mettre en
         * cache exigerait une initialisation ordonnée, et `CPUID` n'est pas sur
         * un chemin chaud — elle est lue une fois par sous-système, au démarrage.
         */
        [[nodiscard]] static bool Has(CpuFeature feature) {
            const Descriptor descriptor = Describe(feature);

            // Une feuille au-delà de ce que le processeur reconnaît ne rend pas
            // zéro : elle rend le contenu de la plus haute feuille valide. Sans
            // cette borne, on lirait des bits parfaitement crédibles et faux.
            const std::uint32_t highest = (descriptor.leaf >= 0x8000'0000)
                                              ? MaxExtendedLeaf()
                                              : MaxLeaf();
            if (descriptor.leaf > highest) {
                return false;
            }

            const CpuidRegisters registers = Query(descriptor.leaf, descriptor.subleaf);

            switch (descriptor.reg) {
            case Register::Eax: return (registers.eax >> descriptor.bit) & 1u;
            case Register::Ebx: return (registers.ebx >> descriptor.bit) & 1u;
            case Register::Ecx: return (registers.ecx >> descriptor.bit) & 1u;
            case Register::Edx: return (registers.edx >> descriptor.bit) & 1u;
            }
            return false;
        }

        /// Nom court d'une capacité, pour le journal d'amorçage.
        [[nodiscard]] static const char* Name(CpuFeature feature);

        /**
         * @brief Identifiant du fondeur, sur douze caractères.
         *
         * "GenuineIntel", "AuthenticAMD", "TCGTCGTCGTCG" sous l'émulation de
         * QEMU. Écrit dans @p buffer, terminé par un zéro.
         *
         * @param buffer Au moins treize octets.
         */
        static void VendorId(char* buffer);

        /**
         * @brief Chaîne de modèle, sur quarante-huit caractères.
         *
         * @param buffer Au moins quarante-neuf octets.
         * @returns `false` si le processeur ne publie pas les feuilles étendues
         *          qui la portent ; @p buffer reçoit alors l'identifiant du
         *          fondeur, qui existe toujours.
         */
        static bool BrandString(char* buffer);

        /// Signature du modèle, telle que la feuille 1 la code.
        struct Signature {
            std::uint32_t family   = 0;  ///< Famille, extension comprise
            std::uint32_t model    = 0;  ///< Modèle, extension comprise
            std::uint32_t stepping = 0;
        };

        /**
         * @brief Décompose la signature de la feuille 1.
         *
         * Famille et modèle sont scindés en un champ de base et une extension,
         * héritage de l'époque où quatre bits suffisaient. La recomposition
         * n'est pas la même pour les deux, et se tromper décale d'une génération
         * entière.
         */
        [[nodiscard]] static Signature ModelSignature();

        /// Identifiant APIC local initial du cœur courant (feuille 1, EBX 24..31).
        [[nodiscard]] static std::uint32_t InitialApicId() {
            return (Query(1).ebx >> 24) & 0xFFu;
        }

    private:
        enum class Register : std::uint8_t { Eax, Ebx, Ecx, Edx };

        struct Descriptor {
            std::uint32_t leaf;
            std::uint32_t subleaf;
            Register      reg;
            std::uint8_t  bit;
        };

        [[nodiscard]] static constexpr Descriptor Describe(CpuFeature feature) {
            switch (feature) {
            case CpuFeature::Pclmulqdq:    return {1, 0, Register::Ecx, 1};
            case CpuFeature::Monitor:      return {1, 0, Register::Ecx, 3};
            case CpuFeature::Sse42:        return {1, 0, Register::Ecx, 20};
            case CpuFeature::X2Apic:       return {1, 0, Register::Ecx, 21};
            case CpuFeature::Tsc_Deadline: return {1, 0, Register::Ecx, 24};
            case CpuFeature::Aes:          return {1, 0, Register::Ecx, 25};
            case CpuFeature::Xsave:        return {1, 0, Register::Ecx, 26};
            case CpuFeature::Rdrand:       return {1, 0, Register::Ecx, 30};

            case CpuFeature::Tsc:          return {1, 0, Register::Edx, 4};
            case CpuFeature::Msr:          return {1, 0, Register::Edx, 5};
            case CpuFeature::Apic:         return {1, 0, Register::Edx, 9};
            case CpuFeature::Pat:          return {1, 0, Register::Edx, 16};
            case CpuFeature::Clflush:      return {1, 0, Register::Edx, 19};

            case CpuFeature::Smep:         return {7, 0, Register::Ebx, 7};
            case CpuFeature::Invpcid:      return {7, 0, Register::Ebx, 10};
            case CpuFeature::Smap:         return {7, 0, Register::Ebx, 20};

            case CpuFeature::Nx:           return {0x8000'0001, 0, Register::Edx, 20};
            case CpuFeature::Gigabyte:     return {0x8000'0001, 0, Register::Edx, 26};

            case CpuFeature::InvariantTsc: return {0x8000'0007, 0, Register::Edx, 8};

            case CpuFeature::Count:        break;
            }

            // Une feuille impossible : `Has` la bornera et rendra `false`.
            return {0xFFFF'FFFF, 0, Register::Eax, 0};
        }
    };

} /* namespace x86_64 */
