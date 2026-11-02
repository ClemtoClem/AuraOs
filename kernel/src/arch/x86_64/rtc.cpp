#include "hal/rtc.hpp"

#include "hal/io.hpp"

namespace HAL::Rtc {

namespace {

    /// Port de sélection du registre CMOS, et port de données.
    constexpr std::uint16_t PORT_INDEX = 0x70;
    constexpr std::uint16_t PORT_DATA  = 0x71;

    /**
     * @brief Bit 7 du port d'index : masque l'interruption non masquable.
     *
     * Il partage le port avec le numéro de registre, héritage du PC/AT. On le
     * laisse à zéro — masquer la NMI sans la démasquer ensuite priverait la
     * machine de son dernier signal d'alarme matériel.
     */
    constexpr std::uint8_t NMI_DISABLE = 0x80;

    // --- Registres du MC146818 ---
    constexpr std::uint8_t REG_SECOND   = 0x00;
    constexpr std::uint8_t REG_MINUTE   = 0x02;
    constexpr std::uint8_t REG_HOUR     = 0x04;
    constexpr std::uint8_t REG_DAY      = 0x07;
    constexpr std::uint8_t REG_MONTH    = 0x08;
    constexpr std::uint8_t REG_YEAR     = 0x09;
    constexpr std::uint8_t REG_STATUS_A = 0x0A;
    constexpr std::uint8_t REG_STATUS_B = 0x0B;

    /// Registre A, bit 7 : une mise à jour est en cours, les champs sont instables.
    constexpr std::uint8_t STATUS_A_UPDATE_IN_PROGRESS = 0x80;

    /// Registre B, bit 1 : les heures sont sur 24 h. Bit 2 : les valeurs sont binaires.
    constexpr std::uint8_t STATUS_B_24_HOUR = 0x02;
    constexpr std::uint8_t STATUS_B_BINARY  = 0x04;

    /// Bit 7 d'une heure en 12 h : après-midi.
    constexpr std::uint8_t HOUR_PM = 0x80;

    bool g_available = false;

    [[nodiscard]] std::uint8_t ReadRegister(std::uint8_t index) {
        HAL::IO::PortOut8(PORT_INDEX, static_cast<std::uint8_t>(index & ~NMI_DISABLE));
        HAL::IO::PortWait();
        return HAL::IO::PortIn8(PORT_DATA);
    }

    [[nodiscard]] bool UpdateInProgress() {
        return (ReadRegister(REG_STATUS_A) & STATUS_A_UPDATE_IN_PROGRESS) != 0;
    }

    /**
     * @brief Décode un octet en décimal codé binaire.
     *
     * Le CMOS livre par défaut ses valeurs sous cette forme : chaque quartet
     * porte un chiffre décimal, si bien que l'octet `0x59` vaut cinquante-neuf
     * et non quatre-vingt-neuf. Oublier la conversion ne se voit pas tout de
     * suite — les dix premières secondes de chaque minute sont identiques dans
     * les deux codages.
     */
    [[nodiscard]] constexpr std::uint8_t FromBcd(std::uint8_t value) {
        return static_cast<std::uint8_t>((value & 0x0Fu) + ((value >> 4) * 10u));
    }

    /// Lit les six champs d'un seul trait, sans conversion.
    struct RawTime {
        std::uint8_t second, minute, hour, day, month, year;

        [[nodiscard]] bool operator==(const RawTime&) const = default;
    };

