#pragma once

/**
 * @file mem.hpp
 * @brief `/dev/null`, `/dev/zero` et `/dev/full` — les flux sans matériel.
 *
 * Trois périphériques sans le moindre registre, et pourtant le premier banc
 * d'essai de toute la chaîne : bus virtuel, appariement par `compatible`,
 * liaison, publication dans `/dev`, lecture par le VFS. Chacun a un
 * comportement si simple qu'un test peut en vérifier chaque octet.
 *
 * Un seul pilote pour les trois, comme `drivers/char/mem.c` de Linux : ils ne
 * diffèrent que par la réponse à une lecture et à une écriture.
 */

#include "dev/char_device.hpp"
#include "dev/driver.hpp"
#include "fs/devfs.hpp"

namespace aura::kernel::dev {

    class MemStream final : public DriverInstance, public CharDevice {
    public:
        static constexpr const char*       NAME         = "mem";
        static constexpr const char* const COMPATIBLE[] = {"aura,null", "aura,zero", "aura,full"};
        static constexpr DeviceClass       CLASS        = DeviceClass::Stream;

        /// Choisit le comportement d'après `compatible`, puis publie `/dev/<nom>`.
        [[nodiscard]] static DeviceResult<lib::Box<MemStream>> Create(Device& device);

        /**
         * @brief Lecture :
         * - `null` rend la fin du flux ;
         * - `zero` et `full` rendent autant de zéros que demandé.
         */
        [[nodiscard]] DeviceResult<std::size_t> Read(lib::Span<std::uint8_t> destination) override;

        /**
         * @brief Écriture :
         * - `null` et `zero` acceptent tout et ne gardent rien ;
         * - `full` échoue toujours sur « plus de place ». Il sert à vérifier
         *   qu'un appelant traite bien l'échec d'une écriture.
         */
        [[nodiscard]] DeviceResult<std::size_t> Write(lib::Span<const std::uint8_t> source) override;

        enum class Kind : std::uint8_t { Null, Zero, Full };

        [[nodiscard]] Kind StreamKind() const { return m_kind; }

        /// Public pour `Box::TryMake` ; passer par `Create`.
        explicit MemStream(Kind kind) : m_kind(kind) {}

    private:
        Kind m_kind;

        /// Déclaré en dernier : détruit en premier, le nœud disparaît avant le flux.
        fs::Publication m_node{};
    };

    using MemDriver = InstanceDriver<MemStream>;

} // namespace aura::kernel::dev
