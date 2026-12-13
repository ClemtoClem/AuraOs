#pragma once

/**
 * @file rtc.hpp
 * @brief `/dev/rtc` — l'horloge murale, lue comme un fichier.
 *
 * ## Le pilote n'emporte pas l'horloge
 * Le circuit — MC146818 sur PC, PL031 sur `virt` d'ARM, Goldfish sur RISC-V —
 * est piloté par la HAL dès l'amorçage : le journal horodate ses lignes bien
 * avant que le modèle de périphériques n'existe. Comme la console, ce pilote
 * **expose** l'horloge sans la reprendre, et il sert les trois architectures
 * par le même code.
 *
 * ## Ce qu'une lecture rend
 * L'instant présent, en texte ISO 8601 suivi d'un saut de ligne :
 * `2026-09-24T14:05:31\n`. Du texte plutôt qu'une structure binaire : le
 * shell l'affiche tel quel, et un programme le relit sans en-tête à partager.
 * Chaque lecture rend l'instant où elle a lieu ; un flux n'a pas de fin, et
 * un lecteur lit donc une fois.
 */

#include "dev/char_device.hpp"
#include "dev/driver.hpp"
#include "fs/devfs.hpp"

namespace aura::kernel::dev {

    /// Longueur de `AAAA-MM-JJTHH:MM:SS\n`.
    inline constexpr std::size_t RTC_TEXT_LENGTH = 20;

    class RtcClock final : public DriverInstance, public CharDevice {
    public:
        static constexpr const char*       NAME         = "rtc";
        static constexpr const char* const COMPATIBLE[] = {"aura,rtc"};
        static constexpr DeviceClass       CLASS        = DeviceClass::Clock;

        /// @returns `NotPresent` si la HAL n'a reconnu aucun circuit.
        [[nodiscard]] static DeviceResult<lib::Box<RtcClock>> Create(Device& device);

        /// L'instant présent, tronqué à la taille de la vue.
        [[nodiscard]] DeviceResult<std::size_t> Read(lib::Span<std::uint8_t> destination) override;

        /// Refusé : la HAL ne sait pas encore régler l'horloge.
        [[nodiscard]] DeviceResult<std::size_t> Write(lib::Span<const std::uint8_t> source) override;

        /// Public pour `Box::TryMake` ; passer par `Create`.
        RtcClock() = default;

    private:
        fs::Publication m_node{};
    };

    using RtcDriver = InstanceDriver<RtcClock>;

} // namespace aura::kernel::dev
