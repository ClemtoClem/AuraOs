#pragma once

/**
 * @brief Lecture des tables ACPI, reduite à ce dont l'amorçage a besoin.
 *
 * Contrairement a AArch64 et RISC-V, le x86_64 ne recoit pas de Device Tree :
 * la seule description du materiel est celle que le firmware depose en memoire
 * sous forme de tables ACPI, atteintes par un pointeur racine (RSDP) que le
 * chargeur Multiboot2 recopie dans sa propre structure.
 *
 * Ce module n'implemente pas l'ACPI — il n'y a ici ni interpreteur AML, ni
 * gestion d'energie. Il ne lit que ce dont le noyau ne peut pas se passer :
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
     * HAL::detail::AddProcessor, et l'adresse du Local APIC est retenue.
     *
     * @param rsdp Adresse de la copie du RSDP fournie par le chargeur.
     * @returns `false` si le RSDP est invalide ou la MADT introuvable ; dans ce
     *          cas aucun processeur n'a ete publie et il revient a l'appelant de
     *          se rabattre sur le cœur d'amorçage.
     *
     * @pre Les tables doivent etre lisibles a leur adresse physique : l'appel a
     *      lieu pendant EarlyInit, ou l'identite des mille premiers Mio tient
     *      encore.
     */
    bool Parse(std::uintptr_t rsdp);

    /**
     * @brief Adresse physique des registres du Local APIC.
     *
     * Vaut la valeur par defaut de l'architecture (0xFEE0'0000) tant que Parse
     * n'a pas trouve mieux, une MADT pouvant la deplacer.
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
     * Interrupts* : la ligne physique `n` du contrôleur porte le numéro global
     * `gsi_base + n`. C'est cette numérotation, et non celle des IRQ héritées du
     * PC/AT, qui identifie une source sans ambiguïté sur une machine moderne.
     */
    struct IoApicDescription {
        std::uint64_t address  = 0;  ///< Adresse physique des deux registres d'accès
        std::uint32_t gsi_base = 0;  ///< Premier numéro global couvert
        std::uint8_t  id       = 0;  ///< Identifiant matériel, pour le diagnostic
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
        std::uint32_t gsi        = 0;      ///< Numéro global effectif
        bool          level      = false;  ///< Déclenchement par niveau plutôt que par front
        bool          active_low = false;  ///< Actif à l'état bas plutôt que haut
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

} /* namespace x86_64::Acpi */
