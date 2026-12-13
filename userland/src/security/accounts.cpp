#include "security/accounts.hpp"

#include "config/storage.hpp"
#include "core/i18n.hpp"
#include "gfx/bmp.hpp"
#include "kernel/memory.hpp"
#include "sched/runtime.hpp"
#include "security/password.hpp"
#include "security/sha512.hpp"
#include "sys/abi.hpp"

namespace aura::security {

namespace {

    using i18n::L;

    struct Account {
        AccountInfo info{};
        HashText hash{};
        // Temporisation des echecs (memoire seulement).
        std::uint32_t failures = 0;
        std::uint64_t locked_until = 0;
    };

    /// Verrou qui cede le processeur : le hachage d'un mot de passe dure
    /// plusieurs millisecondes, un verrou tournant bloquerait un coeur.
    class Guard {
    public:
        Guard() {
            while (__atomic_exchange_n(&s_taken, true, __ATOMIC_ACQUIRE)) {
                (void)aura::kernel::sched::Yield();
            }
        }
        ~Guard() { __atomic_store_n(&s_taken, false, __ATOMIC_RELEASE); }
        Guard(const Guard&) = delete;
        Guard& operator=(const Guard&) = delete;

    private:
        static inline bool s_taken = false;
    };

    constinit Account g_accounts[MAX_ACCOUNTS]{};
    constinit std::size_t g_count = 0;
    constinit bool g_loaded = false;
    constinit aura::kernel::lib::BasicText<128> g_path{};
    constinit char g_session[NAME_CAPACITY]{};
    constinit std::uint32_t g_generation = 1;

    struct GrantRecord {
        std::uint64_t nonce = 0;
        std::uint64_t expires_ms = 0;
    };
    constinit GrantRecord g_grants[4]{};
    constinit std::size_t g_next_grant = 0;

    constexpr std::size_t FILE_CAPACITY = MAX_ACCOUNTS * 256;

    [[nodiscard]] std::uint64_t Now() {
        return static_cast<std::uint64_t>(aura::kernel::sys::UptimeMs().value);
    }

    template <std::size_t Capacity>
    void Copy(char (&field)[Capacity], aura::kernel::lib::StringView value) {
        const std::size_t length = value.Size() < Capacity - 1 ? value.Size() : Capacity - 1;
        for (std::size_t index = 0; index < length; ++index) field[index] = value[index];
        field[length] = '\0';
    }

    void Touch() {
        std::uint32_t next = g_generation + 1;
        if (next == 0) next = 1;
        __atomic_store_n(&g_generation, next, __ATOMIC_RELEASE);
    }

    [[nodiscard]] aura::kernel::lib::StringView Path() {
        return g_path.Empty() ? aura::kernel::lib::StringView{USERS_PATH} : g_path.View();
    }

    Account* Find(aura::kernel::lib::StringView name) {
        for (std::size_t index = 0; index < g_count; ++index) {
            if (aura::kernel::lib::StringView{g_accounts[index].info.name} == name) return &g_accounts[index];
        }
        return nullptr;
    }

    std::size_t CountAdmins() {
        std::size_t admins = 0;
        for (std::size_t index = 0; index < g_count; ++index) {
            if (g_accounts[index].info.role == Role::Admin) ++admins;
        }
        return admins;
    }

    /// Decoupe une ligne `a:b:c:d:e`. @returns `false` si elle n'a pas 5 champs.
    bool SplitFields(aura::kernel::lib::StringView line, aura::kernel::lib::StringView (&fields)[5]) {
        std::size_t field = 0;
        std::size_t start = 0;
        for (std::size_t index = 0; index <= line.Size(); ++index) {
            if (index == line.Size() || line[index] == ':') {
                if (field == 5) return false;
                fields[field++] = line.Sub(start, index - start);
                start = index + 1;
            }
        }
        return field == 5;
    }

    void LoadLocked() {
        if (g_loaded) return;
        g_loaded = true;
        g_count = 0;
        char buffer[FILE_CAPACITY];
        std::size_t length = 0;
        if (!config::ReadFile(Path(), buffer, sizeof(buffer), length)) return;
        const aura::kernel::lib::StringView content{buffer, length};
        std::size_t start = 0;
        for (std::size_t index = 0; index <= content.Size() && g_count < MAX_ACCOUNTS; ++index) {
            if (index != content.Size() && content[index] != '\n') continue;
            const aura::kernel::lib::StringView line = content.Sub(start, index - start);
            start = index + 1;
            aura::kernel::lib::StringView fields[5];
            Role role = Role::Standard;
            // Une ligne invalide est ignoree plutot que d'empecher toute connexion.
            if (line.Empty() || !SplitFields(line, fields) || !IsValidName(fields[0]) ||
                !IsValidDisplayName(fields[1]) || !ParseRole(fields[2], role) ||
                !fields[4].StartsWith(aura::kernel::lib::StringView{"$6$"}) || Find(fields[0]) != nullptr) {
                continue;
            }
            Account& account = g_accounts[g_count++];
            account = Account{};
            Copy(account.info.name, fields[0]);
            Copy(account.info.display, fields[1]);
            Copy(account.info.avatar, IsValidAvatar(fields[3]) ? fields[3] : aura::kernel::lib::StringView{"preset0"});
            account.info.role = role;
            account.hash.Assign(fields[4]);
        }
    }

