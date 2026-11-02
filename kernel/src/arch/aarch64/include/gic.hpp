#pragma once

/**
 * @file gic.hpp
 * @brief Pilote du Generic Interrupt Controller, versions 2 et 3.
 *
 * ## Le contrôleur en deux blocs
 *
 * Le GIC se compose du *distributeur* (GICD), global, qui décide quelles
 * sources sont actives et vers quel cœur elles partent, et d'une *interface
 * CPU*, locale à chaque cœur, par laquelle on acquitte les interruptions.
 *
 * Les INTID sont répartis en trois familles :
 *   - 0..15   SGI  — interruptions logicielles entre cœurs
 *   - 16..31  PPI  — périphériques privés au cœur (dont le Generic Timer)
 *   - 32..    SPI  — périphériques partagés
 *
 * ## Ce qui change entre la v2 et la v3
 *
 * | | GICv2 | GICv3 |
 * | --- | --- | --- |
 * | Interface CPU | bloc MMIO commun (GICC), *bancarisé* par cœur | **registres système** `ICC_*_EL1` |
 * | SGI et PPI | banques du distributeur | un *redistributeur* MMIO par cœur (GICR) |
 * | Destinataire d'une SPI | masque de huit bits (`GICD_ITARGETSR`) | valeur d'affinité sur 64 bits (`GICD_IROUTER`) |
 * | Nombre de cœurs | huit au plus | non borné en pratique |
 * | Envoi d'une SGI | écriture MMIO (`GICD_SGIR`) | écriture système (`ICC_SGI1R_EL1`) |
 *
 * Le passage aux registres système n'est pas cosmétique : une écriture MMIO
 * traverse le bus et coûte des dizaines de cycles, là où un `msr` en coûte
 * quelques-uns. Sur le chemin d'acquittement, emprunté à chaque interruption,
 * la différence se voit.
 *
 * ## Le choix se fait à l'exécution
 *
 * Le noyau ne sait pas à la compilation quelle version la machine porte, et
 * n'a aucune raison de l'imposer. Le distributeur se décrit lui-même : les bits
 * 7..4 de `GICD_PIDR2` donnent la révision de l'architecture. C'est cette
 * lecture, et rien d'autre, qui décide du backend.
 */

#include <cstdint>

#include "hal/types.hpp"

namespace aarch64::GIC {

    /// Adresses de la machine `virt` de QEMU.
    constexpr HAL::VirtAddr DISTRIBUTOR_BASE   = 0x0800'0000;
    /// Interface CPU de la v2. Sans objet en v3, qui passe par les registres système.
    constexpr HAL::VirtAddr CPU_INTERFACE_BASE = 0x0801'0000;
    /// Premier redistributeur de la v3 ; les suivants se succèdent par pas fixe.
    constexpr HAL::VirtAddr REDISTRIBUTOR_BASE = 0x080A'0000;

    /// INTID du timer virtuel EL1, câblé en PPI sur toutes les plateformes ARM.
    constexpr std::uint32_t INTID_VIRTUAL_TIMER = 27;
    /// Première SPI (périphériques partagés).
    constexpr std::uint32_t INTID_FIRST_SPI = 32;
    /// Valeur renvoyée par l'acquittement quand il n'y a rien à traiter.
    constexpr std::uint32_t INTID_SPURIOUS = 1023;

    constexpr std::uint32_t MAX_INTERRUPTS = 1020;

    /// Version du contrôleur, telle que `GICD_PIDR2` la déclare.
    enum class Version : std::uint8_t {
        None = 0,  ///< Aucun contrôleur reconnu
        V2   = 2,
        V3   = 3,
    };

    /**
     * @brief Reconnaître le contrôleur, le programmer, et mettre en service
     *        l'interface du cœur courant.
     *
     * @returns `false` si le distributeur n'annonce ni la v2 ni la v3.
     */
    bool Init(void);

    /// Version reconnue. `None` tant que `Init` n'a pas eu lieu.
    [[nodiscard]] Version DetectedVersion(void);

    /// Nom lisible de la version, pour les journaux et les tests.
    [[nodiscard]] const char* VersionName(void);

    /**
     * @brief Met en service l'interface du cœur courant.
     *
     * À appeler par chaque cœur. En v2 elle programme les registres bancarisés
     * du bloc GICC ; en v3 elle réveille le redistributeur du cœur et arme ses
     * registres système.
     */
    void InitLocal(void);

    /// Leve une interruption logicielle chez un autre coeur.
    void SendSoftwareInterrupt(std::uint32_t target_index, std::uint32_t sgi_id);

    /**
     * @brief Autoriser / interdire une source d'interruption.
     *
     * @note En v3, une SGI ou une PPI (INTID < 32) est autorisée dans le
     *       redistributeur du **cœur appelant**, et pour lui seul. C'est la
     *       contrepartie exacte des banques de la v2.
     */
    void Enable(std::uint32_t interrupt_id);
    void Disable(std::uint32_t interrupt_id);

    /**
     * @brief Acquitter l'interruption en attente.
     * @returns L'INTID à traiter, ou INTID_SPURIOUS s'il n'y a rien.
     */
    std::uint32_t Acknowledge(void);

    /**
     * @brief Signaler la fin du traitement de `interrupt_id`.
     */
    void EndOfInterrupt(std::uint32_t interrupt_id);

    /**
     * @brief Fixer la priorité d'une source (0 = la plus urgente).
     */
    void SetPriority(std::uint32_t interrupt_id, std::uint8_t priority);

} // namespace aarch64::GIC
