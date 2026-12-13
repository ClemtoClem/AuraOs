#pragma once

/**
 * @file accounts.hpp
 * @brief Comptes utilisateurs, roles, session courante et elevation.
 *
 * ## Fichier
 * `/etc/aura/users`, une ligne par compte, sur le modele de `/etc/shadow` :
 *
 *     nom:nom affiche:role:avatar:$6$rounds=10000$sel$empreinte
 *
 * Seule l'empreinte SHA-512-crypt du mot de passe est stockee. Le fichier est
 * reecrit en entier de facon atomique (`config::WriteAtomic`).
 *
 * ## Roles
 * | Role | Droits |
 * |------|--------|
 * | `admin` | tout, y compris creer, promouvoir et supprimer des administrateurs |
 * | `coadmin` | parametres systeme, services, processus, alimentation ; gere les comptes standard et limites, jamais les administrateurs |
 * | `standard` | ses propres reglages (theme, fond, clavier), applications, extinction |
 * | `limited` | applications et son propre profil seulement |
 *
 * Garde-fous : il reste toujours au moins un administrateur ; on ne supprime
 * pas le compte de la session ouverte.
 *
 * ## Elevation
 * Une operation d'administration exige une `Grant` : la preuve, obtenue par
 * `Elevate` avec un mot de passe, qu'un compte disposant du droit vise a ete
 * authentifie il y a moins de cinq minutes. Le userland partage un espace
 * d'adressage : c'est une discipline d'API (impossible d'oublier la
 * verification), pas une frontiere memoire.
 */

#include <cstddef>
#include <cstdint>

#include "lib/text.hpp"

namespace aura::security {

    enum class Role : std::uint8_t { Admin, CoAdmin, Standard, Limited };

    [[nodiscard]] const char* RoleId(Role role);
    [[nodiscard]] const char* RoleLabel(Role role);
    [[nodiscard]] bool ParseRole(aura::kernel::lib::StringView text, Role& role);

    enum class Permission : std::uint8_t {
        ManageUsers,       ///< creer, modifier, supprimer des comptes non administrateurs
        ManageAdmins,      ///< idem pour admin et coadmin, et promouvoir
        SystemSettings,    ///< affichage, langue, fuseau, clavier systeme
        PowerControl,      ///< eteindre, redemarrer
        ManageServices,    ///< demarrer, arreter des services
        ManageProcesses,   ///< arreter des processus
        SystemFiles,       ///< ecrire ou supprimer sous /etc, /dev
        PersonalSettings,  ///< theme, fond d'ecran, disposition
        LaunchApps,
    };

    [[nodiscard]] bool Allows(Role role, Permission permission);
    [[nodiscard]] const char* Describe(Permission permission);

    inline constexpr std::size_t MAX_ACCOUNTS = 8;
    inline constexpr std::size_t NAME_CAPACITY = 32;
    inline constexpr std::size_t DISPLAY_CAPACITY = 48;
    inline constexpr std::size_t AVATAR_CAPACITY = 16;
    inline constexpr const char* USERS_PATH = "/etc/aura/users";
    inline constexpr const char* AVATAR_DIRECTORY = "/etc/aura/avatars";

    /// Ce que le reste du systeme voit d'un compte : jamais l'empreinte.
    struct AccountInfo {
        char name[NAME_CAPACITY]{};
        char display[DISPLAY_CAPACITY]{};
        /// `preset0`..`preset7` (pastille de couleur) ou `image`
        /// (`/etc/aura/avatars/<nom>.bmp`).
        char avatar[AVATAR_CAPACITY]{};
        Role role = Role::Standard;
    };

    enum class Status : std::uint8_t {
        Ok,
        InvalidName,
        InvalidDisplayName,
        InvalidAvatar,
        EmptyPassword,
        WeakPassword,
        PasswordMismatch,
        InvalidPassword,
        Exists,
        NotFound,
        Full,
        LastAdmin,
        Forbidden,
        ActiveSession,
        AuthFailed,
        Throttled,
        NoSession,
        StorageError,
        NotFirstBoot,
        InvalidImagePath,
    };

    /// Message lisible, dans la langue de l'interface. Ne revele jamais si un
    /// nom de compte existe lors d'un echec d'authentification.
    [[nodiscard]] const char* Describe(Status status);

    // --- Validation des saisies ---

    /// `[a-z_][a-z0-9_-]{0,30}` : le nom sert de cle et de nom de fichier.
    [[nodiscard]] bool IsValidName(aura::kernel::lib::StringView name);
    /// 1 a 47 octets UTF-8, sans `:` ni caractere de controle.
    [[nodiscard]] bool IsValidDisplayName(aura::kernel::lib::StringView display);
    [[nodiscard]] bool IsValidAvatar(aura::kernel::lib::StringView avatar);
    /// Chemin absolu d'une image `.bmp` (255 octets au plus, sans `..` ni
    /// caractere de controle).
    [[nodiscard]] bool IsValidImagePath(aura::kernel::lib::StringView path);

    // --- Lecture ---