    [[nodiscard]] Status SaveLocked() {
        aura::kernel::lib::BasicText<FILE_CAPACITY> content;
        for (std::size_t index = 0; index < g_count; ++index) {
            const Account& account = g_accounts[index];
            content.Append(account.info.name);
            content.Append(':');
            content.Append(account.info.display);
            content.Append(':');
            content.Append(RoleId(account.info.role));
            content.Append(':');
            content.Append(account.info.avatar);
            content.Append(':');
            content.Append(account.hash.View());
            content.Append('\n');
        }
        const aura::kernel::lib::StringView path = Path();
        std::size_t slash = path.Size();
        while (slash > 0 && path[slash - 1] != '/') --slash;
        if (slash > 1) (void)config::EnsureDirectory(path.Sub(0, slash - 1));
        if (!config::WriteAtomic(path, content.View())) return Status::StorageError;
        Touch();
        return Status::Ok;
    }

    [[nodiscard]] Status CheckPassword(aura::kernel::lib::StringView password, aura::kernel::lib::StringView confirmation) {
        switch (CheckNewPassword(password, confirmation)) {
        case PasswordCheck::Ok: return Status::Ok;
        case PasswordCheck::Empty: return Status::EmptyPassword;
        case PasswordCheck::TooShort:
        case PasswordCheck::TooLong: return Status::WeakPassword;
        case PasswordCheck::Control: return Status::InvalidPassword;
        case PasswordCheck::Mismatch: return Status::PasswordMismatch;
        }
        return Status::InvalidPassword;
    }

    /// Verifie un mot de passe sans temporisation (appelant sous verrou).
    [[nodiscard]] bool VerifyLocked(Account& account, aura::kernel::lib::StringView password) {
        return VerifyPassword(password, account.hash.View());
    }

    [[nodiscard]] Status Throttle(Account& account, std::uint32_t* retry_ms) {
        const std::uint64_t now = Now();
        if (account.locked_until > now) {
            if (retry_ms != nullptr) *retry_ms = static_cast<std::uint32_t>(account.locked_until - now);
            return Status::Throttled;
        }
        return Status::Ok;
    }

    void NoteFailure(Account& account) {
        ++account.failures;
        if (account.failures >= 3) {
            std::uint32_t shift = account.failures - 3;
            if (shift > 5) shift = 5;
            std::uint64_t delay = 1000ull << shift;
            if (delay > 30000) delay = 30000;
            account.locked_until = Now() + delay;
        }
    }

    [[nodiscard]] bool ValidGrantLocked(const Grant& grant, Permission permission) {
        if (grant.nonce == 0 || Now() >= grant.expires_ms) return false;
        bool known = false;
        for (const GrantRecord& record : g_grants) {
            if (record.nonce == grant.nonce && record.expires_ms == grant.expires_ms) known = true;
        }
        if (!known) return false;
        // Le compte doit toujours exister avec le meme role.
        const Account* actor = Find(aura::kernel::lib::StringView{grant.actor});
        return actor != nullptr && actor->info.role == grant.role && Allows(grant.role, permission);
    }

    /// Un co-administrateur ne touche ni aux administrateurs, ni aux co-administrateurs.
    [[nodiscard]] bool MayManage(const Grant& grant, const Account& target) {
        if (grant.role == Role::Admin) return true;
        const bool privileged = target.info.role == Role::Admin || target.info.role == Role::CoAdmin;
        if (!privileged) return true;
        return aura::kernel::lib::StringView{grant.actor} == aura::kernel::lib::StringView{target.info.name};
    }

    [[nodiscard]] bool MayAssign(const Grant& grant, Role role) {
        return grant.role == Role::Admin || role == Role::Standard || role == Role::Limited;
    }

    [[nodiscard]] Status AdminPreamble(const Grant& grant, aura::kernel::lib::StringView name, Account*& target) {
        LoadLocked();
        if (!ValidGrantLocked(grant, Permission::ManageUsers)) return Status::Forbidden;
        target = Find(name);
        if (target == nullptr) return Status::NotFound;
        if (!MayManage(grant, *target)) return Status::Forbidden;
        return Status::Ok;
    }

