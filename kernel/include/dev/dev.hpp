#pragma once

/**
 * @file dev.hpp
 * @brief Point d'entrée unique du sous-système de périphériques.
 *
 * Inclut le modèle (bus, périphérique, pilote, gestionnaire), les interfaces
 * spécialisées, l'énumérateur PCI, les bus et les pilotes intégrés, et leur
 * mise en service. Un consommateur — `kmain` en tête — n'a qu'à inclure ce
 * fichier.
 *
 * **Tout nouveau bus ou pilote ajouté sous `dev/` s'inscrit ici.**
 */

// --- Modèle ---
#include "dev/error.hpp"
#include "dev/device.hpp"
#include "dev/driver.hpp"
#include "dev/bus.hpp"
#include "dev/manager.hpp"

// --- Interfaces spécialisées ---
#include "dev/block_device.hpp"
#include "dev/char_device.hpp"

// --- Énumération PCI ---
#include "dev/pci/pci.hpp"

// --- Bus ---
#include "dev/buses/virtual_bus.hpp"
#include "dev/buses/platform_bus.hpp"
#include "dev/buses/pci_bus.hpp"

// --- Pilotes intégrés — tous tirés d'une `DriverInstance` (voir dev/driver.hpp) ---
#include "dev/drivers/mem.hpp"
#include "dev/drivers/console.hpp"
#include "dev/drivers/ram_disk.hpp"
#include "dev/drivers/pci_host.hpp"
#include "dev/drivers/rtc.hpp"
#include "dev/drivers/virtio_blk.hpp"
#include "dev/drivers/virtio_rng.hpp"

// --- Virtio : le cœur, et ses deux transports ---
#include "dev/virtio/virtio.hpp"
#include "dev/virtio/mmio_transport.hpp"
#include "dev/virtio/pci_transport.hpp"

// --- Mise en service ---
#include "dev/init.hpp"
