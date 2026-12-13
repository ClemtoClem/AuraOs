#pragma once

/**
 * @file console.hpp
 * @brief `/dev/console` — la console de diagnostic, vue comme un flux.
 *
 * ## Le pilote n'emporte pas la console
 * La console est l'un des trois pilotes qui ne peuvent pas passer sous le
 * modèle : une panique doit s'afficher avant qu'il n'existe, et après qu'il a
 * cessé de répondre. Ce pilote-ci ne la reprend donc pas — il l'**expose**, en
 * déléguant à `aura::kernel::Console`, qui reste seule maîtresse du matériel.
 *
 * ## Lire rend la fin du flux
 * Aucun pilote de clavier ni de réception série n'existe encore. Rendre zéro
 * est la réponse honnête : il n'y a rien à lire, et l'appelant le voit.
 */

#include "dev/char_device.hpp"
#include "dev/driver.hpp"
#include "fs/devfs.hpp"

namespace aura::kernel::dev {

    class ConsoleStream final : public DriverInstance, public CharDevice {
    public:
        static constexpr const char*       NAME         = "console";
        static constexpr const char* const COMPATIBLE[] = {"aura,console"};
        static constexpr DeviceClass       CLASS        = DeviceClass::Stream;

        [[nodiscard]] static DeviceResult<lib::Box<ConsoleStream>> Create(Device& device);

        [[nodiscard]] DeviceResult<std::size_t> Read(lib::Span<std::uint8_t> destination) override;
        [[nodiscard]] DeviceResult<std::size_t> Write(lib::Span<const std::uint8_t> source) override;

        /// Public pour `Box::TryMake` ; passer par `Create`.
        ConsoleStream() = default;

    private:
        fs::Publication m_node{};
    };

    using ConsoleDriver = InstanceDriver<ConsoleStream>;

} // namespace aura::kernel::dev
