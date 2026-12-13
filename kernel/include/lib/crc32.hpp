#pragma once

/**
 * @file crc32.hpp
 * @brief Somme de contrôle CRC-32C, accélérée par le matériel quand il sait le faire.
 *
 * ## Un seul polynôme, et lequel
 *
 * Ce module calcule le **CRC-32C**, dit de Castagnoli : polynôme `0x1EDC6F41`,
 * représenté sous forme réfléchie par `0x82F63B78`. Ce n'est pas le CRC-32 de
 * l'IEEE 802.3 (`0x04C11DB7`) que produisent gzip ou PNG, et les deux ne donnent
 * évidemment pas les mêmes valeurs.
 *
 * Le choix n'est pas arbitraire : **c'est le seul que les trois architectures
 * savent accélérer**. L'instruction `crc32` du SSE 4.2 ne connaît que
 * Castagnoli ; le jeu CRC d'ARMv8 connaît les deux ; le `clmul` de l'extension
 * Zbc de RISC-V est générique. Retenir l'IEEE 802.3 reviendrait donc à renoncer
 * à l'accélération matérielle sur x86_64 — c'est-à-dire à renoncer à l'objet même
 * de ce module.
 *
 * Le CRC-32C n'y perd rien : ses propriétés de détection d'erreur sont
 * meilleures que celles de l'IEEE 802.3 sur les messages courts, et c'est lui
 * qu'emploient iSCSI, SCTP, ext4 et btrfs.
 *
 * ## Quatre chemins, un seul résultat
 *
 * | Architecture | Accélération | Détection |
 * | --- | --- | --- |
 * | x86_64 | instruction `crc32` du SSE 4.2 | `CPUID.1:ECX[20]` |
 * | AArch64 | `__crc32c*` de `<arm_acle.h>` | `ID_AA64ISAR0_EL1.CRC32` |
 * | RISC-V 64 | `clmul` de l'extension Zbc | propriété `riscv,isa` du Device Tree |
 * | *(repli)* | table de 256 entrées, un octet par tour | — |
 *
 * Les quatre doivent rendre **exactement** la même valeur pour la même entrée.
 * C'est une propriété qui ne se suppose pas : elle se teste, et c'est ce que
 * fait `crc32.somme_materielle_egale_la_table`.
 *
 * ## Le calcul est décomposable
 *
 * `Crc32` traite un tampon d'un bloc. Pour une somme calculée en plusieurs fois
 * — un fichier lu par morceaux, une trame assemblée à la volée — il faut
 * enchaîner soi-même : `Update` sur chaque morceau à partir de `SEED`, puis
 * `Finish` une seule fois à la fin. L'inversion initiale et finale ne doivent
 * être appliquées qu'une fois, sans quoi le résultat n'a plus rien à voir.
 */

#include <concepts>
#include <cstddef>
#include <cstdint>

namespace aura::kernel::lib {

    /**
     * @brief Ce qu'un backend d'accélération doit savoir faire.
     *
     * Le contrat est délibérément minuscule. Un backend ne décide de rien : il
     * répond « je sais faire » ou « je ne sais pas », et sait consommer un
     * tampon. Le choix, l'ensemencement et l'inversion finale restent au
     * généricien — c'est ce qui garantit que les quatre chemins s'accordent.
     */
    template <typename T>
    concept Crc32Accelerator =
        requires(std::uint32_t crc, const std::uint8_t* data, std::size_t length) {
            /**
             * @brief Le jeu d'instructions est-il présent sur **ce** processeur ?
             *
             * Interrogé à l'exécution, jamais supposé : un noyau bâti pour une
             * famille tourne sur toutes ses générations, et le SSE 4.2 comme le
             * jeu CRC d'ARMv8 sont facultatifs.
             */
            { T::IsAvailable() } -> std::same_as<bool>;

            /// Nom du jeu d'instructions, pour le journal d'amorçage.
            { T::Name() } -> std::same_as<const char*>;

            /**
             * @brief Consomme `length` octets et rend le CRC intermédiaire.
             *
             * Ni ensemencement ni inversion : c'est un morceau de chaîne, pas
             * une somme complète.
             *
             * @pre `IsAvailable()` a répondu `true`.
             */
            { T::Update(crc, data, length) } -> std::same_as<std::uint32_t>;
        };

    /**
     * @brief Valeur de départ d'une chaîne.
     *
     * Tous les bits à un : sans cela, une suite de zéros en tête du message
     * laisserait le registre à zéro et resterait indétectable.
     */
    inline constexpr std::uint32_t CRC32_SEED = 0xFFFF'FFFFu;

    /**
     * @brief Reconnaît le jeu d'instructions de la machine.
     *
     * À appeler une fois, depuis le cœur d'amorçage. Ce n'est pas facultatif au
     * sens où l'omettre casserait quelque chose — `Crc32` reste **exact** sans
     * lui — mais il resterait sur le chemin logiciel, plusieurs fois plus lent.
     *
     * @returns `true` si une accélération matérielle a été retenue.
     */
    bool InitialiseCrc32(void);

    /// Nom du chemin réellement emprunté ("table logicielle" à défaut).
    [[nodiscard]] const char* Crc32Backend(void);

    /// @returns `true` si le calcul passe par le matériel.
    [[nodiscard]] bool Crc32IsAccelerated(void);

    /**
     * @brief Somme de contrôle complète d'un tampon.
     *
     * @param data   Début du tampon. `nullptr` autorisé si `length` vaut zéro.
     * @param length Nombre d'octets.
     * @returns Le CRC-32C, ensemencé et inversé — la valeur qu'on transmet ou
     *          qu'on stocke. `Crc32(nullptr, 0)` vaut zéro.
     */
    [[nodiscard]] std::uint32_t Crc32(const void* data, std::size_t length);

    /**
     * @brief Un maillon d'une somme calculée en plusieurs fois.
     *
     * @param crc État courant. `CRC32_SEED` pour le premier morceau.
     * @returns L'état à passer au maillon suivant, ou à `Finish`.
     */
    [[nodiscard]] std::uint32_t Crc32Update(std::uint32_t crc, const void* data,
                                            std::size_t length);

    /// Clôt une chaîne : l'inversion finale, et rien d'autre.
    [[nodiscard]] constexpr std::uint32_t Crc32Finish(std::uint32_t crc) {
        return crc ^ CRC32_SEED;
    }

    /**
     * @brief Le même calcul, **forcé sur la table logicielle**.
     *
     * Existe pour les tests : comparer le chemin matériel à celui-ci est la
     * seule façon de démontrer qu'ils s'accordent. Sur une machine sans
     * accélération, les deux fonctions font le même travail.
     */
    [[nodiscard]] std::uint32_t Crc32Software(const void* data, std::size_t length);

    /// @copydoc Crc32Software
    [[nodiscard]] std::uint32_t Crc32SoftwareUpdate(std::uint32_t crc, const void* data,
                                                    std::size_t length);

} /* namespace aura::kernel::lib */
