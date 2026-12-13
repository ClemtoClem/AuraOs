#pragma once

/**
 * @file store.hpp
 * @brief Stockage persistant de `/etc` sur un disque bloc.
 *
 * ## Pourquoi pas un vrai système de fichiers disque
 * Ce qui doit survivre à un redémarrage tient en quelques dizaines de
 * kilooctets : paramètres, comptes, avatars. Un système de fichiers complet
 * (allocation de blocs, journal, inodes sur disque) serait mille lignes pour
 * ce besoin. Le magasin garde donc l'arborescence dans un tmpfs monté sur
 * `/etc`, et l'écrit **en entier** sur le disque à chaque validation.
 *
 * ## Atomicité
 * Le disque porte deux emplacements et deux en-têtes. Une validation écrit
 * l'image dans l'emplacement **inactif**, vide le cache du disque, puis écrit
 * l'en-tête de cet emplacement (numéro de séquence suivant, CRC de l'image),
 * et vide à nouveau le cache. Au démarrage, l'en-tête valide de plus grande
 * séquence dont l'image a le bon CRC l'emporte. Une coupure à n'importe quel
 * instant laisse donc soit l'ancienne image, soit la nouvelle — jamais un
 * mélange. C'est la garantie que `fsync` + `rename` donnent ailleurs, et que
 * le userland obtient ici en appelant `FileSync` après son `FileRename`.
 *
 * ## Disposition (secteurs de 512 octets)
 * | Secteur | Contenu |
 * |---------|---------|
 * | 0 | signature du disque (`AURAOS-DISK-v1`), jamais touchée |
 * | 1, 2 | en-têtes des emplacements 0 et 1 |
 * | 512.. | emplacement 0, puis emplacement 1, de même taille |
 *
 * Les secteurs 3 à 511 restent libres : les tests de pilote y écrivent.
 */

#include <cstddef>
#include <cstdint>

#include "fs/error.hpp"
#include "lib/string.hpp"

namespace aura::kernel::memory {
    class PhysicalMemoryManager;
}

namespace aura::kernel::fs {

    enum class StoreState : std::uint8_t {
        Absent,    ///< Magasin non initialisé.
        Volatile,  ///< Pas de disque utilisable : `/etc` est en mémoire seulement.
        Fresh,     ///< Disque présent, aucune image valide : premier démarrage.
        Loaded,    ///< Image relue depuis le disque.
    };

    [[nodiscard]] const char* Describe(StoreState state);

    struct StoreStatus {
        StoreState state = StoreState::Absent;
        std::uint64_t sequence = 0;   ///< Séquence de la dernière image valide.
        std::uint64_t used = 0;       ///< Octets de la dernière image écrite.
        std::uint64_t capacity = 0;   ///< Octets d'un emplacement.
        std::uint32_t commits = 0;    ///< Validations réussies depuis le démarrage.
        std::uint32_t failures = 0;   ///< Validations échouées depuis le démarrage.
    };

    /**
     * @brief Un magasin : un disque, un point de montage déjà monté.
     *
     * Séparé de l'instance globale pour que les tests l'exercent sur un disque
     * en RAM sans toucher à `/etc`.
     */
    class Store {
    public:
        Store(lib::StringView device, lib::StringView mount);

        /// Lit la géométrie du disque. @returns `NoDevice` sans disque utilisable.
        [[nodiscard]] FsStatus Attach();
        /// Recrée l'arborescence depuis la meilleure image du disque.
        [[nodiscard]] FsStatus Load();
        /// Écrit l'arborescence entière, de façon atomique.
        [[nodiscard]] FsStatus Commit();

        [[nodiscard]] const StoreStatus& Status() const { return m_status; }
        void SetState(StoreState state) { m_status.state = state; }

    private:
        struct Header;
        static FsStatus CheckLayout();

        [[nodiscard]] FsStatus ReadSectors(std::uint64_t first, void* destination,
                                           std::uint64_t bytes);
        [[nodiscard]] FsStatus WriteSectors(std::uint64_t first, const void* source,
                                            std::uint64_t bytes);
        [[nodiscard]] FsStatus FlushDevice();
        [[nodiscard]] bool ReadHeader(std::uint32_t slot, Header& header);
        [[nodiscard]] FsStatus LoadSlot(const Header& header);
        [[nodiscard]] FsStatus Restore(const std::uint8_t* image, std::uint64_t length);

        /// Sérialise le répertoire `relative` (sous le montage) dans `m_image`.
        [[nodiscard]] FsStatus Serialise(char* relative, std::size_t length,
                                         std::uint64_t& offset, std::uint32_t depth);

        lib::StringView m_device;
        lib::StringView m_mount;
        std::uint64_t m_slot_sectors = 0;
        std::uint32_t m_active_slot = 1;  ///< Le prochain commit vise l'autre.
        std::uint8_t* m_image = nullptr;  ///< Tampon d'un emplacement, alloué au besoin.
        StoreStatus m_status{};
    };

    /**
     * @brief Monte `/etc` et y recharge l'image du disque `device`.
     *
     * Sans disque, `/etc` est tout de même monté (état `Volatile`) : le système
     * démarre, mais rien ne survivra au redémarrage, et le userland le sait.
     */
    FsStatus InitialisePersistentStore(memory::PhysicalMemoryManager& frames,
                                       lib::StringView device = lib::StringView{"/dev/vda"});

    /// Valide `/etc` sur le disque. Sans effet (succès) en état `Volatile`.
    [[nodiscard]] FsStatus CommitPersistentStore();

    /// `true` si `path` relève du magasin (sous `/etc`).
    [[nodiscard]] bool IsPersistentPath(lib::StringView path);

    [[nodiscard]] StoreStatus PersistentStoreStatus();

} /* namespace aura::kernel::fs */
