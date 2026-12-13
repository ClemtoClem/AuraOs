/**
 * @file test_security.cpp
 * @brief SHA-512, SHA-512-crypt, comptes et roles, fuseaux, ecriture atomique.
 *
 * Les comptes sont exerces sur `/tmp/aura-users-test` : les tests tournent a
 * chaque demarrage, avant les services, et ne doivent jamais toucher aux
 * comptes reels de `/etc/aura/users`.
 *
 * Le shell est verifie sur ses refus seulement : une invite de mot de passe
 * exige un terminal, que les tests n'ont pas.
 */

#include "config/storage.hpp"
#include "config/timezone.hpp"
#include "runtime/host.hpp"
#include "security/accounts.hpp"
#include "security/password.hpp"
#include "security/sha512.hpp"

#include "test/framework.hpp"

#include <new>

namespace {

    namespace config = aura::config;
    namespace security = aura::security;
    using security::Role;
    using security::Status;

    constexpr aura::kernel::lib::StringView TEST_USERS{"/tmp/aura-users-test"};

    /// Hachage rapide pour les tests : les tours par defaut couteraient des
    /// secondes sous emulation, sans rien prouver de plus.
    bool Hex(const std::uint8_t* digest, std::size_t length, aura::kernel::lib::StringView expected) {
        constexpr char DIGITS[] = "0123456789abcdef";
        if (expected.Size() != length * 2) return false;
        for (std::size_t index = 0; index < length; ++index) {
            if (expected[index * 2] != DIGITS[digest[index] >> 4] ||
                expected[index * 2 + 1] != DIGITS[digest[index] & 15]) {
                return false;
            }
        }
        return true;
    }

} /* namespace */

REGISTER_TEST(security, sha512_vecteurs, aura::kernel::test::Phase::Userland, 470) {
    std::uint8_t digest[security::Sha512::DIGEST_SIZE];
    security::Sha512::Hash("abc", 3, digest);
    KTEST_EXPECT(Hex(digest, sizeof(digest),
                     "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a"
                     "2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f"));
    security::Sha512::Hash("", 0, digest);
    KTEST_EXPECT(Hex(digest, sizeof(digest),
                     "cf83e1357eefb8bdf1542850d66d8007d620e4050b5715dc83f4a921d36ce9ce"
                     "47d0d13c5d85f2b0ff8318d2877eec2f63b931bd47417a81a538327af927da3e"));
    // Deux blocs : le remplissage deborde dans un second bloc.
    const char long_text[] = "abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmno"
                             "ijklmnopjklmnopqklmnopqrlmnopqrsmnopqrstnopqrstu";
    security::Sha512::Hash(long_text, sizeof(long_text) - 1, digest);
    KTEST_EXPECT(Hex(digest, sizeof(digest),
                     "8e959b75dae313da8cf4f72814fc143f8f7779c6eb9f7fa17299aeadb6889018"
                     "501d289e4900f7e4331b99dec4b5433ac7d329eeb6dd26545e96e55b874be909"));
}

REGISTER_TEST(security, sha512_crypt_compatible_glibc, aura::kernel::test::Phase::Userland, 471) {
    security::HashText hash;
    // Vecteur du document de reference (et d'`openssl passwd -6`).
    KTEST_ASSERT(security::Sha512Crypt("Hello world!", "$6$saltstring", hash));
    KTEST_EXPECT(hash.View() == aura::kernel::lib::StringView{
                     "$6$saltstring$svn8UoSVapNtMuq1ukKS4tPQd8iKwSMHWjl/O817G3uBnIFNjnQJuesI68u4OTL"
                     "iBFdcbYEdFCoEOfaS35inz1"});
    KTEST_ASSERT(security::Sha512Crypt("motdepasse", "$6$aura", hash));
    KTEST_EXPECT(hash.View() == aura::kernel::lib::StringView{
                     "$6$aura$6IhMBjj5uGSf8THJw25gc/BryUiF/Xf9rbR0aG4T.C9.0l12e0vSc/q3AUcyKntJr/axZ"
                     "0Mhaakb5WLT.9Y0y."});
    // Tours explicites, sel tronque a 16 caracteres.
    KTEST_ASSERT(security::Sha512Crypt("Hello world!", "$6$rounds=10000$saltstringsaltstring", hash));
    KTEST_EXPECT(hash.View() == aura::kernel::lib::StringView{
                     "$6$rounds=10000$saltstringsaltst$OW1/O6BYHV6BcXZu8QVeXbDWra3Oeqh0sbHbbMCVNSnCM/"
                     "UrjmM0Dp8vOuZeHBy/YTBmSK6H9qs/y3RnOaw5v."});
    KTEST_EXPECT_FALSE(security::Sha512Crypt("x", "$1$md5", hash));
}

