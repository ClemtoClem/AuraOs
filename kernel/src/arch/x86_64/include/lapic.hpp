#pragma once

/**
 * @file lapic.hpp
 * @brief Contrôleur d'interruptions local (Local APIC) du x86_64.
 *
 * ## Ce qu'il est
 *
 * Un contrôleur par cœur, intégré au processeur. Il reçoit tout ce qui arrive au
 * cœur — interruptions inter-processeurs, minuterie intégrée, lignes routées par
 * l'IO-APIC — et c'est lui, et lui seul, qu'on acquitte.
 *
 * ## Bancarisé, et c'est essentiel
 *
 * Ses registres vivent à une adresse unique (0xFEE0'0000 par défaut, que la MADT
 * peut déplacer) mais **chaque cœur y voit les siens**. Une seule projection
 * suffit donc pour toute la machine, alors que l'activation, elle, doit être
 * refaite par chaque cœur : c'est tout l'objet de la séparation entre `Map` —
 * une fois — et `EnableLocal` — par cœur.
 *
 * ## Pourquoi un module à part
 *
 * Trois sous-systèmes s'en servent, et aucun n'est propriétaire des deux autres :
 * le réveil multi-cœur (INIT-SIPI-SIPI, IPI), la minuterie par cœur (timer
 * intégré) et le routage des interruptions de périphériques (acquittement des
 * lignes venues de l'IO-APIC). Les faire passer par une projection unique évite
 * qu'un ordre de démarrage malheureux n'en laisse un sans registres.
 */

#include <cstdint>

namespace x86_64::LocalApic {

    // ========================================================================
    // Registres, en décalage depuis la base
    // ========================================================================

    constexpr std::uint64_t REG_ID            = 0x020; ///< Identifiant du cœur (bits 24..31)
    constexpr std::uint64_t REG_VERSION       = 0x030;
    constexpr std::uint64_t REG_EOI           = 0x0B0; ///< Fin d'interruption (écrire 0)
    constexpr std::uint64_t REG_SPURIOUS      = 0x0F0; ///< Vecteur fantôme + bit d'activation
    constexpr std::uint64_t REG_ICR_LOW       = 0x300; ///< Commande inter-processeurs, moitié basse
    constexpr std::uint64_t REG_ICR_HIGH      = 0x310; ///< ...et destinataire
    constexpr std::uint64_t REG_LVT_TIMER     = 0x320; ///< Table des vecteurs locaux : minuterie
    constexpr std::uint64_t REG_TIMER_INITIAL = 0x380; ///< Valeur de rechargement
    constexpr std::uint64_t REG_TIMER_CURRENT = 0x390; ///< Décompte courant (lecture seule)
    constexpr std::uint64_t REG_TIMER_DIVIDE  = 0x3E0; ///< Diviseur de la fréquence d'entrée

    /// Bit 8 du registre fantôme : met l'APIC du cœur courant en service.
    constexpr std::uint32_t SPURIOUS_ENABLE = 1u << 8;

    /**
     * @brief Vecteur fantôme.
     *
     * Le plus haut disponible, par convention : l'APIC le délivre quand une
     * interruption est retirée avant d'avoir été acquittée. Il ne demande aucun
     * acquittement, et n'a donc pas de gestionnaire.
     */
    constexpr std::uint32_t SPURIOUS_VECTOR = 0xFF;

    /**
     * @brief Projeter les registres, une fois pour toute la machine.
     *
     * Idempotente : les appels suivants se contentent de renvoyer `true`. Elle
     * exige que le gestionnaire de mémoire virtuelle soit en service, la base de
     * l'APIC tombant très au-delà de la fenêtre de périphériques que l'espace du
     * noyau projette à l'identique.
     *
     * @returns `false` si la projection a échoué ou si la MADT n'a donné aucune
     *          adresse exploitable.
     */
    [[nodiscard]] bool Map(void);

    /// Base virtuelle des registres, ou 0 si `Map` n'a pas encore réussi.
    [[nodiscard]] std::uint64_t Base(void);

    /// @returns `true` si les registres sont atteignables.
    [[nodiscard]] inline bool IsMapped(void) { return Base() != 0; }

    /**
     * @brief Mettre en service l'APIC du **cœur courant**.
     *
     * À appeler par chaque cœur : le bit d'activation est bancarisé, et celui
     * d'un cœur fraîchement réveillé est à zéro. Sans lui, le cœur ne reçoit
     * aucune interruption de son APIC — ni IPI, ni minuterie locale.
     *
     * @returns `false` si les registres ne sont pas projetés.
     */
    bool EnableLocal(void);

    [[nodiscard]] std::uint32_t Read(std::uint64_t offset);
    void                        Write(std::uint64_t offset, std::uint32_t value);

    /**
     * @brief Acquitter l'interruption en cours auprès de l'APIC du cœur courant.
     *
     * Tout ce qui passe par l'APIC — IPI, minuterie locale, ligne routée par
     * l'IO-APIC — s'acquitte ici, et non auprès du PIC. Sans acquittement,
     * l'APIC considère l'interruption toujours en service et ne délivre plus
     * rien de priorité égale ou moindre.
     */
    void EndOfInterrupt(void);

    /// Identifiant matériel du cœur courant, lu de son propre APIC.
    [[nodiscard]] std::uint32_t CurrentId(void);

} /* namespace x86_64::LocalApic */