    // --- Avatars ---

    constexpr std::int32_t AVATAR_SIZE = 96;

    void Put32(std::uint8_t* target, std::uint32_t value) {
        for (int index = 0; index < 4; ++index) target[index] = static_cast<std::uint8_t>(value >> (8 * index));
    }

    /// BMP 32 bits descendant (hauteur negative), XRGB8888 -> BGRA.
    std::size_t EncodeBmp(const std::uint32_t* pixels, std::int32_t width, std::int32_t height,
                          std::uint8_t* output) {
        const std::uint32_t data = static_cast<std::uint32_t>(width * height * 4);
        const std::uint32_t total = 54 + data;
        for (std::size_t index = 0; index < 54; ++index) output[index] = 0;
        output[0] = 'B';
        output[1] = 'M';
        Put32(output + 2, total);
        Put32(output + 10, 54);
        Put32(output + 14, 40);
        Put32(output + 18, static_cast<std::uint32_t>(width));
        Put32(output + 22, static_cast<std::uint32_t>(-height));
        output[26] = 1;
        output[28] = 32;
        Put32(output + 34, data);
        std::uint8_t* cursor = output + 54;
        for (std::int32_t index = 0; index < width * height; ++index) {
            const std::uint32_t pixel = pixels[index];
            *cursor++ = static_cast<std::uint8_t>(pixel);
            *cursor++ = static_cast<std::uint8_t>(pixel >> 8);
            *cursor++ = static_cast<std::uint8_t>(pixel >> 16);
            *cursor++ = 0xff;
        }
        return total;
    }

} /* namespace */

// ============================================================================
// ROLES ET DROITS
// ============================================================================

const char* RoleId(Role role) {
    switch (role) {
    case Role::Admin: return "admin";
    case Role::CoAdmin: return "coadmin";
    case Role::Standard: return "standard";
    case Role::Limited: return "limited";
    }
    return "limited";
}

const char* RoleLabel(Role role) {
    switch (role) {
    case Role::Admin: return L("Administrateur", "Administrator");
    case Role::CoAdmin: return L("Co-administrateur", "Co-administrator");
    case Role::Standard: return L("Standard", "Standard");
    case Role::Limited: return L("Limite", "Limited");
    }
    return "?";
}

bool ParseRole(aura::kernel::lib::StringView text, Role& role) {
    constexpr Role ROLES[] = {Role::Admin, Role::CoAdmin, Role::Standard, Role::Limited};
    for (const Role candidate : ROLES) {
        if (text == aura::kernel::lib::StringView{RoleId(candidate)}) {
            role = candidate;
            return true;
        }
    }
    if (text == aura::kernel::lib::StringView{"co-admin"} || text == aura::kernel::lib::StringView{"user"}) {
        role = text == aura::kernel::lib::StringView{"user"} ? Role::Standard : Role::CoAdmin;
        return true;
    }
    return false;
}

bool Allows(Role role, Permission permission) {
    switch (permission) {
    case Permission::ManageAdmins:
        return role == Role::Admin;
    case Permission::ManageUsers:
    case Permission::SystemSettings:
    case Permission::ManageServices:
    case Permission::ManageProcesses:
    case Permission::SystemFiles:
        return role == Role::Admin || role == Role::CoAdmin;
    case Permission::PowerControl:
    case Permission::PersonalSettings:
        return role != Role::Limited;
    case Permission::LaunchApps:
        return true;
    }
    return false;
}

const char* Describe(Permission permission) {
    switch (permission) {
    case Permission::ManageUsers: return L("gerer les comptes", "manage accounts");
    case Permission::ManageAdmins: return L("gerer les administrateurs", "manage administrators");
    case Permission::SystemSettings: return L("modifier les parametres systeme", "change system settings");
    case Permission::PowerControl: return L("eteindre ou redemarrer", "power off or restart");
    case Permission::ManageServices: return L("piloter les services", "control services");
    case Permission::ManageProcesses: return L("arreter des processus", "stop processes");
    case Permission::SystemFiles: return L("modifier les fichiers systeme", "modify system files");
    case Permission::PersonalSettings: return L("modifier ses reglages", "change personal settings");
    case Permission::LaunchApps: return L("lancer des applications", "launch applications");
    }
    return "?";
}

const char* Describe(Status status) {
    switch (status) {
    case Status::Ok: return L("Termine", "Done");
    case Status::InvalidName:
        return L("Identifiant invalide : lettres minuscules, chiffres, - et _ (32 max), commence par une lettre",
                 "Invalid user name: lowercase letters, digits, - and _ (32 max), starting with a letter");
    case Status::InvalidDisplayName:
        return L("Nom affiche invalide (1 a 47 caracteres, sans ':')", "Invalid display name (1-47 characters, no ':')");
    case Status::InvalidAvatar: return L("Avatar invalide", "Invalid avatar");
    case Status::InvalidImagePath:
        return L("Chemin d'image invalide : fichier .bmp, chemin absolu",
                 "Invalid image path: absolute path to a .bmp file");
    case Status::EmptyPassword: return L("Le mot de passe est vide", "The password is empty");
    case Status::WeakPassword:
        return L("Le mot de passe doit faire 4 a 128 caracteres", "The password must be 4 to 128 characters long");
    case Status::PasswordMismatch:
        return L("La confirmation ne correspond pas", "The confirmation does not match");
    case Status::InvalidPassword:
        return L("Le mot de passe contient un caractere interdit", "The password contains a forbidden character");
    case Status::Exists: return L("Ce compte existe deja", "This account already exists");
    case Status::NotFound: return L("Compte introuvable", "Account not found");
    case Status::Full: return L("Nombre maximal de comptes atteint", "Maximum number of accounts reached");
    case Status::LastAdmin:
        return L("Impossible : il doit rester au moins un administrateur",
                 "Not allowed: at least one administrator must remain");
    case Status::Forbidden: return L("Droits insuffisants", "Insufficient rights");
    case Status::ActiveSession:
        return L("Impossible sur le compte de la session ouverte", "Not allowed on the account of the open session");
    case Status::AuthFailed: return L("Identifiant ou mot de passe incorrect", "Incorrect user name or password");
    case Status::Throttled:
        return L("Trop d'essais : patientez quelques secondes", "Too many attempts: wait a few seconds");
    case Status::NoSession: return L("Aucune session ouverte", "No open session");
    case Status::StorageError: return L("Enregistrement sur le disque impossible", "Could not save to disk");
    case Status::NotFirstBoot: return L("Le systeme est deja configure", "The system is already set up");
    }
    return "?";
}

// ============================================================================
// VALIDATION
// ============================================================================

bool IsValidName(aura::kernel::lib::StringView name) {
    if (name.Empty() || name.Size() >= NAME_CAPACITY) return false;
    const char first = name[0];
    if (!((first >= 'a' && first <= 'z') || first == '_')) return false;
    for (std::size_t index = 1; index < name.Size(); ++index) {
        const char c = name[index];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
    }
    return true;
}

bool IsValidDisplayName(aura::kernel::lib::StringView display) {
    if (display.Empty() || display.Size() >= DISPLAY_CAPACITY) return false;
    bool visible = false;
    for (std::size_t index = 0; index < display.Size(); ++index) {
        const auto byte = static_cast<unsigned char>(display[index]);
        if (byte < 0x20 || byte == 0x7f || byte == ':') return false;
        if (byte != ' ') visible = true;
    }
    return visible;
}

bool IsValidAvatar(aura::kernel::lib::StringView avatar) {
    if (avatar == aura::kernel::lib::StringView{"image"}) return true;
    return avatar.Size() == 7 && avatar.StartsWith(aura::kernel::lib::StringView{"preset"}) && avatar[6] >= '0' &&
           avatar[6] <= '7';
}

// ============================================================================
// LECTURE
// ============================================================================

std::size_t AccountCount() {
    const Guard guard;
    LoadLocked();
    return g_count;
}

bool AccountAt(std::size_t index, AccountInfo& info) {
    const Guard guard;
    LoadLocked();
    if (index >= g_count) return false;
    info = g_accounts[index].info;
    return true;
}

bool FindAccount(aura::kernel::lib::StringView name, AccountInfo& info) {
    const Guard guard;
    LoadLocked();
    const Account* account = Find(name);
    if (account == nullptr) return false;
    info = account->info;
    return true;
}

std::size_t AdminCount() {
    const Guard guard;
    LoadLocked();
    return CountAdmins();
}

bool FirstBootRequired() { return AdminCount() == 0; }

Status CreateInitialAdmin(aura::kernel::lib::StringView name, aura::kernel::lib::StringView display, aura::kernel::lib::StringView password,
                          aura::kernel::lib::StringView confirmation, aura::kernel::lib::StringView avatar) {
    const Guard guard;
    LoadLocked();
    if (CountAdmins() != 0) return Status::NotFirstBoot;
    if (!IsValidName(name)) return Status::InvalidName;
    if (!IsValidDisplayName(display)) return Status::InvalidDisplayName;
    if (!IsValidAvatar(avatar)) return Status::InvalidAvatar;
    const Status checked = CheckPassword(password, confirmation);
    if (checked != Status::Ok) return checked;
    if (Find(name) != nullptr) return Status::Exists;
    if (g_count == MAX_ACCOUNTS) return Status::Full;
    Account account{};
    Copy(account.info.name, name);
    Copy(account.info.display, display);
    Copy(account.info.avatar, avatar);
    account.info.role = Role::Admin;
    if (!HashPassword(password, account.hash)) return Status::StorageError;
    g_accounts[g_count++] = account;
    const Status saved = SaveLocked();
    if (saved != Status::Ok) --g_count;
    return saved;
}

// ============================================================================
// AUTHENTIFICATION ET SESSION
// ============================================================================

Status Authenticate(aura::kernel::lib::StringView name, aura::kernel::lib::StringView password, std::uint32_t* retry_ms) {
    const Guard guard;
    LoadLocked();
    Account* account = Find(name);
    if (account == nullptr) {
        // Meme cout qu'un vrai compte : la duree ne revele pas les noms existants.
        HashText ignored;
        (void)Sha512Crypt(password, aura::kernel::lib::StringView{"$6$rounds=10000$aurainexistant$"}, ignored);
        return Status::AuthFailed;
    }
    const Status throttled = Throttle(*account, retry_ms);
    if (throttled != Status::Ok) return throttled;
    if (!VerifyLocked(*account, password)) {
        NoteFailure(*account);
        return Status::AuthFailed;
    }
    account->failures = 0;
    account->locked_until = 0;
    return Status::Ok;
}

Status OpenSession(aura::kernel::lib::StringView name) {
    const Guard guard;
    LoadLocked();
    if (Find(name) == nullptr) return Status::NotFound;
    Copy(g_session, name);
    Touch();
    return Status::Ok;
}

void CloseSession() {
    const Guard guard;
    g_session[0] = '\0';
    for (GrantRecord& record : g_grants) record = GrantRecord{};
    Touch();
}

bool HasSession() {
    const Guard guard;
    LoadLocked();
    return g_session[0] != '\0' && Find(aura::kernel::lib::StringView{g_session}) != nullptr;
}

bool CurrentUser(AccountInfo& info) {
    const Guard guard;
    LoadLocked();
    const Account* account = g_session[0] != '\0' ? Find(aura::kernel::lib::StringView{g_session}) : nullptr;
    if (account == nullptr) return false;
    info = account->info;
    return true;
}

std::uint32_t Generation() { return __atomic_load_n(&g_generation, __ATOMIC_ACQUIRE); }

bool SessionAllows(Permission permission) {
    AccountInfo info;
    return CurrentUser(info) && Allows(info.role, permission);
}

Status Elevate(Permission permission, aura::kernel::lib::StringView name, aura::kernel::lib::StringView password, Grant& grant) {
    grant = Grant{};
    const Guard guard;
    LoadLocked();
    Account* chosen = nullptr;
    if (!name.Empty()) {
        chosen = Find(name);
        if (chosen == nullptr) return Status::AuthFailed;
        const Status throttled = Throttle(*chosen, nullptr);
        if (throttled != Status::Ok) return throttled;
        if (!VerifyLocked(*chosen, password)) {
            NoteFailure(*chosen);
            return Status::AuthFailed;
        }
        if (!Allows(chosen->info.role, permission)) return Status::Forbidden;
    } else {
        for (std::size_t index = 0; index < g_count && chosen == nullptr; ++index) {
            Account& candidate = g_accounts[index];
            if (!Allows(candidate.info.role, permission)) continue;
            if (Throttle(candidate, nullptr) != Status::Ok) continue;
            if (VerifyLocked(candidate, password)) {
                chosen = &candidate;
            }
        }
        if (chosen == nullptr) {
            for (std::size_t index = 0; index < g_count; ++index) {
                if (Allows(g_accounts[index].info.role, permission)) NoteFailure(g_accounts[index]);
            }
            return Status::AuthFailed;
        }
    }
    chosen->failures = 0;
    chosen->locked_until = 0;
    std::uint64_t nonce = 0;
    while (nonce == 0) (void)RandomBytes(&nonce, sizeof(nonce));
    Copy(grant.actor, aura::kernel::lib::StringView{chosen->info.name});
    grant.role = chosen->info.role;
    grant.expires_ms = Now() + GRANT_LIFETIME_MS;
    grant.nonce = nonce;
    g_grants[g_next_grant] = GrantRecord{nonce, grant.expires_ms};
    g_next_grant = (g_next_grant + 1) % 4;
    return Status::Ok;
}

bool GrantAllows(const Grant& grant, Permission permission) {
    const Guard guard;
    LoadLocked();
    return ValidGrantLocked(grant, permission);
}

void RevokeGrant(Grant& grant) {
    const Guard guard;
    for (GrantRecord& record : g_grants) {
        if (record.nonce == grant.nonce) record = GrantRecord{};
    }
    grant = Grant{};
}

// ============================================================================
// ADMINISTRATION
// ============================================================================

Status AddAccount(const Grant& grant, aura::kernel::lib::StringView name, aura::kernel::lib::StringView display,
                  aura::kernel::lib::StringView password, aura::kernel::lib::StringView confirmation, Role role,
                  aura::kernel::lib::StringView avatar) {
    const Guard guard;
    LoadLocked();
    if (!ValidGrantLocked(grant, Permission::ManageUsers) || !MayAssign(grant, role)) {
        return Status::Forbidden;
    }
    if (!IsValidName(name)) return Status::InvalidName;
    if (!IsValidDisplayName(display)) return Status::InvalidDisplayName;
    if (!IsValidAvatar(avatar)) return Status::InvalidAvatar;
    const Status checked = CheckPassword(password, confirmation);
    if (checked != Status::Ok) return checked;
    if (Find(name) != nullptr) return Status::Exists;
    if (g_count == MAX_ACCOUNTS) return Status::Full;
    Account account{};
    Copy(account.info.name, name);
    Copy(account.info.display, display);
    Copy(account.info.avatar, avatar);
    account.info.role = role;
    if (!HashPassword(password, account.hash)) return Status::StorageError;
    g_accounts[g_count++] = account;
    const Status saved = SaveLocked();
    if (saved != Status::Ok) --g_count;
    return saved;
}

Status RemoveAccount(const Grant& grant, aura::kernel::lib::StringView name) {
    const Guard guard;
    Account* target = nullptr;
    const Status preamble = AdminPreamble(grant, name, target);
    if (preamble != Status::Ok) return preamble;
    if (aura::kernel::lib::StringView{g_session} == name) return Status::ActiveSession;
    if (target->info.role == Role::Admin && CountAdmins() <= 1) return Status::LastAdmin;
    const Account removed = *target;
    const auto index = static_cast<std::size_t>(target - g_accounts);
    for (std::size_t next = index + 1; next < g_count; ++next) g_accounts[next - 1] = g_accounts[next];
    --g_count;
    const Status saved = SaveLocked();
    if (saved != Status::Ok) {
        for (std::size_t next = g_count; next > index; --next) g_accounts[next] = g_accounts[next - 1];
        g_accounts[index] = removed;
        ++g_count;
        return saved;
    }
    aura::kernel::lib::BasicText<96> avatar;
    avatar.Append(AVATAR_DIRECTORY);
    avatar.Append('/');
    avatar.Append(name);
    avatar.Append(".bmp");
    (void)config::RemoveFile(avatar.View());
    return Status::Ok;
}

Status SetRole(const Grant& grant, aura::kernel::lib::StringView name, Role role) {
    const Guard guard;
    Account* target = nullptr;
    const Status preamble = AdminPreamble(grant, name, target);
    if (preamble != Status::Ok) return preamble;
    if (!MayAssign(grant, role)) return Status::Forbidden;
    if (target->info.role == Role::Admin && role != Role::Admin && CountAdmins() <= 1) {
        return Status::LastAdmin;
    }
    const Role previous = target->info.role;
    target->info.role = role;
    const Status saved = SaveLocked();
    if (saved != Status::Ok) target->info.role = previous;
    return saved;
}

Status SetDisplayName(const Grant& grant, aura::kernel::lib::StringView name, aura::kernel::lib::StringView display) {
    const Guard guard;
    Account* target = nullptr;
    const Status preamble = AdminPreamble(grant, name, target);
    if (preamble != Status::Ok) return preamble;
    if (!IsValidDisplayName(display)) return Status::InvalidDisplayName;
    const AccountInfo previous = target->info;
    Copy(target->info.display, display);
    const Status saved = SaveLocked();
    if (saved != Status::Ok) target->info = previous;
    return saved;
}

Status SetAvatar(const Grant& grant, aura::kernel::lib::StringView name, aura::kernel::lib::StringView avatar) {
    const Guard guard;
    Account* target = nullptr;
    const Status preamble = AdminPreamble(grant, name, target);
    if (preamble != Status::Ok) return preamble;
    if (!IsValidAvatar(avatar)) return Status::InvalidAvatar;
    const AccountInfo previous = target->info;
    Copy(target->info.avatar, avatar);
    const Status saved = SaveLocked();
    if (saved != Status::Ok) target->info = previous;
    return saved;
}

Status ResetPassword(const Grant& grant, aura::kernel::lib::StringView name, aura::kernel::lib::StringView password,
                     aura::kernel::lib::StringView confirmation) {
    const Guard guard;
    Account* target = nullptr;
    const Status preamble = AdminPreamble(grant, name, target);
    if (preamble != Status::Ok) return preamble;
    const Status checked = CheckPassword(password, confirmation);
    if (checked != Status::Ok) return checked;
    const HashText previous = target->hash;
    if (!HashPassword(password, target->hash)) return Status::StorageError;
    target->failures = 0;
    target->locked_until = 0;
    const Status saved = SaveLocked();
    if (saved != Status::Ok) target->hash = previous;
    return saved;
}

// ============================================================================
// PROFIL DE LA SESSION
// ============================================================================

Status ChangeOwnDisplayName(aura::kernel::lib::StringView display) {
    const Guard guard;
    LoadLocked();
    Account* account = g_session[0] != '\0' ? Find(aura::kernel::lib::StringView{g_session}) : nullptr;
    if (account == nullptr) return Status::NoSession;
    if (!IsValidDisplayName(display)) return Status::InvalidDisplayName;
    const AccountInfo previous = account->info;
    Copy(account->info.display, display);
    const Status saved = SaveLocked();
    if (saved != Status::Ok) account->info = previous;
    return saved;
}

Status ChangeOwnAvatar(aura::kernel::lib::StringView avatar) {
    const Guard guard;
    LoadLocked();
    Account* account = g_session[0] != '\0' ? Find(aura::kernel::lib::StringView{g_session}) : nullptr;
    if (account == nullptr) return Status::NoSession;
    if (!IsValidAvatar(avatar)) return Status::InvalidAvatar;
    const AccountInfo previous = account->info;
    Copy(account->info.avatar, avatar);
    const Status saved = SaveLocked();
    if (saved != Status::Ok) account->info = previous;
    return saved;
}

Status ChangeOwnPassword(aura::kernel::lib::StringView current, aura::kernel::lib::StringView password,
                         aura::kernel::lib::StringView confirmation) {
    const Guard guard;
    LoadLocked();
    Account* account = g_session[0] != '\0' ? Find(aura::kernel::lib::StringView{g_session}) : nullptr;
    if (account == nullptr) return Status::NoSession;
    const Status throttled = Throttle(*account, nullptr);
    if (throttled != Status::Ok) return throttled;
    if (!VerifyLocked(*account, current)) {
        NoteFailure(*account);
        return Status::AuthFailed;
    }
    const Status checked = CheckPassword(password, confirmation);
    if (checked != Status::Ok) return checked;
    const HashText previous = account->hash;
    if (!HashPassword(password, account->hash)) return Status::StorageError;
    const Status saved = SaveLocked();
    if (saved != Status::Ok) account->hash = previous;
    return saved;
}

bool IsValidImagePath(aura::kernel::lib::StringView path) {
    if (path.Size() < 6 || path.Size() > 255 || path[0] != '/') return false;
    for (std::size_t index = 0; index < path.Size(); ++index) {
        const auto c = static_cast<unsigned char>(path[index]);
        if (c < 0x20 || c == 0x7f) return false;
        // Aucun composant `..` : le chemin designe ce qu'il affiche.
        if (c == '.' && index + 1 < path.Size() && path[index + 1] == '.' &&
            path[index - 1] == '/' && (index + 2 == path.Size() || path[index + 2] == '/')) {
            return false;
        }
    }
    const aura::kernel::lib::StringView extension = path.Sub(path.Size() - 4, 4);
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; };
    return lower(extension[0]) == '.' && lower(extension[1]) == 'b' && lower(extension[2]) == 'm' &&
           lower(extension[3]) == 'p';
}

