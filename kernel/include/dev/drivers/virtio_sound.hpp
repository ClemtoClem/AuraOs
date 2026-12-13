#pragma once

/**
 * @brief Contrôleur audio paravirtualisé virtio-sound (virtio 1.2, §5.14).
 *
 * Le périphérique transporte des périodes PCM par la file `tx`, les commandes
 * de contrôle (capacités, paramètres, départ, arrêt) par la file `control`.
 * Chaque tampon `tx` commence par un en-tête `virtio_snd_pcm_xfer` et se
 * termine par un `virtio_snd_pcm_status` que le périphérique remplit.
 *
 * Le pilote publie un backend à la façade `audio::Play` ; il ne gère qu'un
 * flux de sortie stéréo 16 bits à 48 kHz, comme les contrôleurs physiques.
 */

#include "dev/driver.hpp"
#include "dev/virtio/virtio.hpp"
#include "fs/devfs.hpp"

#include <cstdint>

namespace aura::kernel::dev {

    class VirtioSound final : public DriverInstance {
    public:
        static constexpr const char*       NAME         = "virtio-sound";
        static constexpr const char* const COMPATIBLE[] = {"virtio,device19"};
        static constexpr DeviceClass       CLASS        = DeviceClass::Audio;

        [[nodiscard]] static DeviceResult<lib::Box<VirtioSound>> Create(Device& device);
        ~VirtioSound() override;

        /// Joue un bloc stéréo 16 bits.
        [[nodiscard]] bool Play(const std::int16_t* pcm, std::uint32_t frames);
        /// Arrête le flux courant.
        void Stop();
        /// Le contrôleur paravirtualisé n'expose pas de volume sans contrôles.
        [[nodiscard]] bool SetVolume(std::uint32_t percent);

        explicit VirtioSound(virtio::Transport& transport) : m_transport(&transport) {}

    private:
        static constexpr std::uint32_t SAMPLE_RATE = 48'000;
        static constexpr std::uint32_t PCM_BYTES   = 256u * 1024u;
        static constexpr std::uint32_t PERIOD_BYTES = 8192;

        [[nodiscard]] bool SendControl(const void* request, std::uint32_t request_bytes,
                                       std::uint32_t response_bytes);
        [[nodiscard]] bool ConfigureStream();

        virtio::Transport*           m_transport;
        virtio::DmaAccess            m_dma{};
        memory::DmaBuffer            m_control{};
        memory::DmaBuffer            m_pcm{};
        memory::DmaBuffer            m_status{};
        lib::Box<virtio::Virtqueue>  m_control_queue{};
        lib::Box<virtio::Virtqueue>  m_tx_queue{};
        virtio::Activation           m_activation{};

        std::uint32_t m_stream = 0;
        std::uint32_t m_streams = 0;
        bool          m_started = false;
        bool          m_ready = false;
    };

    using VirtioSoundDriver = InstanceDriver<VirtioSound>;

} // namespace aura::kernel::dev