REGISTER_TEST(security, hachage_sel_et_verification, aura::kernel::test::Phase::Userland, 472) {
    security::HashText first;
    security::HashText second;
    KTEST_ASSERT(security::HashPassword("secret", first, security::MIN_ROUNDS));
    KTEST_ASSERT(security::HashPassword("secret", second, security::MIN_ROUNDS));
    // Deux sels differents : deux empreintes differentes du meme mot de passe.
    KTEST_EXPECT(first.View() != second.View());
    KTEST_EXPECT(first.StartsWith("$6$rounds=1000$"));
    KTEST_EXPECT(security::VerifyPassword("secret", first.View()));
    KTEST_EXPECT_FALSE(security::VerifyPassword("Secret", first.View()));
    KTEST_EXPECT_FALSE(security::VerifyPassword("", first.View()));

    using security::PasswordCheck;
    KTEST_EXPECT(security::CheckNewPassword("", "") == PasswordCheck::Empty);
    KTEST_EXPECT(security::CheckNewPassword("abc", "abc") == PasswordCheck::TooShort);
    KTEST_EXPECT(security::CheckNewPassword("abcd", "abce") == PasswordCheck::Mismatch);
    KTEST_EXPECT(security::CheckNewPassword("ab\tcd", "ab\tcd") == PasswordCheck::Control);
    KTEST_EXPECT(security::CheckNewPassword("Mot de passe", "Mot de passe") == PasswordCheck::Ok);
}

REGISTER_TEST(security, validation_des_saisies, aura::kernel::test::Phase::Userland, 473) {
    KTEST_EXPECT(security::IsValidName("alice"));
    KTEST_EXPECT(security::IsValidName("_svc-2"));
    KTEST_EXPECT_FALSE(security::IsValidName(""));
    KTEST_EXPECT_FALSE(security::IsValidName("Alice"));
    KTEST_EXPECT_FALSE(security::IsValidName("2pac"));
    KTEST_EXPECT_FALSE(security::IsValidName("a:b"));
    KTEST_EXPECT_FALSE(security::IsValidName("abcdefghijklmnopqrstuvwxyz0123456"));
    KTEST_EXPECT(security::IsValidDisplayName("Élodie Martin"));
    KTEST_EXPECT_FALSE(security::IsValidDisplayName("   "));
    KTEST_EXPECT_FALSE(security::IsValidDisplayName("a:b"));
    KTEST_EXPECT(security::IsValidAvatar("preset3"));
    KTEST_EXPECT(security::IsValidAvatar("image"));
    KTEST_EXPECT_FALSE(security::IsValidAvatar("preset9"));
    KTEST_EXPECT(security::IsValidImagePath("/home/photo.bmp"));
    KTEST_EXPECT(security::IsValidImagePath("/tmp/A.BMP"));
    KTEST_EXPECT_FALSE(security::IsValidImagePath("photo.bmp"));
    KTEST_EXPECT_FALSE(security::IsValidImagePath("/home/photo.png"));
    KTEST_EXPECT_FALSE(security::IsValidImagePath("/etc/../secret.bmp"));
    KTEST_EXPECT_FALSE(security::IsValidImagePath("/tmp/a\nb.bmp"));
    Role role = Role::Limited;
    KTEST_EXPECT(security::ParseRole("coadmin", role) && role == Role::CoAdmin);
    KTEST_EXPECT_FALSE(security::ParseRole("root", role));
    KTEST_EXPECT(security::Allows(Role::CoAdmin, security::Permission::ManageUsers));
    KTEST_EXPECT_FALSE(security::Allows(Role::CoAdmin, security::Permission::ManageAdmins));
    KTEST_EXPECT_FALSE(security::Allows(Role::Limited, security::Permission::PowerControl));
    KTEST_EXPECT(security::Allows(Role::Standard, security::Permission::PersonalSettings));
}