    [[nodiscard]] std::size_t AccountCount();
    [[nodiscard]] bool AccountAt(std::size_t index, AccountInfo& info);
    [[nodiscard]] bool FindAccount(aura::kernel::lib::StringView name, AccountInfo& info);
    [[nodiscard]] std::size_t AdminCount();

    /// Premier demarrage : aucun administrateur n'existe encore.
    [[nodiscard]] bool FirstBootRequired();

    /// Cree le premier compte, administrateur. Refuse hors premier demarrage.
    [[nodiscard]] Status CreateInitialAdmin(aura::kernel::lib::StringView name, aura::kernel::lib::StringView display,
                                            aura::kernel::lib::StringView password,
                                            aura::kernel::lib::StringView confirmation,
                                            aura::kernel::lib::StringView avatar);

    // --- Authentification ---

    /**
     * @brief Verifie un mot de passe, avec temporisation des echecs.
     *
     * Apres trois echecs consecutifs sur un compte, chaque nouvel essai est
     * refuse pendant un delai qui double (1 s, 2 s, 4 s... 30 s au plus).
     * @param retry_ms recoit le delai restant si `Throttled`.
     */
    [[nodiscard]] Status Authenticate(aura::kernel::lib::StringView name, aura::kernel::lib::StringView password,
                                      std::uint32_t* retry_ms = nullptr);

    // --- Session ---

    [[nodiscard]] Status OpenSession(aura::kernel::lib::StringView name);
    void CloseSession();
    [[nodiscard]] bool HasSession();
    [[nodiscard]] bool CurrentUser(AccountInfo& info);
    /// Incremente a chaque ouverture, fermeture ou modification d'un compte.
    [[nodiscard]] std::uint32_t Generation();
    /// `true` si l'utilisateur de la session a ce droit (faux sans session).
    [[nodiscard]] bool SessionAllows(Permission permission);

    // --- Elevation ---

    struct Grant {
        char actor[NAME_CAPACITY]{};
        Role role = Role::Limited;
        std::uint64_t expires_ms = 0;
        std::uint64_t nonce = 0;
    };

    inline constexpr std::uint64_t GRANT_LIFETIME_MS = 5 * 60 * 1000;

    /**
     * @brief Obtient une autorisation pour `permission`.
     *
     * `name` vide : n'importe quel compte disposant du droit (comme polkit
     * `auth_admin`), le premier dont le mot de passe correspond.
     */
    [[nodiscard]] Status Elevate(Permission permission, aura::kernel::lib::StringView name,
                                 aura::kernel::lib::StringView password, Grant& grant);
    [[nodiscard]] bool GrantAllows(const Grant& grant, Permission permission);
    void RevokeGrant(Grant& grant);

    // --- Administration (exige une Grant ManageUsers) ---

    [[nodiscard]] Status AddAccount(const Grant& grant, aura::kernel::lib::StringView name,
                                    aura::kernel::lib::StringView display, aura::kernel::lib::StringView password,
                                    aura::kernel::lib::StringView confirmation, Role role,
                                    aura::kernel::lib::StringView avatar);
    [[nodiscard]] Status RemoveAccount(const Grant& grant, aura::kernel::lib::StringView name);
    [[nodiscard]] Status SetRole(const Grant& grant, aura::kernel::lib::StringView name, Role role);
    [[nodiscard]] Status SetDisplayName(const Grant& grant, aura::kernel::lib::StringView name,
                                        aura::kernel::lib::StringView display);
    [[nodiscard]] Status SetAvatar(const Grant& grant, aura::kernel::lib::StringView name,
                                   aura::kernel::lib::StringView avatar);
    [[nodiscard]] Status ResetPassword(const Grant& grant, aura::kernel::lib::StringView name,
                                       aura::kernel::lib::StringView password, aura::kernel::lib::StringView confirmation);

    // --- Profil de la session courante ---

    [[nodiscard]] Status ChangeOwnDisplayName(aura::kernel::lib::StringView display);
    [[nodiscard]] Status ChangeOwnAvatar(aura::kernel::lib::StringView avatar);
    /// Exige le mot de passe actuel, toujours.
    [[nodiscard]] Status ChangeOwnPassword(aura::kernel::lib::StringView current, aura::kernel::lib::StringView password,
                                           aura::kernel::lib::StringView confirmation);

    /**
     * @brief Importe une image BMP comme avatar de la session courante.
     *
     * L'image (512x512 au plus) est recadree au centre, reduite a 96x96 et
     * copiee dans `/etc/aura/avatars/<nom>.bmp` (persistant) : le fichier
     * source peut disparaitre ensuite. L'avatar du compte devient `image`.
     */
    [[nodiscard]] Status ImportOwnAvatar(aura::kernel::lib::StringView source);
    /// Meme import pour un autre compte (exige une Grant ManageUsers).
    [[nodiscard]] Status ImportAvatar(const Grant& grant, aura::kernel::lib::StringView name,
                                      aura::kernel::lib::StringView source);

    /// Change le fichier de comptes (tests). Vide le cache et la session.
    void UseDatabase(aura::kernel::lib::StringView path);

} /* namespace aura::security */
