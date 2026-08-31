#pragma once

/**
 * @brief Description normalisee de l'etat de la machine au demarrage.
 *
 * Chaque architecture remplit cette structure a partir de la source qui lui est
 * propre (Multiboot2 sur x86_64, Device Tree sur AArch64) afin que le coeur du
 * noyau n'ait jamais a connaitre le protocole de boot utilise.
 */

#include "types.hpp"

namespace HAL {

    /// Nature d'une plage de la carte memoire.
    enum class MemoryType : std::uint8_t {
        Usable,           ///< Librement utilisable par le noyau.
        Reserved,         ///< Reservee par le firmware / MMIO.
        AcpiReclaimable,  ///< Tables ACPI, recuperable apres parsing.
        AcpiNvs,          ///< Zone ACPI non volatile, a ne jamais toucher.
        Defective,        ///< Memoire declaree defectueuse.
        KernelImage,      ///< Occupee par l'image du noyau elle-meme.
    };

    /// Une plage contigue de la carte memoire physique.
    struct MemoryRegion {
        PhysAddr   base;
        std::uint64_t length;
        MemoryType type;

        constexpr PhysAddr End() const { return base + length; }
    };

    /// Description d'un framebuffer lineaire, quand le firmware en fournit un.
    struct Framebuffer {
        PhysAddr      address;
        std::uint32_t width;
        std::uint32_t height;
        std::uint32_t pitch;   ///< Nombre d'octets entre deux lignes.
        std::uint8_t  bpp;     ///< Bits par pixel.
        bool          valid;
    };

    /// Nombre maximal de plages memoire retenues (les suivantes sont ignorees).
    constexpr std::size_t MAX_MEMORY_REGIONS = 32;

    /**
     * @brief Un processeur declare par le firmware.
     *
     * `hardware_id` est l'identifiant que le materiel lui donne : APIC ID sur
     * x86_64, champs d'affinite de MPIDR_EL1 sur AArch64, numero de hart sur
     * RISC-V. Ces valeurs ne sont ni continues ni ordonnees ; elles ne servent
     * qu'a s'adresser au coeur, jamais a indexer un tableau. C'est le role de
     * CpuId, construit par kernel::CpuTopology par-dessus cette liste.
     */
    struct ProcessorInfo {
        std::uint64_t hardware_id;
        /// `false` pour un emplacement declare mais inutilisable (`status =
        /// "disabled"`, bit Enabled de l'ACPI a zero) : il est conserve pour que
        /// la numerotation logique reste stable, mais ne sera jamais demarre.
        bool          usable;
    };

    /// Nombre maximal de processeurs retenus (les suivants sont ignores).
    constexpr std::size_t MAX_PROCESSORS = 64;

    struct BootInfo {
        /// Ligne de commande passee par le bootloader (jamais nullptr).
        const char* command_line;
        /// Nom du bootloader (jamais nullptr).
        const char* bootloader_name;

        MemoryRegion regions[MAX_MEMORY_REGIONS];
        std::size_t  region_count;

        /// Somme des longueurs des plages `Usable`.
        std::uint64_t usable_memory;
        /// Adresse physique la plus haute rapportee par la carte memoire.
        PhysAddr      highest_address;

        /// Bornes de l'image du noyau, fournies par le script d'edition de liens.
        PhysAddr kernel_start;
        PhysAddr kernel_end;

        Framebuffer framebuffer;

        /**
         * @brief Processeurs declares par le firmware, dans l'ordre ou il les
         *        enumere. Le coeur d'amorcage n'est pas necessairement le
         *        premier : c'est CpuTopology qui l'identifie, en comparant les
         *        identifiants materiels a celui du coeur courant.
         */
        ProcessorInfo processors[MAX_PROCESSORS];
        std::size_t   processor_count;

        /// Pointeur brut vers la structure d'origine (MBI2 ou blob DTB), ou 0.
        PhysAddr platform_blob;
        /// `true` si le protocole de boot attendu a bien ete reconnu.
        bool     boot_protocol_valid;
    };

    /// @returns Les informations de demarrage, valides des le retour de HAL::EarlyInit.
    const BootInfo& GetBootInfo();

    /// @returns Le nom lisible d'un type de plage memoire.
    const char* MemoryTypeName(MemoryType type);

    namespace detail {

        /**
         * @brief Acces en ecriture a BootInfo, reserve au code d'architecture qui
         *        traduit le protocole de boot pendant HAL::EarlyInit.
         */
        BootInfo& MutableBootInfo();

        /**
         * @brief Ajouter une plage a la carte memoire en tenant les compteurs a jour.
         * @returns `false` si MAX_MEMORY_REGIONS est atteint ou la plage vide.
         */
        bool AddMemoryRegion(PhysAddr base, std::uint64_t length, MemoryType type);

        /**
         * @brief Ajouter un processeur a la liste, en ignorant les doublons.
         * @returns `false` si MAX_PROCESSORS est atteint ou l'identifiant deja connu.
         */
        bool AddProcessor(std::uint64_t hardware_id, bool usable);

        /**
         * @brief Remettre BootInfo a son etat neutre et y inscrire les bornes du noyau.
         */
        void ResetBootInfo();

    } /* namespace detail */

} /* namespace HAL */
