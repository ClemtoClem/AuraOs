#include "security/password.hpp"

#include "security/sha512.hpp"
#include "sys/abi.hpp"

namespace aura::security {

namespace {

    constexpr char ITOA64[] = "./0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
    constexpr std::size_t MAX_SALT = 16;

    void Base64Triplet(HashText& output, std::uint8_t b2, std::uint8_t b1, std::uint8_t b0,
                       int count) {
        std::uint32_t word = (static_cast<std::uint32_t>(b2) << 16) |
                             (static_cast<std::uint32_t>(b1) << 8) | b0;
        for (int index = 0; index < count; ++index) {
            output.Append(ITOA64[word & 0x3f]);
            word >>= 6;
        }
    }

    /// Ajoute `length` octets formes de `digest` repete (etapes 11/16/20 du
    /// document de reference d'Ulrich Drepper).
    void AddRepeated(Sha512& context, const std::uint8_t (&digest)[Sha512::DIGEST_SIZE],
                     std::size_t length) {
        while (length >= Sha512::DIGEST_SIZE) {
            context.Update(digest, Sha512::DIGEST_SIZE);
            length -= Sha512::DIGEST_SIZE;
        }
        context.Update(digest, length);
    }

    /// Produit `length` octets (<= MAX_PASSWORD / MAX_SALT) formes de `digest` repete.
    void Repeat(const std::uint8_t (&digest)[Sha512::DIGEST_SIZE], std::uint8_t* output,
                std::size_t length) {
        for (std::size_t index = 0; index < length; ++index) {
            output[index] = digest[index % Sha512::DIGEST_SIZE];
        }
    }