REGISTER_TEST(security, comptes_roles_et_garde_fous, aura::kernel::test::Phase::Userland, 474) {
    (void)config::RemoveFile(TEST_USERS);
    security::UseDatabase(TEST_USERS);

    KTEST_EXPECT(security::FirstBootRequired());
    KTEST_EXPECT(security::CreateInitialAdmin("alice", "Alice", "abcd", "abce", "preset1") ==
                 Status::PasswordMismatch);
    KTEST_ASSERT(security::CreateInitialAdmin("alice", "Alice", "s3cret", "s3cret", "preset1") ==
                 Status::Ok);
    KTEST_EXPECT_FALSE(security::FirstBootRequired());
    KTEST_EXPECT(security::CreateInitialAdmin("bob", "Bob", "s3cret", "s3cret", "preset1") ==
                 Status::NotFirstBoot);

    // Le fichier ne contient que l'empreinte, jamais le mot de passe.
    char content[512];
    std::size_t length = 0;
    KTEST_ASSERT(config::ReadFile(TEST_USERS, content, sizeof(content), length));
    const aura::kernel::lib::StringView file{content, length};
    KTEST_EXPECT(file.StartsWith("alice:Alice:admin:preset1:$6$rounds=10000$"));
    bool leaked = false;
    for (std::size_t index = 0; index + 6 <= length; ++index) {
        if (file.Sub(index, 6) == aura::kernel::lib::StringView{"s3cret"}) leaked = true;
    }
    KTEST_EXPECT_FALSE(leaked);

    KTEST_EXPECT(security::Authenticate("alice", "s3cret") == Status::Ok);
    KTEST_EXPECT(security::Authenticate("alice", "faux") == Status::AuthFailed);
    KTEST_EXPECT(security::Authenticate("personne", "s3cret") == Status::AuthFailed);

    // Elevation et administration.
    security::Grant grant;
    KTEST_EXPECT(security::Elevate(security::Permission::ManageUsers, "", "faux", grant) ==
                 Status::AuthFailed);
    KTEST_ASSERT(security::Elevate(security::Permission::ManageUsers, "", "s3cret", grant) == Status::Ok);
    KTEST_EXPECT(security::AddAccount(grant, "carol", "Carol", "pass1", "pass1", Role::CoAdmin,
                                      "preset2") == Status::Ok);
    KTEST_EXPECT(security::AddAccount(grant, "dave", "Dave", "pass2", "pass2", Role::Standard,
                                      "preset3") == Status::Ok);
    KTEST_EXPECT(security::AddAccount(grant, "dave", "Dave", "pass2", "pass2", Role::Standard,
                                      "preset3") == Status::Exists);
    KTEST_EXPECT(security::AccountCount() == 3);

    // Le dernier administrateur ne peut ni partir ni etre retrograde.
    KTEST_EXPECT(security::SetRole(grant, "alice", Role::Standard) == Status::LastAdmin);
    KTEST_EXPECT(security::OpenSession("alice") == Status::Ok);
    KTEST_EXPECT(security::RemoveAccount(grant, "alice") == Status::ActiveSession);

    // Un co-administrateur gere les comptes standard, pas les administrateurs.
    security::Grant coadmin;
    KTEST_ASSERT(security::Elevate(security::Permission::ManageUsers, "carol", "pass1", coadmin) ==
                 Status::Ok);
    KTEST_EXPECT(security::SetRole(coadmin, "dave", Role::Limited) == Status::Ok);
    KTEST_EXPECT(security::SetRole(coadmin, "dave", Role::Admin) == Status::Forbidden);
    KTEST_EXPECT(security::RemoveAccount(coadmin, "alice") == Status::Forbidden);
    KTEST_EXPECT(security::ResetPassword(coadmin, "dave", "neuf1", "neuf1") == Status::Ok);
    KTEST_EXPECT(security::Authenticate("dave", "neuf1") == Status::Ok);
    security::Grant limited;
    KTEST_EXPECT(security::Elevate(security::Permission::ManageUsers, "dave", "neuf1", limited) ==
                 Status::Forbidden);
    KTEST_EXPECT(security::RemoveAccount(coadmin, "dave") == Status::Ok);
    security::RevokeGrant(coadmin);
    KTEST_EXPECT(security::SetRole(coadmin, "carol", Role::Standard) == Status::Forbidden);

    // Profil de la session : le mot de passe actuel est exige.
    KTEST_EXPECT(security::ChangeOwnDisplayName("Alice M.") == Status::Ok);
    KTEST_EXPECT(security::ChangeOwnPassword("faux", "nouveau", "nouveau") == Status::AuthFailed);
    KTEST_EXPECT(security::ChangeOwnPassword("s3cret", "nouveau", "nouveau") == Status::Ok);
    security::AccountInfo info;
    KTEST_ASSERT(security::CurrentUser(info));
    KTEST_EXPECT(aura::kernel::lib::StringView{info.display} == aura::kernel::lib::StringView{"Alice M."});

    // Relecture depuis le fichier (cache vide).
    security::UseDatabase(TEST_USERS);
    KTEST_EXPECT(security::AccountCount() == 2);
    KTEST_EXPECT(security::Authenticate("alice", "nouveau") == Status::Ok);
    KTEST_EXPECT_FALSE(security::HasSession());

    security::UseDatabase(security::USERS_PATH);
    (void)config::RemoveFile(TEST_USERS);
}