namespace {

/// Decode, recadre, reduit et ecrit l'avatar ; l'appelant tient le verrou et
/// a verifie le droit d'ecrire pour `name`.
Status WriteAvatarImage(aura::kernel::lib::StringView name, aura::kernel::lib::StringView source) {
    if (!IsValidName(name)) return Status::InvalidName;
    if (!IsValidImagePath(source)) return Status::InvalidImagePath;
    constexpr std::size_t MAX_SOURCE = 1024 * 1024;
    constexpr std::int32_t MAX_SIDE = 512;
    auto* file = static_cast<std::uint8_t*>(malloc(MAX_SOURCE));
    auto* pixels = static_cast<std::uint32_t*>(malloc(MAX_SIDE * MAX_SIDE * 4));
    auto* output = static_cast<std::uint8_t*>(malloc(54 + AVATAR_SIZE * AVATAR_SIZE * 4));
    auto* scaled = static_cast<std::uint32_t*>(malloc(AVATAR_SIZE * AVATAR_SIZE * 4));
    Status status = Status::InvalidAvatar;
    std::size_t length = 0;
    if (file != nullptr && pixels != nullptr && output != nullptr && scaled != nullptr &&
        config::ReadFile(source, reinterpret_cast<char*>(file), MAX_SOURCE, length)) {
        const gfx::Bmp::Result decoded = gfx::Bmp::Decode(file, length, pixels, MAX_SIDE, MAX_SIDE);
        if (decoded.ok && decoded.width > 0 && decoded.height > 0) {
            // Carre central, reduit par moyenne de blocs.
            const std::int32_t side = decoded.width < decoded.height ? decoded.width : decoded.height;
            const std::int32_t left = (decoded.width - side) / 2;
            const std::int32_t top = (decoded.height - side) / 2;
            for (std::int32_t y = 0; y < AVATAR_SIZE; ++y) {
                for (std::int32_t x = 0; x < AVATAR_SIZE; ++x) {
                    const std::int32_t x0 = left + x * side / AVATAR_SIZE;
                    const std::int32_t y0 = top + y * side / AVATAR_SIZE;
                    std::int32_t x1 = left + (x + 1) * side / AVATAR_SIZE;
                    std::int32_t y1 = top + (y + 1) * side / AVATAR_SIZE;
                    if (x1 <= x0) x1 = x0 + 1;
                    if (y1 <= y0) y1 = y0 + 1;
                    std::uint32_t r = 0, g = 0, b = 0, n = 0;
                    for (std::int32_t sy = y0; sy < y1; ++sy) {
                        for (std::int32_t sx = x0; sx < x1; ++sx) {
                            const std::uint32_t pixel = pixels[sy * decoded.width + sx];
                            r += (pixel >> 16) & 0xff;
                            g += (pixel >> 8) & 0xff;
                            b += pixel & 0xff;
                            ++n;
                        }
                    }
                    scaled[y * AVATAR_SIZE + x] = ((r / n) << 16) | ((g / n) << 8) | (b / n);
                }
            }
            const std::size_t size = EncodeBmp(scaled, AVATAR_SIZE, AVATAR_SIZE, output);
            aura::kernel::lib::BasicText<96> path;
            path.Append(AVATAR_DIRECTORY);
            path.Append('/');
            path.Append(name);
            path.Append(".bmp");
            (void)config::EnsureDirectory(aura::kernel::lib::StringView{AVATAR_DIRECTORY});
            status = config::WriteAtomic(path.View(), output, size) ? Status::Ok : Status::StorageError;
            if (status == Status::Ok) Touch();
        }
    }
    free(file);
    free(pixels);
    free(output);
    free(scaled);
    return status;
}

/// Image ecrite : le compte l'utilise, sauvegarde atomique de la base.
Status UseImageAvatar(Account& account) {
    const AccountInfo previous = account.info;
    Copy(account.info.avatar, aura::kernel::lib::StringView{"image"});
    const Status saved = SaveLocked();
    if (saved != Status::Ok) account.info = previous;
    return saved;
}

} /* namespace */

