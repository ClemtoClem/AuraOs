#pragma once

/**
 * @brief Lecture des tables ACPI, reduite à ce dont l'amorçage a besoin.
 *
 * Contrairement a AArch64 et RISC-V, le x86_64 ne reçoit pas de Device Tree :
 * la seule description du matériel est celle que le firmware dépose en mémoire
 * sous forme de tables ACPI, atteintes par un pointeur racine (RSDP) que le
 * chargeur Multiboot2 recopie dans sa propre structure.
 *
 * Ce module n'implémente pas l'ACPI — il n'y a ici ni interpreteur AML, ni
 * gestion d'énergie. Il ne lit que ce dont le noyau ne peut pas se passer :
 *
 * | Table | Ce qu'on y prend |
 * | --- | --- |
 * | MADT (« APIC ») | les cœurs, l'adresse du Local APIC, les IO-APIC et les redirections de lignes héritées |
 * | SRAT / SLIT | la topologie NUMA |
 * | HPET | l'adresse du compteur haute résolution |
 */
#include <cstddef>
#include <cstdint>

namespace x86_64::Acpi {

    /**
     * @brief Analyser les tables a partir d'un RSDP et publier les processeurs.
     *
     * Chaque cœur trouve dans la MADT est ajoute a HAL::BootInfo par
     * HAL::détail::AddProcessor, et l'adresse du Local APIC est retenue.
     *
     * @param rsdp Adresse de la copie du RSDP fournie par le chargeur.
     * @returns `false` si le RSDP est invalide ou la MADT introuvable ; dans ce
     *          cas aucun processeur n'a ete publie et il revient a l'appelant de
     *          se rabattre sur le cœur d'amorçage.
     *
     * @pre Les tables doivent être lisibles a leur adresse physique : l'appel a
     *      lieu pendant EarlyInit, ou l'identite des mille premiers Mio tient
     *      encore.
     */
    bool Parse(std::uintptr_t rsdp);
    /**
     * @brief Adresse physique des registres du Local APIC.
     *
     * Vaut la valeur par défaut de l'architecture (0xFEE0'0000) tant que Parse
     * n'a pas trouve mieux, une MADT pouvant la déplacer.
     */
    std::uint64_t LocalApicAddress(void);
    // ========================================================================
    // IO-APIC
    // ========================================================================
/// Nombre maximal d'IO-APIC retenus. Une machine de bureau n'en a qu'un ;
/// les serveurs à plusieurs sockets en alignent un par nœud.
    inline constexpr std::size_t MAX_IO_APICS = 8;
    /**
     * @brief Un routeur d'interruptions de périphériques déclaré par la MADT.
     *
     * Chaque IO-APIC couvre une tranche continue de l'espace des *Global System
     * Interrupts
* : la ligne physique `n` du contrôleur porte le numéro global
     * `gsi_base + n`. C'est cette numérotation, et non celle des IRQ héritées du
     * PC/AT, qui identifie une source sans ambiguïté sur une machine moderne.
     */
    struct IoApicDescription {
        std::uint64_t address  = 0;
  ///< Adresse physique des deux registres d'accès
        std::uint32_t gsi_base = 0;
  ///< Premier numéro global couvert
        std::uint8_t  id       = 0;
  ///< Identifiant matériel, pour le diagnostic
    };
    /// Nombre d'IO-APIC déclarés par le firmware.
    [[nodiscard]] std::size_t IoApicCount(void);
    /// Description du n-ième IO-APIC. Indice hors bornes : description nulle.
    [[nodiscard]] IoApicDescription IoApicAt(std::size_t index);
    /**
     * @brief Comment une ligne héritée du PC/AT est réellement câblée.
     *
     * Le firmware peut déplacer une IRQ ISA vers un autre numéro global et en
     * changer l'électricité. Le cas le plus courant n'est pas une exception : sur
     * la quasi-totalité des machines, l'IRQ 0 de l'horloge arrive sur la ligne
     * globale **2** de l'IO-APIC. Router la ligne 0 y serait sans effet, et la
     * minuterie ne battrait jamais.
     */
    struct IrqRouting {
        std::uint32_t gsi        = 0;
      ///< Numéro global effectif
        bool
          level      = false;
  ///< Déclenchement par niveau plutôt que par front
        bool
          active_low = false;
  ///< Actif à l'état bas plutôt que haut
    };
    /**
     * @brief Traduire une IRQ héritée (0..15) en numéro global et électricité.
     *
     * En l'absence de redirection déclarée, la règle de l'ACPI s'applique :
     * identité du numéro, front montant, actif à l'état haut — soit le câblage
     * historique de l'ISA.
     */
    [[nodiscard]] IrqRouting TranslateIrq(std::uint32_t irq);
    // ========================================================================
    // HPET
    // ========================================================================
    /**
     * @brief Adresse physique du bloc de registres du HPET, ou 0.
     *
     * Zéro signifie que le firmware ne déclare pas de HPET : la machine n'en a
     * pas, et l'appelant doit se contenter d'une source de temps moins fine.
     */
    [[nodiscard]] std::uint64_t HpetAddress(void);
    // ========================================================================
    // DMAR — unités de remappage Intel VT-d
    // ========================================================================
/// Unités de remappage retenues. Une machine de bureau n'en a qu'une ; un
/// serveur à plusieurs sockets en aligne une par nœud.
    inline constexpr std::size_t MAX_REMAPPING_UNITS = 4;
    /// Portées de périphériques retenues par unité.
    inline constexpr std::size_t MAX_DEVICE_SCOPES = 16;
    /// Ce qu'une portée désigne. Les valeurs sont celles de la spécification.
    enum class ScopeKind : std::uint8_t {
        Unused    = 0,
        Endpoint  = 1,
  ///< Une fonction PCI terminale
        Bridge    = 2,
  ///< Un pont, et tout ce qui se trouve derrière lui
        IoApic    = 3,
        Hpet      = 4,
        Namespace = 5,
    };