REGISTER_TEST(security, temporisation_des_echecs, aura::kernel::test::Phase::Userland, 475) {
    (void)config::RemoveFile(TEST_USERS);
    security::UseDatabase(TEST_USERS);
    KTEST_ASSERT(security::CreateInitialAdmin("root_", "Racine", "juste", "juste", "preset0") ==
                 Status::Ok);
    for (int attempt = 0; attempt < 3; ++attempt) {
        KTEST_EXPECT(security::Authenticate("root_", "faux") == Status::AuthFailed);
    }
    std::uint32_t retry = 0;
    // Meme le bon mot de passe est refuse pendant la temporisation.
    KTEST_EXPECT(security::Authenticate("root_", "juste", &retry) == Status::Throttled);
    KTEST_EXPECT(retry > 0 && retry <= 1000);
    security::UseDatabase(security::USERS_PATH);
    (void)config::RemoveFile(TEST_USERS);
}

REGISTER_TEST(security, fuseaux_horaires, aura::kernel::test::Phase::Userland, 476) {
    namespace tz = config::timezone;
    std::int32_t offset = 0;
    KTEST_EXPECT(tz::OffsetOf("Europe/Paris", offset) && offset == 60);
    KTEST_EXPECT(tz::OffsetOf("UTC+05:30", offset) && offset == 330);
    KTEST_EXPECT(tz::OffsetOf("UTC-3", offset) && offset == -180);
    KTEST_EXPECT_FALSE(tz::IsValid("UTC+15"));
    KTEST_EXPECT_FALSE(tz::IsValid("UTC+01:20"));
    KTEST_EXPECT_FALSE(tz::IsValid("Mars/Olympus"));
    aura::kernel::lib::BasicText<16> text;
    tz::FormatOffset(-570, text);
    KTEST_EXPECT(text.View() == aura::kernel::lib::StringView{"UTC-09:30"});
    // Passage de jour, de mois et d'annee.
    tz::LocalTime utc;
    utc.year = 2026; utc.month = 12; utc.day = 31; utc.hour = 23; utc.minute = 30;
    const tz::LocalTime paris = tz::ToLocal(utc, 60);
    KTEST_EXPECT(paris.year == 2027 && paris.month == 1 && paris.day == 1 && paris.hour == 0 &&
                 paris.minute == 30);
    tz::LocalTime leap;
    leap.year = 2024; leap.month = 3; leap.day = 1; leap.hour = 2; leap.minute = 0;
    const tz::LocalTime hawaii = tz::ToLocal(leap, -600);
    KTEST_EXPECT(hawaii.month == 2 && hawaii.day == 29 && hawaii.hour == 16);
}

REGISTER_TEST(security, ecriture_atomique, aura::kernel::test::Phase::Userland, 477) {
    constexpr aura::kernel::lib::StringView path{"/tmp/aura-atomic-test"};
    KTEST_ASSERT(config::WriteAtomic(path, aura::kernel::lib::StringView{"premier"}));
    KTEST_ASSERT(config::WriteAtomic(path, aura::kernel::lib::StringView{"second, plus long"}));
    char buffer[64];
    std::size_t length = 0;
    KTEST_ASSERT(config::ReadFile(path, buffer, sizeof(buffer), length));
    const aura::kernel::lib::StringView written{buffer, length};
    KTEST_EXPECT(written == aura::kernel::lib::StringView{"second, plus long"});
    // Aucun temporaire ne subsiste.
    KTEST_EXPECT_FALSE(config::FileExists("/tmp/aura-atomic-test.tmp"));
    (void)config::RemoveFile(path);
}

