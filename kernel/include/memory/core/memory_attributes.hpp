#pragma once

/**
 * @brief Attributs memoire generiques.
 *
 * Ces valeurs decrivent une intention, jamais un encodage materiel. Chaque
 * backend d'architecture les traduira en bits de descripteur — NX et US sur
 * x86_64, AP et UXN/PXN sur AArch64, R/W/X/U sur RISC-V — et ces bits ne
 * doivent jamais remonter jusqu'ici.
 *
 * La raison est concrete : les trois architectures ne partagent pas la meme
 * grammaire de permissions. Sur x86_64 la lecture est implicite et seule
 * l'ecriture se demande ; sur RISC-V les trois bits R, W et X sont independants
 * et une entree sans aucun d'eux designe une table, pas une page. Exposer les
 * bits reviendrait a exposer ces incompatibilites a tout le noyau.
 */

#include <cstdint>

namespace kernel::memory {

    /**
     * @brief Droits d'acces a une page.
     *
     * L'enumeration est fermee plutot que combinable par OU : le backend n'a
     * qu'une poignee de cas a traduire, et les combinaisons absurdes — ou
     * qu'aucun materiel ne sait exprimer — ne sont tout simplement pas
     * representables.
     *
     * L'ecriture seule en fait partie, et son absence merite d'etre justifiee :
     *   - x86_64 : une page presente est toujours lisible, aucun bit ne permet
     *     d'interdire la lecture en autorisant l'ecriture ;
     *   - RISC-V : la specification privilegiee classe l'encodage R=0, W=1 comme
     *     reserve, et le materiel faute dessus ;
     *   - AArch64 : les bits AP de la traduction d'etage 1 ne codent que lecture
     *     seule ou lecture-ecriture.
     *
     * L'intention « ecriture seule » reste legitime — registre d'emission d'un
     * UART dont la lecture depile la FIFO, sonnette d'interruption inter-coeurs,
     * framebuffer qu'on ne relit jamais — mais elle releve de l'accesseur et non
     * de la page : voir WriteOnly<T>, du cote MMIO, qui la fera respecter par le
     * compilateur plutot que par une faute a l'execution.
     */
    enum class MemoryPermissions : std::uint8_t {
        None,                ///< Aucun acces. Page de garde.
        Read,                ///< Lecture seule.
        ReadWrite,           ///< Lecture et ecriture, pas d'execution.
        ReadExecute,         ///< Lecture et execution, pas d'ecriture. Code.
        ReadWriteExecute,    ///< Tout permis. A eviter, voir la note ci-dessous.
    };

    // Une page RWX permet a une ecriture erronee de devenir du code execute :
    // c'est le point de depart de la plupart des exploitations memoire. Le
    // sous-systeme ne l'interdit pas — le chargement d'un module en a besoin —
    // mais aucune de ses valeurs par defaut ne l'emploie.

    [[nodiscard]] constexpr bool IsReadable(MemoryPermissions permissions) {
        return permissions != MemoryPermissions::None;
    }

    [[nodiscard]] constexpr bool IsWritable(MemoryPermissions permissions) {
        return permissions == MemoryPermissions::ReadWrite ||
               permissions == MemoryPermissions::ReadWriteExecute;
    }

    /**
     * @brief Les memes droits, l'ecriture en moins.
     *
     * Employe par le Copy-on-Write : la zone conserve ses droits logiques, mais
     * ses pages sont mappees sans ecriture pour que la premiere tentative
     * faute. L'execution, elle, est preservee — une zone de code partagee doit
     * rester executable.
     */
    [[nodiscard]] constexpr MemoryPermissions WithoutWrite(MemoryPermissions permissions) {
        switch (permissions) {
        case MemoryPermissions::ReadWrite:        return MemoryPermissions::Read;
        case MemoryPermissions::ReadWriteExecute: return MemoryPermissions::ReadExecute;
        default:                                  return permissions;
        }
    }

    [[nodiscard]] constexpr bool IsExecutable(MemoryPermissions permissions) {
        return permissions == MemoryPermissions::ReadExecute ||
               permissions == MemoryPermissions::ReadWriteExecute;
    }