    [[nodiscard]] bool ParseUnsigned(aura::kernel::lib::StringView text, std::uint32_t& value) {
        if (text.Empty() || text.Size() > 9) return false;
        value = 0;
        for (std::size_t index = 0; index < text.Size(); ++index) {
            if (text[index] < '0' || text[index] > '9') return false;
            value = value * 10 + static_cast<std::uint32_t>(text[index] - '0');
        }
        return true;
    }

} /* namespace */

bool Sha512Crypt(aura::kernel::lib::StringView password, aura::kernel::lib::StringView setting, HashText& output) {
    output.Clear();
    if (!setting.StartsWith(aura::kernel::lib::StringView{"$6$"}) || password.Size() > MAX_PASSWORD) {
        return false;
    }
    aura::kernel::lib::StringView rest = setting.Sub(3, setting.Size() - 3);
    std::uint32_t rounds = 5000;
    bool custom_rounds = false;
    if (rest.StartsWith(aura::kernel::lib::StringView{"rounds="})) {
        std::size_t end = 7;
        while (end < rest.Size() && rest[end] != '$') ++end;
        if (end == rest.Size() || !ParseUnsigned(rest.Sub(7, end - 7), rounds)) return false;
        if (rounds < MIN_ROUNDS) rounds = MIN_ROUNDS;
        if (rounds > MAX_ROUNDS) rounds = MAX_ROUNDS;
        custom_rounds = true;
        rest = rest.Sub(end + 1, rest.Size() - end - 1);
    }
    std::size_t salt_length = 0;
    while (salt_length < rest.Size() && salt_length < MAX_SALT && rest[salt_length] != '$') {
        ++salt_length;
    }
    const aura::kernel::lib::StringView salt = rest.Sub(0, salt_length);
    const std::size_t key_length = password.Size();

    std::uint8_t a[Sha512::DIGEST_SIZE];
    std::uint8_t b[Sha512::DIGEST_SIZE];
    std::uint8_t p_bytes[MAX_PASSWORD];
    std::uint8_t s_bytes[MAX_SALT];

    // B = SHA512(cle, sel, cle)
    Sha512 context;
    context.Update(password.Data(), key_length);
    context.Update(salt.Data(), salt_length);
    context.Update(password.Data(), key_length);
    context.Finish(b);

    // A = SHA512(cle, sel, B repete sur |cle|, puis cle/B selon les bits de |cle|)
    context.Reset();
    context.Update(password.Data(), key_length);
    context.Update(salt.Data(), salt_length);
    AddRepeated(context, b, key_length);
    for (std::size_t bits = key_length; bits != 0; bits >>= 1) {
        if ((bits & 1) != 0) {
            context.Update(b, Sha512::DIGEST_SIZE);
        } else {
            context.Update(password.Data(), key_length);
        }
    }
    context.Finish(a);

    // P : cle repetee |cle| fois, condensee puis etiree a |cle| octets.
    context.Reset();
    for (std::size_t index = 0; index < key_length; ++index) {
        context.Update(password.Data(), key_length);
    }
    std::uint8_t dp[Sha512::DIGEST_SIZE];
    context.Finish(dp);
    Repeat(dp, p_bytes, key_length);

    // S : sel repete 16 + A[0] fois, condense puis etire a |sel| octets.
    context.Reset();
    for (std::size_t index = 0; index < 16u + a[0]; ++index) {
        context.Update(salt.Data(), salt_length);
    }
    std::uint8_t ds[Sha512::DIGEST_SIZE];
    context.Finish(ds);
    Repeat(ds, s_bytes, salt_length);

    // Tours : c'est ici que le cout se paie.
    std::uint8_t c[Sha512::DIGEST_SIZE];
    for (std::size_t index = 0; index < Sha512::DIGEST_SIZE; ++index) c[index] = a[index];
    for (std::uint32_t round = 0; round < rounds; ++round) {
        context.Reset();
        if ((round & 1) != 0) {
            context.Update(p_bytes, key_length);
        } else {
            context.Update(c, Sha512::DIGEST_SIZE);
        }
        if (round % 3 != 0) context.Update(s_bytes, salt_length);
        if (round % 7 != 0) context.Update(p_bytes, key_length);
        if ((round & 1) != 0) {
            context.Update(c, Sha512::DIGEST_SIZE);
        } else {
            context.Update(p_bytes, key_length);
        }
        context.Finish(c);
    }

    output.Append("$6$");
    if (custom_rounds) {
        output.Append("rounds=");
        output.AppendUnsigned(rounds);
        output.Append('$');
    }
    output.Append(salt);
    output.Append('$');
    constexpr std::uint8_t ORDER[21][3] = {
        {0, 21, 42},  {22, 43, 1},  {44, 2, 23},  {3, 24, 45},  {25, 46, 4},  {47, 5, 26},
        {6, 27, 48},  {28, 49, 7},  {50, 8, 29},  {9, 30, 51},  {31, 52, 10}, {53, 11, 32},
        {12, 33, 54}, {34, 55, 13}, {56, 14, 35}, {15, 36, 57}, {37, 58, 16}, {59, 17, 38},
        {18, 39, 60}, {40, 61, 19}, {62, 20, 41},
    };
    for (const auto& triplet : ORDER) {
        Base64Triplet(output, c[triplet[0]], c[triplet[1]], c[triplet[2]], 4);
    }
    Base64Triplet(output, 0, 0, c[63], 2);

    SecureZero(a, sizeof(a));
    SecureZero(b, sizeof(b));
    SecureZero(c, sizeof(c));
    SecureZero(dp, sizeof(dp));
    SecureZero(p_bytes, sizeof(p_bytes));
    return true;
}

bool RandomBytes(void* buffer, std::size_t length) {
    auto* bytes = static_cast<std::uint8_t*>(buffer);
    constexpr aura::kernel::lib::StringView SOURCE{"/dev/hwrng"};
    const auto read = aura::kernel::sys::Invoke(
        aura::kernel::sys::Number::FileRead,
        aura::kernel::sys::Args::Of(reinterpret_cast<std::uintptr_t>(SOURCE.Data()), SOURCE.Size(), 0,
                              reinterpret_cast<std::uintptr_t>(bytes), length));
    if (read.IsOk() && static_cast<std::size_t>(read.value) == length) return true;

    // Repli : horloge, compteur et adresses, melanges par SHA-512. Bien moins
    // imprevisible qu'une source materielle : le journal le signale.
    static std::uint64_t counter = 0;
    std::uint8_t digest[Sha512::DIGEST_SIZE];
    std::size_t done = 0;
    while (done < length) {
        Sha512 context;
        const std::uint64_t now = static_cast<std::uint64_t>(aura::kernel::sys::UptimeMs().value);
        const std::uint64_t mix[4] = {now, ++counter, reinterpret_cast<std::uintptr_t>(&context),
                                      reinterpret_cast<std::uintptr_t>(buffer)};
        context.Update(mix, sizeof(mix));
        context.Finish(digest);
        for (std::size_t index = 0; index < sizeof(digest) && done < length; ++index) {
            bytes[done++] = digest[index];
        }
    }
    constexpr aura::kernel::lib::StringView warning{"[security] /dev/hwrng absent : sel derive de l'horloge\n"};
    (void)aura::kernel::sys::Log(warning.Data(), warning.Size());
    return false;
}

bool HashPassword(aura::kernel::lib::StringView password, HashText& output, std::uint32_t rounds) {
    std::uint8_t random[12];
    (void)RandomBytes(random, sizeof(random));
    aura::kernel::lib::BasicText<48> setting;
    setting.Append("$6$rounds=");
    setting.AppendUnsigned(rounds);
    setting.Append('$');
    // 12 octets = 96 bits = 16 caracteres de 6 bits.
    for (std::size_t group = 0; group < 4; ++group) {
        std::uint32_t word = (static_cast<std::uint32_t>(random[group * 3]) << 16) |
                             (static_cast<std::uint32_t>(random[group * 3 + 1]) << 8) |
                             random[group * 3 + 2];
        for (int index = 0; index < 4; ++index) {
            setting.Append(ITOA64[word & 0x3f]);
            word >>= 6;
        }
    }
    SecureZero(random, sizeof(random));
    return Sha512Crypt(password, setting.View(), output);
}

bool VerifyPassword(aura::kernel::lib::StringView password, aura::kernel::lib::StringView stored) {
    HashText computed;
    if (!Sha512Crypt(password, stored, computed)) return false;
    // Temps constant : la duree ne revele pas le premier octet different.
    std::uint8_t difference = computed.Size() == stored.Size() ? 0 : 1;
    const std::size_t length = computed.Size() < stored.Size() ? computed.Size() : stored.Size();
    for (std::size_t index = 0; index < length; ++index) {
        difference |= static_cast<std::uint8_t>(computed[index] ^ stored[index]);
    }
    return difference == 0;
}

PasswordCheck CheckNewPassword(aura::kernel::lib::StringView password, aura::kernel::lib::StringView confirmation) {
    if (password.Empty()) return PasswordCheck::Empty;
    if (password.Size() < MIN_PASSWORD) return PasswordCheck::TooShort;
    if (password.Size() > MAX_PASSWORD) return PasswordCheck::TooLong;
    for (std::size_t index = 0; index < password.Size(); ++index) {
        const auto byte = static_cast<unsigned char>(password[index]);
        if (byte < 0x20 || byte == 0x7f) return PasswordCheck::Control;
    }
    // Comparaison en temps constant, comme la verification.
    std::uint8_t difference = password.Size() == confirmation.Size() ? 0 : 1;
    const std::size_t length =
        password.Size() < confirmation.Size() ? password.Size() : confirmation.Size();
    for (std::size_t index = 0; index < length; ++index) {
        difference |= static_cast<std::uint8_t>(password[index] ^ confirmation[index]);
    }
    return difference == 0 ? PasswordCheck::Ok : PasswordCheck::Mismatch;
}

} /* namespace aura::security */