namespace {
    bool Mentions(aura::kernel::lib::StringView text, aura::kernel::lib::StringView needle) {
        for (std::size_t index = 0; index + needle.Size() <= text.Size(); ++index) {
            if (text.Sub(index, needle.Size()) == needle) return true;
        }
        return false;
    }

    // Stockage brut : un global a destructeur exigerait `__cxa_atexit`, absent
    // du noyau, et un constructeur non constexpr ne serait jamais execute (pas
    // de .init_array). Les objets sont construits dans le test, jamais detruits.
    alignas(aura::runtime::RuntimeHost) unsigned char
        g_auth_host_storage[sizeof(aura::runtime::RuntimeHost)]{};
    alignas(aura::shell::lang::ValueArena) unsigned char
        g_auth_arena_storage[sizeof(aura::shell::lang::ValueArena)]{};
}

REGISTER_TEST(security, shell_refuse_sans_session_ni_terminal, aura::kernel::test::Phase::Userland, 478) {
    using aura::shell::lang::NativeNamespace;
    using aura::shell::lang::Value;
    (void)config::RemoveFile(TEST_USERS);
    security::UseDatabase(TEST_USERS);
    KTEST_ASSERT(security::CreateInitialAdmin("alice", "Alice", "s3cret", "s3cret", "preset0") ==
                 Status::Ok);
    auto& g_auth_host = *new (g_auth_host_storage) aura::runtime::RuntimeHost();
    auto& g_auth_arena = *new (g_auth_arena_storage) aura::shell::lang::ValueArena();
    aura::kernel::lib::Text error;
    Value result;
    const Value pid = Value::Int(999999);

    // Sans session, rien de protege ne passe, meme depuis un terminal.
    g_auth_host.SetRequester(aura::kernel::proc::Pid{1}, true);
    KTEST_EXPECT_FALSE(g_auth_host.Call(NativeNamespace::Task, "kill", &pid, 1, g_auth_arena,
                                        result, error));
    KTEST_EXPECT(Mentions(error.View(), "aucune session"));

    // Avec session mais sans terminal : refus net, sans invite.
    KTEST_ASSERT(security::OpenSession("alice") == Status::Ok);
    g_auth_host.SetRequester(aura::kernel::proc::Pid{}, false);
    error.Clear();
    KTEST_EXPECT_FALSE(g_auth_host.Call(NativeNamespace::Task, "kill", &pid, 1, g_auth_arena,
                                        result, error));
    KTEST_EXPECT(Mentions(error.View(), "non interactif"));

    Value write[2];
    KTEST_ASSERT(g_auth_arena.MakeText("/etc/aura-auth-test", write[0]));
    KTEST_ASSERT(g_auth_arena.MakeText("x", write[1]));
    error.Clear();
    KTEST_EXPECT_FALSE(g_auth_host.Call(NativeNamespace::File, "write", write, 2, g_auth_arena,
                                        result, error));
    KTEST_EXPECT(Mentions(error.View(), "non interactif"));
    KTEST_EXPECT_FALSE(config::FileExists("/etc/aura-auth-test"));

    Value add[3];
    KTEST_ASSERT(g_auth_arena.MakeText("mallory", add[0]));
    KTEST_ASSERT(g_auth_arena.MakeText("Mallory", add[1]));
    KTEST_ASSERT(g_auth_arena.MakeText("admin", add[2]));
    error.Clear();
    KTEST_EXPECT_FALSE(g_auth_host.Call(NativeNamespace::User, "add", add, 3, g_auth_arena,
                                        result, error));
    KTEST_EXPECT(security::AccountCount() == 1);

    // Un emetteur connu mais non interactif (script) est refuse aussi.
    g_auth_host.SetRequester(aura::kernel::proc::Pid{1}, false);
    error.Clear();
    KTEST_EXPECT_FALSE(g_auth_host.Call(NativeNamespace::Task, "kill", &pid, 1, g_auth_arena,
                                        result, error));

    // Les lectures sans enjeu restent libres.
    error.Clear();
    KTEST_ASSERT(g_auth_host.Call(NativeNamespace::User, "whoami", nullptr, 0, g_auth_arena,
                                  result, error));
    KTEST_EXPECT(g_auth_arena.Text(result) == aura::kernel::lib::StringView{"alice"});

    security::CloseSession();
    g_auth_host.SetRequester(aura::kernel::proc::Pid{}, false);
    security::UseDatabase(security::USERS_PATH);
    (void)config::RemoveFile(TEST_USERS);
}