    [[nodiscard]] RawTime ReadRaw() {
        return RawTime{
            .second = ReadRegister(REG_SECOND),
            .minute = ReadRegister(REG_MINUTE),
            .hour   = ReadRegister(REG_HOUR),
            .day    = ReadRegister(REG_DAY),
            .month  = ReadRegister(REG_MONTH),
            .year   = ReadRegister(REG_YEAR),
        };
    }

} /* namespace */

bool Init(void) {
    // Le circuit n'a pas de registre d'identification : on vérifie qu'il répond
    // quelque chose de sensé plutôt que de le croire présent sur parole.
    //
    // Un port d'E/S non câblé rend 0xFF ; un registre A qui vaut 0xFF annoncerait
    // un diviseur impossible en même temps qu'une mise à jour perpétuelle.
    const std::uint8_t status_a = ReadRegister(REG_STATUS_A);
    if (status_a == 0xFF) {
        g_available = false;
        return false;
    }

    // Et la mise à jour doit finir par s'achever : un circuit qui la signale
    // sans fin est arrêté, et le lire donnerait une date figée.
    for (int guard = 0; guard < 1'000'000; ++guard) {
        if (!UpdateInProgress()) {
            g_available = true;
            return true;
        }
    }

    g_available = false;
    return false;
}

bool IsAvailable(void) {
    return g_available;
}

const char* Name(void) {
    return g_available ? "MC146818 (CMOS)" : "aucun";
}

bool Read(DateTime& out) {
    if (!g_available) {
        return false;
    }

    // --- Attendre la fin d'une mise à jour, puis lire deux fois ---
    //
    // Le circuit met ses registres à jour une fois par seconde, et pendant cette
    // fraction de milliseconde ils sont incohérents entre eux. Attendre ne suffit
    // pourtant pas : la mise à jour peut survenir **entre** deux de nos lectures,
    // et l'on obtiendrait alors 12:59:59 devenu 13:59:59 — une heure d'écart pour
    // une seconde écoulée.
    //
    // La parade est de lire deux fois de suite et d'exiger l'identité. Deux
    // lectures identiques n'ont pas pu enjamber une mise à jour.
    RawTime first{};
    RawTime second{};

    bool stable = false;
    for (int attempt = 0; attempt < 16 && !stable; ++attempt) {
        for (int guard = 0; guard < 1'000'000 && UpdateInProgress(); ++guard) {
        }

        first  = ReadRaw();
        second = ReadRaw();
        stable = (first == second);
    }

    if (!stable) {
        return false;
    }

    // --- Décoder selon ce que le registre B annonce ---
    const std::uint8_t status_b = ReadRegister(REG_STATUS_B);
    const bool         binary   = (status_b & STATUS_B_BINARY) != 0;
    const bool         hours_24 = (status_b & STATUS_B_24_HOUR) != 0;

    // L'heure demande un soin particulier : son bit d'après-midi doit être
    // retiré **avant** la conversion BCD, sans quoi il en fausserait le quartet
    // de poids fort.
    const bool         afternoon  = !hours_24 && (first.hour & HOUR_PM) != 0;
    const std::uint8_t hour_field = static_cast<std::uint8_t>(first.hour & ~HOUR_PM);

    auto decode = [binary](std::uint8_t value) {
        return binary ? value : FromBcd(value);
    };

    out.second = decode(first.second);
    out.minute = decode(first.minute);
    out.day    = decode(first.day);
    out.month  = decode(first.month);
    out.hour   = decode(hour_field);

    if (!hours_24) {
        // En 12 h, minuit s'écrit 12 et non 0 : la conversion n'est pas un
        // simple « ajouter douze l'après-midi ».
        if (out.hour == 12) {
            out.hour = 0;
        }
        if (afternoon) {
            out.hour = static_cast<std::uint8_t>(out.hour + 12);
        }
    }

    // --- Le siècle ---
    //
    // Le registre d'année ne porte que deux chiffres. L'ACPI décrit bien un
    // registre de siècle, mais son numéro varie d'une machine à l'autre et la
    // FADT qui le donne n'est pas lue ici. On tranche par convention : un noyau
    // écrit en 2026 ne tournera pas sur une machine réglée en 1970, et une
    // valeur inférieure à 70 désigne donc le XXIe siècle.
    const std::uint8_t year_field = decode(first.year);
    out.year = static_cast<std::uint16_t>(year_field + (year_field < 70 ? 2000 : 1900));

    return out.IsValid();
}

} /* namespace HAL::Rtc */