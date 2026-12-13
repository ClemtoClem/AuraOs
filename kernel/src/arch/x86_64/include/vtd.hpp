#pragma once

/**
 * @brief Backend d'isolation Intel VT-d.
 *
 * ## Ce que le matériel interpose
 *
 * ```text
 * BDF du périphérique
 *        |
 *        v
 *  Table racine        (256 entrées, indexée par le bus)
 *        |
 *        v
 *  Table de contexte   (256 entrées, indexée par périphérique et fonction)
 *        |
 *        v
 *  Tables de second niveau  (3 ou 4 niveaux selon l'AGAW)
 *        |
 *        v
 *  Mémoire physique
 * ```
 *
 * ## Pourquoi les tables de second niveau ne sont pas celles du processeur
 *
 * Elles leur ressemblent — index de neuf bits, tables de 512 entrées de huit
 * octets — et c'est précisément le piège. Leur encodage diffère sur les points
 * qui comptent :
 *
 * | Bit | Processeur | VT-d second niveau |
 * | --- | --- | --- |
 * | 0 | Présent | **Read** |
 * | 1 | Writable | **Write** |
 * | 2 | User | réservé |
 * | 7 | Page de grande taille | idem |
 * | 63 | No-Exécute | réservé |
 *
 * Il n'y a **pas de bit de présence** : une entrée est valide dès qu'elle
 * accorde un droit. Une entrée entièrement nulle n'accorde rien, et c'est ce
 * qui la rend absente. Réutiliser le format du processeur poserait le bit
 * *Présent
* là où le matériel lit *Read*, et le bit *Writable
* là où il lit
 * *Write
* — ce qui marcherait par accident pour une page en lecture-écriture,
 * et accorderait l'écriture à toute page censée être en lecture seule.
 *
 * ## Nombre de niveaux
 *
 * Il dépend de l'AGAW que l'unité annonce, et ne peut donc pas être fixé à la
 * compilation : la machine d'essai annonce 39 bits, soit **trois** niveaux, là
 * où une machine réelle en annonce le plus souvent 48, soit quatre. Le format
 * est donc un patron paramétré par son nombre de niveaux, et le backend
 * instancie les deux puis choisit à l'amorçage.
 */
#include <cstddef>
#include <cstdint>

#include "memory/dma/iommu.hpp"

namespace x86_64::Vtd {

    /**
     * @brief Table d'opérations du backend.
     *
     * `constexpr`, donc en mémoire morte : aucune initialisation à l'exécution,
     * et rien qu'une écriture errante puisse détourner.
     */
    extern const aura::kernel::memory::IommuOps OPS;
    // --- Diagnostic, pour les tests et l'affichage d'amorçage ---
/// Nombre d'unités réellement mises en service.
    [[nodiscard]] std::size_t UnitCount(void);
    /// Adresse physique des registres de la n-ième unité, ou 0.
    [[nodiscard]] std::uint64_t UnitAddress(std::size_t index);
    /// Niveaux de traduction retenus (3 ou 4), ou 0 si aucune unité.
    [[nodiscard]] unsigned Levels(void);
    /// Largeur d'adresse offerte aux périphériques, en bits.
    [[nodiscard]] unsigned AddressWidth(void);
    /**
     * @brief Relève les fautes signalées par le matériel et les journalise.
     *
     * Appelée par scrutation plutôt que sur interruption : le vecteur de faute
     * d'une unité VT-d se programme par MSI, ce qui suppose un routage
     * d'interruptions de périphérique que le noyau n'expose pas encore. La
     * scrutation suffit à observer qu'une faute a eu lieu, ce qui est
     * exactement ce qu'un test négatif demande.
     *
     * @returns Le nombre de fautes relevées et effacées.
     */
    std::size_t PollFaults(void);
} /* namespace x86_64::Vtd */
