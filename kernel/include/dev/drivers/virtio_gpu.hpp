#pragma once

/**
 * @file virtio_gpu.hpp
 * @brief Pilote virtio-gpu en 2D (virtio 1.2, §5.7) : un affichage qui suit la
 *        taille de la fenetre de l'hote.
 *
 * ## Pourquoi
 * Le framebuffer du chargeur a une resolution figee au demarrage, et la carte
 * VGA de QEMU ne dit jamais au systeme invite que la fenetre a change de taille.
 * virtio-gpu, lui, annonce la taille preferee de chaque sortie et previent par
 * un evenement de configuration quand elle change : le systeme peut alors
 * adopter exactement la taille de la fenetre, et l'interface s'y redispose.
 *
 * ## Fonctionnement
 * - `GET_DISPLAY_INFO` donne la taille de la sortie 0 ;
 * - une ressource 2D XRGB8888 est creee a cette taille, adossee a une surface
 *   physiquement contigue, puis affectee a la sortie (`SET_SCANOUT`) ;
 * - la surface est confiee au `gfx::Framebuffer` (`Adopt`) : tout ce qui y est
 *   presente est ensuite recopie vers l'hote par rectangle
 *   (`TRANSFER_TO_HOST_2D` puis `RESOURCE_FLUSH`) ;
 * - `VIRTIO_GPU_EVENT_DISPLAY` dans la configuration signale un nouveau
 *   format : une nouvelle ressource remplace l'ancienne.
 *
 * ## Plusieurs sorties
 * Chaque sortie (`scanout`) est une sortie KMS `Virtual-N`. Leur etat
 * (connectee, taille preferee, EDID) est expose par le registre
 * `gfx::Outputs` ; la configuration demandee par le serveur d'affichage cree
 * une ressource unique couvrant toutes les sorties actives (cote a cote en mode
 * etendu, superposees en miroir) et affecte a chacune son rectangle.
 *
 * La surface est une reserve statique de l'image noyau, physiquement contigue
 * par construction (l'image est chargee d'un seul tenant et projetee a
 * l'identite). Les tailles plus grandes que la reserve sont reduites en
 * conservant le rapport d'aspect ; l'hote agrandit alors l'image.
 */

#include <cstdint>

#include "dev/driver.hpp"
#include "dev/virtio/virtio.hpp"
#include "gfx/output.hpp"

namespace aura::kernel::dev {

    class VirtioGpu final : public DriverInstance, public gfx::OutputController {
    public:
        static constexpr const char*       NAME         = "virtio-gpu";
        static constexpr const char* const COMPATIBLE[] = {"virtio,device10"};
        static constexpr DeviceClass       CLASS        = DeviceClass::Display;

        /// Capacite de la surface : 1920x1200 en XRGB8888 (9 Mio).
        static constexpr std::uint32_t MAX_PIXELS = 1920u * 1200u;
        static constexpr std::uint32_t DEFAULT_WIDTH = 1280;
        static constexpr std::uint32_t DEFAULT_HEIGHT = 800;

        [[nodiscard]] static DeviceResult<lib::Box<VirtioGpu>> Create(Device& device);
        ~VirtioGpu() override;

        // --- gfx::OutputController ---
        [[nodiscard]] std::size_t OutputCount() const override { return m_scanouts; }
        [[nodiscard]] gfx::ConnectorType Type(std::size_t) const override {
            return gfx::ConnectorType::Virtual;
        }
        void Describe(std::size_t index, gfx::OutputInfo& info) override;
        [[nodiscard]] bool Configure(const gfx::OutputRequest* requests, std::size_t count) override;

        /// Public pour `Box::TryMake` ; passer par `Create`.
        explicit VirtioGpu(virtio::Transport& transport) : m_transport(&transport) {}

    private:
        static constexpr std::size_t MAX_SCANOUTS = 4;

        struct Scanout {
            bool connected = false;
            std::uint32_t preferred_width = 0;
            std::uint32_t preferred_height = 0;
            gfx::EdidInfo edid{};
            // Etat applique.
            bool enabled = false;
            gfx::VideoMode mode{};
            std::int32_t x = 0;
            std::int32_t y = 0;
            gfx::Rotation rotation = gfx::Rotation::Normal;
        };

        [[nodiscard]] bool Command(const void* request, std::uint32_t request_size,
                                   std::uint32_t response_size, std::uint32_t expected);
        [[nodiscard]] bool QueryDisplays();
        void ReadEdid(std::size_t index);
        [[nodiscard]] bool Apply(const gfx::OutputRequest* requests, std::size_t count);
        [[nodiscard]] bool SetupScanout(std::uint32_t width, std::uint32_t height);
        void FlushRect(std::uint32_t x, std::uint32_t y, std::uint32_t width, std::uint32_t height);
        /// Rattache une sortie a une ressource, tout de suite ou au prochain vidage.
        void QueueScanout(std::size_t output, std::uint32_t x, std::uint32_t y, std::uint32_t width,
                          std::uint32_t height, std::uint32_t resource);
        /// Envoie les rattachements en attente et libere l'ancienne ressource.
        void CommitScanouts();
        void Poll();

        static void FlushThunk(void* context, std::uint32_t x, std::uint32_t y,
                               std::uint32_t width, std::uint32_t height);
        static void PollThunk(void* context);
        static bool ResizeThunk(void* context, std::uint32_t width, std::uint32_t height);

        virtio::Transport* m_transport;

        virtio::DmaAccess           m_dma{};
        memory::DmaBuffer           m_request{};
        memory::DmaBuffer           m_response{};
        lib::Box<virtio::Virtqueue> m_control{};
        virtio::Activation          m_activation{};

        Scanout m_outputs[MAX_SCANOUTS]{};
        std::size_t m_scanouts = 1;
        bool m_edid = false;
        bool m_registered = false;
        std::uint32_t m_resource = 0;
        std::uint32_t m_next_resource = 1;
        std::uint32_t m_width = 0;
        std::uint32_t m_height = 0;
        bool m_failed = false;

        /// Bascule differee, comme un echange de pages : apres un changement de
        /// taille, les sorties restent sur l'ancienne ressource (l'image deja
        /// affichee) jusqu'au premier vidage de la nouvelle, qui contient alors
        /// une image complete. Sans cela, la nouvelle ressource, vide, s'affiche
        /// en noir jusqu'a ce que le compositeur ait redessine.
        struct PendingScanout {
            bool queued = false;
            std::uint32_t x = 0;
            std::uint32_t y = 0;
            std::uint32_t width = 0;
            std::uint32_t height = 0;
            std::uint32_t resource = 0;
        };
        PendingScanout m_pending[MAX_SCANOUTS]{};
        bool m_switch_pending = false;
        std::uint32_t m_retired = 0;  ///< ressource encore affichee, a liberer a la bascule

        memory::Spinlock m_lock;
    };

    using VirtioGpuDriver = InstanceDriver<VirtioGpu>;

} // namespace aura::kernel::dev
