#pragma once

/**
 * @file platform_bus.hpp
 * @brief Les périphériques que le firmware déclare dans le Device Tree.
 *
 * ## Un nœud, un périphérique
 * Tout nœud pourvu d'une propriété `compatible` et dont `status` ne dit pas
 * `disabled` devient un `Device` : `compatible` pour l'identité, `reg` pour
 * les plages MMIO, `interrupts` pour le spécificateur brut.
 *
 * ## Ce qui est lu, et ce qui ne l'est pas encore
 * Une adresse de `reg` est exprimée dans l'espace du **parent**. Elle n'est une
 * adresse physique que si aucun bus intermédiaire ne la traduit. Sont donc
 * déclarés :
 * - les enfants directs de la racine ;
 * - les enfants d'un `simple-bus` dont `ranges` est vide — la traduction est
 *   alors l'identité, c'est le `/soc` de la machine `virt` de RISC-V.
 *
 * Un nœud plus profond, ou sous un bus à `ranges` non vide, est **compté mais
 * pas déclaré** : lui donner des adresses non traduites ferait écrire son
 * pilote n'importe où. La traduction par `ranges` viendra avec le premier
 * matériel qui l'exige.
 *
 * Sur x86_64, il n'y a pas de Device Tree : le bus rend `NotPresent`. Son
 * équivalent y est l'ACPI, dont les périphériques se décrivent en AML — un
 * langage qu'il faudrait interpréter.
 */

#include <cstddef>

#include "dev/bus.hpp"

namespace aura::kernel::dev {

    class PlatformBus final : public Bus {
    public:
        [[nodiscard]] const char*  Name() const override { return "platform"; }
        [[nodiscard]] DeviceStatus Scan(DriverManager& manager, Device& root) override;

        /// Nœuds pourvus d'un `compatible`, mais hors de portée — voir l'en-tête.
        [[nodiscard]] std::size_t SkippedCount() const { return m_skipped; }

    private:
        std::size_t m_skipped = 0;
    };

} // namespace aura::kernel::dev