    /**
     * @brief Un périphérique placé sous une unité de remappage.
     *
     * Le firmware le désigne par un bus de départ suivi d'un chemin de couples
     * (périphérique, fonction), un par pont traversé. Le cas courant — et le
     * seul que les machines émulées produisent — est un chemin de longueur un,
     * qui se réduit alors à un BDF.
     */
    struct DeviceScope {
        ScopeKind
    kind     = ScopeKind::Unused;
        std::uint8_t bus      = 0;
        std::uint8_t device   = 0;
        std::uint8_t function = 0;

        /// Nombre de ponts traversés. Au-delà de un, `device` et `function` ne
/// désignent que le **premier** pont du chemin, et non la fonction
/// finale : la résoudre exigerait de lire la topologie du bus.
        std::uint8_t depth = 0;
        /// Identifiant pour les portées qui en portent un (IO-APIC, HPET).
        std::uint8_t enumeration_id = 0;
    };

    /**
     * @brief Une unité de remappage déclarée par le firmware (structure DRHD).
     */
    struct RemappingUnit {
        std::uint64_t address = 0;
   ///< Adresse physique des registres
        std::uint16_t segment = 0;
   ///< Domaine PCI couvert
        /**
         * @brief L'unité couvre-t-elle tout le segment ?
         * 
         * Quand ce drapeau est posé, la liste de portées ne sert qu'à *exclure
*         * ce qui appartient à une autre unité. Quand il ne l'est pas, elle est         * exhaustive : un périphérique absent de la liste n'est couvert par         * aucune unité, et son accès direct à la mémoire reste non filtré.         */        bool include_all = false;
        DeviceScope scopes[MAX_DEVICE_SCOPES]{};
        std::size_t scope_count = 0;
    };

    /// Nombre d'unités de remappage déclarées. Zéro : pas de VT-d.
    [[nodiscard]] std::size_t RemappingUnitCount(void);
    /// Description de la n-ième unité. Indice hors bornes : description nulle.
    [[nodiscard]] const RemappingUnit* RemappingUnitAt(std::size_t index);
    /// `true` si la DMAR annonce la capacité de remapper les interruptions.
    [[nodiscard]] bool RemappingSupportsInterrupts(void);
    // ========================================================================
    // IVRS — unités de remappage AMD-Vi
    // ========================================================================
    /**
     * @brief Une unité AMD-Vi déclarée par le firmware (structure IVHD).
     *
     * AMD n'emploie pas de portées de périphériques mais des **plages** de BDF,
     * et l'unité elle-même est une fonction PCI, ce qui n'a pas d'équivalent
     * chez Intel.
     */
    struct AmdRemappingUnit {
        std::uint64_t address = 0;
   ///< Adresse physique des registres
        std::uint16_t segment = 0;
        std::uint16_t device_id = 0;
 ///< BDF de l'unité elle-même
        std::uint8_t  capability_offset = 0;
        std::uint8_t  physical_bits = 0;
  ///< Largeur annoncée par IVinfo
    };
    /// Nombre d'unités AMD-Vi déclarées. Zéro : pas d'AMD-Vi.
    [[nodiscard]] std::size_t AmdUnitCount(void);
    /// Description de la n-ième unité AMD-Vi.
    [[nodiscard]] const AmdRemappingUnit* AmdUnitAt(std::size_t index);

    // ========================================================================
    // FADT — arret et redemarrage
    // ========================================================================
    /// Eteint la machine via le bloc PM1. @returns `false` sans FADT exploitable.
    [[nodiscard]] bool PowerOff(void);
    /// Redemarre via le registre de reset de la FADT, ou 0xCF9 en secours.
    [[nodiscard]] bool Reset(void);
} /* namespace x86_64::Acpi */
