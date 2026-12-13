#pragma once

/**
 * @brief Attributs mémoire génériques.
 *
 * Ces valeurs décrivent une intention, jamais un encodage matériel. Chaque
 * backend d'architecture les traduira en bits de descripteur — NX et US sur
 * x86_64, AP et UXN/PXN sur AArch64, R/W/X/U sur RISC-V — et ces bits ne
 * doivent jamais remonter jusqu'ici.
 *
 * La raison est concrète : les trois architectures ne partagent pas la même
 * grammaire de permissions. Sur x86_64 la lecture est implicite et seule
 * l'écriture se demande ; sur RISC-V les trois bits R, W et X sont indépendants
 * et une entrée sans aucun d'eux désigne une table, pas une page. Exposer les
 * bits reviendrait à exposer ces incompatibilités à tout le noyau.
 */

#include <cstdint>

namespace aura::kernel::memory {

    /**
     * @brief Droits d'accès à une page.
     *
     * L'énumération est fermée plutôt que combinable par OU : le backend n'a
     * qu'une poignée de cas à traduire, et les combinaisons absurdes — ou
     * qu'aucun matériel ne sait exprimer — ne sont tout simplement pas
     * représentables.
     *
     * L'écriture seule en fait partie, et son absence mérite d'être justifiée :
     *   - x86_64 : une page présente est toujours lisible, aucun bit ne permet
     *     d'interdire la lecture en autorisant l'écriture ;
     *   - RISC-V : la spécification privilégiée classe l'encodage R=0, W=1 comme
     *     réservé, et le matériel faute dessus ;
     *   - AArch64 : les bits AP de la traduction d'étage 1 ne codent que lecture
     *     seule ou lecture-écriture.
     *
     * L'intention « écriture seule » reste légitime — registre d'émission d'un
     * UART dont la lecture dépile la FIFO, sonnette d'interruption inter-cœurs,
     * framebuffer qu'on ne relit jamais — mais elle relève de l'accesseur et non
     * de la page : voir WriteOnly<T>, du côté MMIO, qui la fera respecter par le
     * compilateur plutôt que par une faute à l'exécution.
     */
    enum class MemoryPermissions : std::uint8_t {
        None,
                ///< Aucun accès. Page de garde.
        Read,
                ///< Lecture seule.
        ReadWrite,
           ///< Lecture et écriture, pas d'exécution.
        ReadExecute,
         ///< Lecture et exécution, pas d'écriture. Code.
        ReadWriteExecute,
    ///< Tout permis. À éviter, voir la note ci-dessous.
    };

    // Une page RWX permet à une écriture erronée de devenir du code exécuté :
    // c'est le point de départ de la plupart des exploitations mémoire. Le
    // sous-système ne l'interdit pas — le chargement d'un module en a besoin —
    // mais aucune de ses valeurs par défaut ne l'emploie.
    [[nodiscard]] constexpr bool IsReadable(MemoryPermissions permissions) {
        return permissions != MemoryPermissions::None;
    }

    [[nodiscard]] constexpr bool IsWritable(MemoryPermissions permissions) {
        return permissions == MemoryPermissions::ReadWrite ||
               permissions == MemoryPermissions::ReadWriteExecute;
    }

    /**
     * @brief Les mêmes droits, l'écriture en moins.
     *
     * Employé par le Copy-on-Write : la zone conserve ses droits logiques, mais
     * ses pages sont mappées sans écriture pour que la première tentative
     * faute. L'exécution, elle, est préservée — une zone de code partagée doit
     * rester exécutable.
     */
    [[nodiscard]] constexpr MemoryPermissions WithoutWrite(MemoryPermissions permissions) {
        switch (permissions) {
        case MemoryPermissions::ReadWrite:
        return MemoryPermissions::Read;
        case MemoryPermissions::ReadWriteExecute: return MemoryPermissions::ReadExecute;
        default:
                                  return permissions;
        }
    }

    [[nodiscard]] constexpr bool IsExecutable(MemoryPermissions permissions) {
        return permissions == MemoryPermissions::ReadExecute ||
               permissions == MemoryPermissions::ReadWriteExecute;
    }

