#pragma once

/**
 * @file virtio_input.hpp
 * @brief Pilote virtio-input (virtio 1.2, §5.8) : clavier, souris, tablette,
 *        stylet, pave et ecran tactiles, manette.
 *
 * ## Identifier le peripherique
 * Un peripherique virtio-input declare ses capacites a la maniere d'evdev :
 * types d'evenements, codes de boutons et d'axes, proprietes. Le pilote en
 * deduit sa **source** (`aura::kernel::input::InputSource`), selon les memes regles
 * que udev :
 *
 * | Capacites | Source |
 * |---|---|
 * | BTN_GAMEPAD ou BTN_JOYSTICK | manette |
 * | BTN_TOOL_PEN / BTN_STYLUS + ABS_X/Y | stylet de tablette graphique |
 * | ABS_X/Y + BTN_LEFT, sans multipoint ni DIRECT | pointeur absolu (tablette de QEMU) |
 * | contact (BTN_TOUCH ou ABS_MT_*) + INPUT_PROP_DIRECT | ecran tactile |
 * | contact + BTN_TOOL_FINGER, sans DIRECT | pave tactile |
 * | REL_X/Y + BTN_LEFT | souris |
 * | ABS_X/Y sans contact ni bouton | pointeur absolu |
 * | touches alphanumeriques | clavier |
 *
 * ## Decoder
 * Les evenements evdev arrivent par la file 0, un tampon de 8 octets chacun.
 * Ils sont accumules jusqu'au `SYN_REPORT`, qui clot un etat coherent, puis
 * publies sous forme d'un seul `RawEvent` : deplacement relatif, position
 * absolue normalisee sur 0..65535, touche physique ou commande de manette.
 *
 * Sans interruption, comme tout virtio dans ce noyau : la file est relevee a
 * chaque lecture de la file d'entree (`input::RegisterPoller`).
 */

#include <cstdint>

#include "dev/driver.hpp"
#include "dev/virtio/virtio.hpp"
#include "input/raw.hpp"

namespace aura::kernel::dev {

    class VirtioInput final : public DriverInstance {
    public:
        static constexpr const char*       NAME         = "virtio-input";
        static constexpr const char* const COMPATIBLE[] = {"virtio,device12"};
        static constexpr DeviceClass       CLASS        = DeviceClass::Input;

        [[nodiscard]] static DeviceResult<lib::Box<VirtioInput>> Create(Device& device);
        ~VirtioInput() override;

        [[nodiscard]] input::InputSource Source() const { return m_source; }
        [[nodiscard]] const char* Name() const { return m_name; }

        /// Releve la file d'evenements et publie ce qui est complet.
        void Poll();

        /// Public pour `Box::TryMake` ; passer par `Create`.
        explicit VirtioInput(virtio::Transport& transport) : m_transport(&transport) {}

    private:
        struct AxisRange {
            std::int32_t minimum = 0;
            std::int32_t maximum = 0;
        };

        static constexpr std::size_t KEY_BYTES = 96;   // codes 0..0x2FF
        static constexpr std::size_t ABS_COUNT = 0x40;
        static constexpr std::size_t MAX_SLOTS = 10;

        static void PollThunk(void* context);
        void Identify();
        void ReadBits(std::uint8_t select, std::uint8_t subsel, std::uint8_t* bits,
                      std::size_t capacity);
        [[nodiscard]] bool HasKey(std::uint16_t code) const;
        [[nodiscard]] bool HasRel(std::uint16_t code) const;
        [[nodiscard]] bool HasAbs(std::uint16_t code) const;
        [[nodiscard]] bool HasProp(std::uint16_t code) const;
        [[nodiscard]] std::uint16_t Normalize(std::uint16_t axis, std::int32_t value) const;
        void Handle(std::uint16_t type, std::uint16_t code, std::int32_t value);
        void HandleGamepadAxis(std::uint16_t code, std::int32_t value);
        void Flush();

        virtio::Transport* m_transport;

        // Ordre de destruction : l'activation (reinitialisation) d'abord, le
        // DMA en dernier — voir virtio.hpp.
        virtio::DmaAccess           m_dma{};
        memory::DmaBuffer           m_events{};
        lib::Box<virtio::Virtqueue> m_queue{};
        virtio::Activation          m_activation{};

        input::InputSource m_source = input::InputSource::Unknown;
        std::uint8_t m_number = 0;
        char m_name[64]{};
        std::uint8_t m_key_bits[KEY_BYTES]{};
        std::uint8_t m_rel_bits[2]{};
        std::uint8_t m_abs_bits[ABS_COUNT / 8]{};
        std::uint8_t m_prop_bits[4]{};
        AxisRange m_axes[ABS_COUNT]{};

        // Etat accumule jusqu'au prochain SYN_REPORT.
        std::int32_t m_dx = 0;
        std::int32_t m_dy = 0;
        std::int32_t m_wheel = 0;
        std::int32_t m_x = 0;
        std::int32_t m_y = 0;
        std::int32_t m_pressure = 0;
        std::uint8_t m_buttons = 0;
        bool m_touch = false;
        bool m_dirty = false;
        bool m_multitouch = false;
        std::uint8_t m_slot = 0;
        std::int32_t m_tracking[MAX_SLOTS]{};
        std::int32_t m_hat_x = 0;
        std::int32_t m_hat_y = 0;

        memory::Spinlock m_lock;
    };

    using VirtioInputDriver = InstanceDriver<VirtioInput>;

} // namespace aura::kernel::dev
