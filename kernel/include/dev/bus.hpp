#pragma once

/**
 * @file bus.hpp
 * @brief Un protocole d'énumération.
 *
 * Le seul rôle d'un bus est de **trouver** du matériel et de le déclarer au
 * gestionnaire. Il ne choisit pas de pilote, il n'en connaît aucun : c'est ce
 * qui empêche un bus de s'attribuer un périphérique dans son coin.
 *
 * ```text
 *     Bus  ──Scan()──>  Device  <──Bind()──  Driver
 * ```
 */

#include "dev/device.hpp"
#include "dev/error.hpp"

namespace aura::kernel::dev {

    class DriverManager;

    class Bus {
    public:
        constexpr Bus() = default;

        Bus(const Bus&)            = delete;
        Bus& operator=(const Bus&) = delete;

        virtual ~Bus() = default;

        /// Nom du bus, qui est aussi celui de sa racine dans l'arborescence.
        [[nodiscard]] virtual const char* Name() const = 0;

        /**
         * @brief Parcourt le bus et déclare chaque périphérique trouvé.
         *
         * @param manager Destinataire des déclarations.
         * @param root    Nœud racine du bus, à donner pour parent aux
         *                périphériques qui n'en ont pas d'autre.
         *
         * @returns `NotPresent` si le bus n'existe pas sur cette machine — un
         *          Device Tree sur x86_64, par exemple. Ce n'est pas une erreur.
         */
        [[nodiscard]] virtual DeviceStatus Scan(DriverManager& manager, Device& root) = 0;
    };

} // namespace aura::kernel::dev
