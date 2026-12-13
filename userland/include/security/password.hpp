#pragma once

/**
 * @file password.hpp
 * @brief Hachage des mots de passe : SHA-512-crypt (`$6$`), sel aleatoire.
 *
 * Le format est celui de `/etc/shadow` sous glibc :
 * `$6$rounds=N$<sel de 16 caracteres>$<empreinte de 86 caracteres>`. Le sel
 * vient de la source d'entropie materielle (`/dev/hwrng`, virtio-rng) ; les
 * tours (10 000 par defaut) rendent chaque essai couteux pour un attaquant
 * qui aurait lu le fichier. Le mot de passe en clair n'est jamais ecrit.
 */

#include <cstddef>
#include <cstdint>

#include "lib/text.hpp"

namespace aura::security {

    inline constexpr std::uint32_t DEFAULT_ROUNDS = 10000;
    inline constexpr std::uint32_t MIN_ROUNDS = 1000;
    inline constexpr std::uint32_t MAX_ROUNDS = 999999;
    inline constexpr std::size_t MIN_PASSWORD = 4;
    inline constexpr std::size_t MAX_PASSWORD = 128;

    using HashText = aura::kernel::lib::BasicText<128>;

    /**
     * @brief Calcule `crypt(password, setting)` pour un reglage `$6$[rounds=N$]sel`.
     * @returns `false` si le reglage n'est pas un SHA-512-crypt valide.
     */
    [[nodiscard]] bool Sha512Crypt(aura::kernel::lib::StringView password, aura::kernel::lib::StringView setting,
                                   HashText& output);

    /// Hache un nouveau mot de passe avec un sel aleatoire.
    [[nodiscard]] bool HashPassword(aura::kernel::lib::StringView password, HashText& output,
                                    std::uint32_t rounds = DEFAULT_ROUNDS);

    /// Compare en temps constant le hachage de `password` a `stored`.
    [[nodiscard]] bool VerifyPassword(aura::kernel::lib::StringView password, aura::kernel::lib::StringView stored);

    /// Remplit `buffer` d'octets aleatoires. @returns `false` si seule la
    /// source de repli (horloge) a pu servir.
    bool RandomBytes(void* buffer, std::size_t length);

    enum class PasswordCheck : std::uint8_t { Ok, Empty, TooShort, TooLong, Control, Mismatch };

    /// Regles d'un nouveau mot de passe : 4 a 128 octets, sans caractere de
    /// controle, identique a sa confirmation.
    [[nodiscard]] PasswordCheck CheckNewPassword(aura::kernel::lib::StringView password,
                                                 aura::kernel::lib::StringView confirmation);

} /* namespace aura::security */
