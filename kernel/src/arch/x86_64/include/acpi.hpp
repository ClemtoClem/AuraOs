#pragma once

/**
 * @brief Lecture des tables ACPI, reduite a ce dont l'amorcage a besoin.
 *
 * Contrairement a AArch64 et RISC-V, le x86_64 ne recoit pas de Device Tree :
 * la seule description du materiel est celle que le firmware depose en memoire
 * sous forme de tables ACPI, atteintes par un pointeur racine (RSDP) que le
 * chargeur Multiboot2 recopie dans sa propre structure.
 *
 * Ce module n'implemente pas l'ACPI — il n'y a ici ni interpreteur AML, ni
 * gestion d'energie. Il ne lit que la MADT (« Multiple APIC Description
 * Table »), qui enumere les coeurs et donne l'adresse du Local APIC : les deux
 * seules choses sans lesquelles le SMP est impossible sur cette architecture.
 */

#include <cstdint>

namespace x86_64::Acpi {

    /**
     * @brief Analyser les tables a partir d'un RSDP et publier les processeurs.
     *
     * Chaque coeur trouve dans la MADT est ajoute a HAL::BootInfo par
     * HAL::detail::AddProcessor, et l'adresse du Local APIC est retenue.
     *
     * @param rsdp Adresse de la copie du RSDP fournie par le chargeur.
     * @returns `false` si le RSDP est invalide ou la MADT introuvable ; dans ce
     *          cas aucun processeur n'a ete publie et il revient a l'appelant de
     *          se rabattre sur le coeur d'amorcage.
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

} /* namespace x86_64::Acpi */
