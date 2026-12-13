#pragma once

/**
 * @file virtual_bus.hpp
 * @brief Le bus des périphériques sans matériel.
 *
 * `null`, `zero`, la console, un disque en RAM : rien ne les énumère, ils
 * existent parce que le noyau le décide. Les déclarer par un bus plutôt que de
 * les publier directement dans `/dev` leur fait suivre **exactement** le chemin
 * d'un périphérique réel — déclaration, appariement par `compatible`, liaison —
 * et c'est ce chemin que leurs tests éprouvent.
 */

#include "dev/bus.hpp"

namespace aura::kernel::dev {

    class VirtualBus final : public Bus {
    public:
        [[nodiscard]] const char*  Name() const override { return "virtual"; }
        [[nodiscard]] DeviceStatus Scan(DriverManager& manager, Device& root) override;
    };

} // namespace aura::kernel::dev