Status ImportOwnAvatar(aura::kernel::lib::StringView source) {
    const Guard guard;
    LoadLocked();
    Account* account = g_session[0] != '\0' ? Find(aura::kernel::lib::StringView{g_session}) : nullptr;
    if (account == nullptr) return Status::NoSession;
    const Status written = WriteAvatarImage(aura::kernel::lib::StringView{account->info.name}, source);
    return written == Status::Ok ? UseImageAvatar(*account) : written;
}

Status ImportAvatar(const Grant& grant, aura::kernel::lib::StringView name, aura::kernel::lib::StringView source) {
    const Guard guard;
    Account* target = nullptr;
    const Status preamble = AdminPreamble(grant, name, target);
    if (preamble != Status::Ok) return preamble;
    const Status written = WriteAvatarImage(aura::kernel::lib::StringView{target->info.name}, source);
    return written == Status::Ok ? UseImageAvatar(*target) : written;
}

void UseDatabase(aura::kernel::lib::StringView path) {
    const Guard guard;
    g_path.Assign(path == aura::kernel::lib::StringView{USERS_PATH} ? aura::kernel::lib::StringView{} : path);
    g_loaded = false;
    g_count = 0;
    g_session[0] = '\0';
    for (GrantRecord& record : g_grants) record = GrantRecord{};
    Touch();
}

} /* namespace aura::security */
