#pragma once

/**
 * @file ioapic.hpp
 * @brief Routeur des interruptions de périphériques (IO-APIC).
 *
 * ## Ce qu'il remplace
 *
 * Le couple de PIC 8259A avait deux limites qu'aucun réglage ne lève :
 *
 * 1. **Seize lignes**, chaînage compris — une machine moderne en compte des
 *    dizaines, et le partage de ligne PCI n'est qu'un pis-aller.
 * 2. **Un seul destinataire.** Le PIC envoie tout au processeur d'amorçage.
 *    Sur une machine à quatre cœurs, trois d'entre eux ne reçoivent jamais la
 *    moindre interruption de périphérique.
 *
 * L'IO-APIC lève les deux : chaque ligne porte sa propre entrée de redirection,
 * qui dit vers quel vecteur et vers quel cœur elle part.
 *
 * ## Numérotation : GSI, et non IRQ
 *
 * Une ligne s'identifie par son *Global System Interrupt* — un numéro unique
 * pour toute la machine, et non par l'IRQ héritée du PC/AT. Les deux coïncident
 * souvent mais pas toujours : c'est la MADT qui donne la correspondance, et
 * `Acpi::TranslateIrq` qui l'applique. Router la ligne 0 en croyant y trouver
 * l'horloge est l'erreur classique — elle arrive presque toujours sur la ligne 2.
 *
 * ## Accès indirect
 *
 * Deux registres seulement sont projetés : un sélecteur et une fenêtre. On écrit
 * le numéro du registre voulu dans le premier, puis on lit ou écrit le second.
 * Les deux accès forment donc un tout indivisible — deux cœurs qui s'y
 * prendraient en même temps liraient chacun le registre de l'autre.
 */

#include <cstdint>

namespace x86_64::IoApic {

    /**
     * @brief Projeter et mettre au repos tous les IO-APIC déclarés.
     *
     * Toutes les entrées de redirection sont masquées : c'est à chaque pilote de
     * demander la sienne. Exige que le gestionnaire de mémoire virtuelle soit en
     * service, les IO-APIC vivant très au-delà de la fenêtre de périphériques
     * que l'espace du noyau projette à l'identique.
     *
     * @returns `false` si le firmware n'en déclare aucun, ou si aucune
     *          projection n'a abouti — le noyau doit alors garder le PIC.
     */
    [[nodiscard]] bool Init(void);

    /// @returns `true` si au moins un IO-APIC est projeté et utilisable.
    [[nodiscard]] bool IsAvailable(void);

    /**
     * @brief Router une ligne vers un vecteur et un cœur.
     *
     * @param gsi         Numéro global de la ligne.
     * @param vector      Vecteur d'interruption délivré au cœur destinataire.
     * @param destination Identifiant matériel (APIC ID) du cœur destinataire.
     * @param level       Déclenchement par niveau plutôt que par front.
     * @param active_low  Ligne active à l'état bas plutôt que haut.
     *
     * @returns `false` si aucun IO-APIC ne couvre ce numéro global.
     *
     * @post La ligne reste **masquée** : router n'est pas autoriser. C'est
     *       `Unmask` qui l'ouvre, une fois le gestionnaire en place.
     */
    bool Route(std::uint32_t gsi, std::uint8_t vector, std::uint32_t destination,
               bool level, bool active_low);

    /// Masquer / démasquer une ligne par son numéro global.
    void Mask(std::uint32_t gsi);
    void Unmask(std::uint32_t gsi);

    /// Nombre total de lignes couvertes, tous IO-APIC confondus. Diagnostic.
    [[nodiscard]] std::uint32_t LineCount(void);

    /// Nombre d'IO-APIC réellement projetés.
    [[nodiscard]] std::uint32_t ControllerCount(void);

} /* namespace x86_64::IoApic */
