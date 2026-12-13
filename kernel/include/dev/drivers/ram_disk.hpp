#pragma once

/**
 * @file ram_disk.hpp
 * @brief Un disque en mémoire vive — le premier `BlockDevice`.
 *
 * ## Pourquoi un disque qui n'en est pas un
 * Il n'y a pas encore de pilote de stockage réel. Un disque en RAM exerce
 * pourtant tout ce qu'un vrai exercera : blocs entiers, bornes, `/dev/ram0`
 * et son nom convivial `/dev/disk0`, refus d'un accès non aligné par le devfs.
 * Le jour où un pilote virtio-blk ou AHCI arrivera, il n'aura qu'à fournir
 * `DoRead` et `DoWrite` : tout le reste de la chaîne aura déjà été éprouvé.
 *
 * ## Deux objets, deux responsabilités
 * - `RamDiskStorage` est le support : un `BlockDevice` qui possède ses
 *   trames et les rend à sa destruction. Il ne sait rien de `/dev`, et se
 *   teste seul.
 * - `RamDisk` est l'instance du pilote : un support, et ses deux
 *   publications. L'ordre des membres fait l'ordre du démontage.
 *
 * ## Des trames, jamais contiguës, toutes prises d'avance
 * Même choix que le tmpfs : un disque n'a aucun besoin de contiguïté physique.
 * Et un disque qui manquerait de place au milieu d'une écriture rendrait une
 * erreur qu'aucun disque réel ne rend : si la mémoire manque, c'est la
 * liaison qui échoue, franchement.
 */

#include <cstddef>
#include <cstdint>

#include "dev/block_device.hpp"
#include "dev/driver.hpp"
#include "fs/devfs.hpp"
#include "memory/pma/zone.hpp"

namespace aura::kernel::dev {

    /// Taille d'un secteur, celle de presque tous les disques.
    inline constexpr std::uint32_t RAMDISK_BLOCK_SIZE = 512;

    /// Trames maximales par disque : quatre mégaoctets.
    inline constexpr std::size_t RAMDISK_MAX_PAGES = 1024;

    /// Taille d'un disque créé par le bus virtuel : un mégaoctet.
    inline constexpr std::size_t RAMDISK_DEFAULT_PAGES = 256;

    class RamDiskStorage final : public BlockDevice {
    public:
        /**
         * @brief Un support de `pages` trames, mises à zéro.
         * @returns `NoMemory` si le gestionnaire physique n'en a plus — les
         *          trames déjà prises sont alors rendues par le destructeur.
         */
        [[nodiscard]] static DeviceResult<lib::Box<RamDiskStorage>> Create(
            memory::PhysicalMemoryManager& frames, std::size_t pages);

        ~RamDiskStorage() override;

        [[nodiscard]] std::uint32_t BlockSize() const override { return RAMDISK_BLOCK_SIZE; }
        [[nodiscard]] std::uint64_t BlockCount() const override;

        [[nodiscard]] std::size_t PageCount() const { return m_count; }

        /// Public pour `Box::TryMake` ; passer par `Create`.
        explicit RamDiskStorage(memory::PhysicalMemoryManager& frames) : m_frames(&frames) {}

    protected:
        [[nodiscard]] DeviceStatus DoRead(std::uint64_t first, std::uint64_t count, lib::Span<std::uint8_t> destination) override;
        [[nodiscard]] DeviceStatus DoWrite(std::uint64_t first, std::uint64_t count, lib::Span<const std::uint8_t> source) override;

    private:
        /**
         * @brief Octet du disque à `offset`, et ce qui reste de sa trame.
         *
         * Les trames ne sont pas contiguës : un transfert avance trame par
         * trame, et `room` lui dit où s'arrêter avant de changer de trame.
         */
        [[nodiscard]] std::uint8_t* Locate(std::uint64_t offset, std::size_t& room) const;

        memory::PhysicalMemoryManager* m_frames;
        memory::PhysicalPage           m_pages[RAMDISK_MAX_PAGES]{};
        std::size_t                    m_count = 0;
    };

    class RamDisk final : public DriverInstance {
    public:
        static constexpr const char*       NAME         = "ramdisk";
        static constexpr const char* const COMPATIBLE[] = {"aura,ramdisk"};
        static constexpr DeviceClass       CLASS        = DeviceClass::Block;

        /// Prend les trames, publie `/dev/<nom>`, puis le premier `diskN` libre.
        [[nodiscard]] static DeviceResult<lib::Box<RamDisk>> Create(Device& device);

        [[nodiscard]] RamDiskStorage& Storage() { return *m_storage; }

        /// Nom convivial retenu, vide s'il n'y en a pas eu de libre.
        [[nodiscard]] lib::StringView Alias() const { return m_alias.Name(); }

        /// Public pour `Box::TryMake` ; passer par `Create`.
        RamDisk() = default;

    private:
        // L'ordre est celui de l'acquisition ; la destruction le remonte. Les
        // deux nœuds disparaissent — lectures en cours attendues — avant que
        // les trames ne soient rendues.
        lib::Box<RamDiskStorage> m_storage{};
        fs::Publication          m_node{};
        fs::Publication          m_alias{};
    };

    using RamDiskDriver = InstanceDriver<RamDisk>;

} // namespace aura::kernel::dev