    /**
     * @brief Nature de la memoire visee, qui determine son comportement de cache.
     *
     * La distinction n'est pas cosmetique : ecrire dans un registre de
     * peripherique a travers un cache write-back signifie que l'ecriture pourra
     * n'atteindre le materiel que bien plus tard, ou jamais.
     */
    enum class MemoryType : std::uint8_t {
        Normal,          ///< RAM ordinaire, politique de cache par defaut.
        WriteBack,       ///< RAM, ecritures differees. Le plus rapide.
        WriteThrough,    ///< RAM, ecritures propagees immediatement.
        WriteCombining,  ///< Ecritures regroupees. Framebuffers.
        Uncached,        ///< RAM sans cache.
        Device,          ///< Registres de peripherique : ni cache, ni reordonnancement.
    };

    /// `true` si le type interdit toute mise en cache.
    [[nodiscard]] constexpr bool IsCacheable(MemoryType type) {
        return type != MemoryType::Uncached && type != MemoryType::Device;
    }

    /// `true` si les acces doivent conserver leur ordre de programme.
    [[nodiscard]] constexpr bool IsStronglyOrdered(MemoryType type) {
        return type == MemoryType::Device;
    }

    /// Niveau de privilege requis pour acceder a la page.
    enum class Privilege : std::uint8_t {
        Kernel,  ///< Ring 0 / EL1 / mode superviseur uniquement.
        User,    ///< Egalement accessible depuis Ring 3 / EL0 / mode utilisateur.
    };

    /**
     * @brief Ensemble complet des attributs d'un mappage.
     *
     * Regroupes en une structure plutot que passes separement : la liste
     * d'arguments d'un `map()` en devient lisible, et ajouter un attribut plus
     * tard ne cassera pas tous les appels.
     */
    struct MemoryAttributes {
        MemoryPermissions permissions = MemoryPermissions::None;
        MemoryType        type        = MemoryType::Normal;
        Privilege         privilege   = Privilege::Kernel;

        /// Page partagee entre tous les espaces d'adressage, non invalidee lors
        /// d'un changement de contexte. Reservee aux mappages noyau permanents.
        bool global = false;

        [[nodiscard]] constexpr bool operator==(const MemoryAttributes&) const = default;
    };

    // --- Combinaisons usuelles, pour ne pas les reecrire a chaque appel ---

    namespace Attributes {

        /// Code du noyau : lisible et executable, jamais inscriptible.
        inline constexpr MemoryAttributes KernelCode{
            MemoryPermissions::ReadExecute, MemoryType::Normal, Privilege::Kernel, true};

        /// Donnees du noyau : inscriptibles et non executables.
        inline constexpr MemoryAttributes KernelData{
            MemoryPermissions::ReadWrite, MemoryType::Normal, Privilege::Kernel, true};

        /// Constantes du noyau : lecture seule, non executables.
        inline constexpr MemoryAttributes KernelReadOnly{
            MemoryPermissions::Read, MemoryType::Normal, Privilege::Kernel, true};

        /// Registres de peripherique.
        inline constexpr MemoryAttributes DeviceRegisters{
            MemoryPermissions::ReadWrite, MemoryType::Device, Privilege::Kernel, true};

        /// Page de garde : toute reference doit fauter.
        inline constexpr MemoryAttributes Guard{
            MemoryPermissions::None, MemoryType::Normal, Privilege::Kernel, false};

        inline constexpr MemoryAttributes UserCode{
            MemoryPermissions::ReadExecute, MemoryType::Normal, Privilege::User, false};

        inline constexpr MemoryAttributes UserData{
            MemoryPermissions::ReadWrite, MemoryType::Normal, Privilege::User, false};

    } /* namespace Attributes */

    /// Noms lisibles, pour les messages de diagnostic.
    const char* Describe(MemoryPermissions permissions);
    const char* Describe(MemoryType type);
    const char* Describe(Privilege privilege);

} /* namespace kernel::memory */