    /**
     * @brief Nature de la mémoire visée, qui détermine son comportement de cache.
     *
     * La distinction n'est pas cosmétique : écrire dans un registre de
     * périphérique à travers un cache write-back signifie que l'écriture pourra
     * n'atteindre le matériel que bien plus tard, ou jamais.
     */
    enum class MemoryType : std::uint8_t {
        Normal,
          ///< RAM ordinaire, politique de cache par défaut.
        WriteBack,
       ///< RAM, écritures différées. Le plus rapide.
        WriteThrough,
    ///< RAM, écritures propagées immédiatement.
        WriteCombining,
  ///< Écritures regroupées. Framebuffers.
        Uncached,
        ///< RAM sans cache.
        Device,
          ///< Registres de périphérique : ni cache, ni réordonnancement.
    };

    // `true` si le type interdit toute mise en cache.
    [[nodiscard]] constexpr bool IsCacheable(MemoryType type) {
        return type != MemoryType::Uncached && type != MemoryType::Device;
    }

    // `true` si les accès doivent conserver leur ordre de programme.
    [[nodiscard]] constexpr bool IsStronglyOrdered(MemoryType type) {
        return type == MemoryType::Device;
    }

    // Niveau de privilège requis pour accéder à la page.
    enum class Privilege : std::uint8_t {
        Kernel,
  ///< Ring 0 / EL1 / mode superviseur uniquement.
        User,
    ///< Également accessible depuis Ring 3 / EL0 / mode utilisateur.
    };

    /**
     * @brief Ensemble complet des attributs d'un mappage.
     *
     * Regroupés en une structure plutôt que passés séparément : la liste
     * d'arguments d'un `map()` en devient lisible, et ajouter un attribut plus
     * tard ne cassera pas tous les appels.
     */
    struct MemoryAttributes {
        MemoryPermissions permissions = MemoryPermissions::None;
        MemoryType
        type        = MemoryType::Normal;
        Privilege
         privilege   = Privilege::Kernel;

        // Page partagée entre tous les espaces d'adressage, non invalidée lors
        // d'un changement de contexte. Réservée aux mappages noyau permanents.
        bool global = false;

        [[nodiscard]] constexpr bool operator==(const MemoryAttributes&) const = default;
    };

    // --- Combinaisons usuelles, pour ne pas les réécrire à chaque appel ---
    namespace Attributes {

        // Code du noyau : lisible et exécutable, jamais inscriptible.
        inline constexpr MemoryAttributes KernelCode{
            MemoryPermissions::ReadExecute, MemoryType::Normal, Privilege::Kernel, true};

        // Données du noyau : inscriptibles et non exécutables.
        inline constexpr MemoryAttributes KernelData{
            MemoryPermissions::ReadWrite, MemoryType::Normal, Privilege::Kernel, true};

        // Constantes du noyau : lecture seule, non exécutables.
        inline constexpr MemoryAttributes KernelReadOnly{
            MemoryPermissions::Read, MemoryType::Normal, Privilege::Kernel, true};

        // Registres de périphérique.
        inline constexpr MemoryAttributes DeviceRegisters{
            MemoryPermissions::ReadWrite, MemoryType::Device, Privilege::Kernel, true};

        // Surface graphique : les écritures sont regroupées, jamais relues par
        // le processeur. Sans cela, chaque pixel d'un plein écran 4K part en
        // écriture non combinée et la présentation devient le goulot d'étranglement.
        inline constexpr MemoryAttributes Framebuffer{
            MemoryPermissions::ReadWrite, MemoryType::WriteCombining, Privilege::Kernel, true};

        // Page de garde : toute référence doit fauter.
        inline constexpr MemoryAttributes Guard{
            MemoryPermissions::None, MemoryType::Normal, Privilege::Kernel, false};

        inline constexpr MemoryAttributes UserCode{
            MemoryPermissions::ReadExecute, MemoryType::Normal, Privilege::User, false};

        inline constexpr MemoryAttributes UserData{
            MemoryPermissions::ReadWrite, MemoryType::Normal, Privilege::User, false};

    }
 // namespace Attributes

    // Noms lisibles, pour les messages de diagnostic.
    const char* Describe(MemoryPermissions permissions);
    const char* Describe(MemoryType type);
    const char* Describe(Privilege privilege);

}
 // namespace aura::kernel::memory