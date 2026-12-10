#pragma once

/**
 * @file application.hpp
 * @brief Registre et lancement des applications integrees.
 *
 * Une application est un programme userland independant, compile par son
 * propre Makefile. Son descripteur est depose en section `user_apps`, comme les
 * tests en `ktests`, et ne contient que des chaines statiques et un pointeur
 * d'entree : aucun constructeur statique n'est necessaire.
 *
 * L'application recoit une surface de composition et un contexte de session.
 * Elle dessine dans cette surface, recoit les evenements de la fenetre par
 * boite aux lettres et demande sa presentation par `AppDamage`.
 */

#include <cstddef>
#include <cstdint>

#include "core/text.hpp"
#include "gfx/canvas.hpp"
#include "proc/message.hpp"
#include "ui/event.hpp"

namespace aura::app {

    /// Nombre maximal d'applications simultanees. Le compositeur et le bureau
    /// reservent le meme nombre de fenetres : les trois tables doivent rester
    /// alignees, d'ou une constante unique.
    inline constexpr std::size_t MAX_SESSIONS = 8;

    struct Descriptor {
        char id[32]{};
        char name[48]{};
        char description[96]{};
        char extensions[96]{};  ///< Liste separee par des virgules.
        void (*entry)(class Context&) = nullptr;
    };

    /// Contexte transmis au thread de l'application.
    class Context {
    public:
        Context(const Descriptor& descriptor, std::uint32_t* pixels, std::int32_t width,
                std::int32_t height, std::int32_t slot, kernel::proc::Pid display,
                core::StringView argument);

        [[nodiscard]] const Descriptor& GetDescriptor() const { return m_descriptor; }
        [[nodiscard]] gfx::Canvas& Canvas() { return m_canvas; }
        [[nodiscard]] std::int32_t Width() const { return m_width; }
        [[nodiscard]] std::int32_t Height() const { return m_height; }
        [[nodiscard]] std::int32_t Slot() const { return m_slot; }
        [[nodiscard]] kernel::proc::Pid Display() const { return m_display; }
        [[nodiscard]] core::StringView Argument() const { return m_argument.View(); }
        [[nodiscard]] kernel::proc::Pid Pid() const;

        void SetArgument(core::StringView argument) { m_argument.Assign(argument); }
        void RequestClose();

        /// Ajuste la surface a la zone cliente annoncee par le compositeur.
        /// Sans changement, aucun message n'est envoye.
        void Resize(std::int32_t width, std::int32_t height);

        bool SendDisplay(const kernel::proc::Message& message);
        bool SendShell(const kernel::proc::Message& message);
        bool SendTo(kernel::proc::Pid pid, const kernel::proc::Message& message);

        /// Signale que la surface a change. Le dessin et l'envoi de
        /// `AppDamage` sont differes a la fin du tour de boucle, pour que le
        /// compositeur ne lise jamais une surface a moitie mise a jour.
        void Damage();

        /// Signale qu'un redessin est en attente...
        [[nodiscard]] bool NeedsRedraw() const { return m_damage_pending; }

        /// Encadre un dessin par le compteur de sequence : le compositeur peut
        /// ainsi detecter une surface en cours de mise a jour.
        void BeginDraw() {
            __atomic_fetch_add(&m_draw_sequence, 1, __ATOMIC_ACQ_REL);
        }
        void EndDraw() {
            __atomic_fetch_add(&m_draw_sequence, 1, __ATOMIC_RELEASE);
        }
        [[nodiscard]] const std::uint32_t* DrawSequence() const {
            return &m_draw_sequence;
        }

        /// Envoie `AppDamage` si un redessin a ete demande, puis efface le
        /// drapeau. A appeler apres `Application::Draw`.
        void FlushDamage();

        /// Ouvre la fenetre correspondant a la surface.
        bool OpenWindow(core::StringView title);

    private:
        const Descriptor& m_descriptor;
        gfx::Canvas m_canvas;
        std::int32_t m_width;
        std::int32_t m_height;
        std::int32_t m_capacity_width;
        std::int32_t m_capacity_height;
        std::int32_t m_slot;
        kernel::proc::Pid m_display;
        core::BasicText<96> m_title{};
        core::BasicText<128> m_argument{};
        bool m_damage_pending = true;
        std::uint32_t m_draw_sequence = 0;
    };

    /// Enregistrement par section.
#define APP_REGISTER(descriptor_)                                                     \
    extern "C" const ::aura::app::Descriptor aura_app_descriptor_##descriptor_        \
        [[gnu::used, gnu::section("user_apps"), gnu::aligned(8)]]

    /// Nombre d'applications enregistrees.
    std::size_t Count();
    [[nodiscard]] const Descriptor* At(std::size_t index);
    [[nodiscard]] const Descriptor* Find(core::StringView id);

    /// Lance une application par identifiant. `argument` peut etre vide.
    [[nodiscard]] bool Launch(core::StringView id, core::StringView argument,
                              kernel::proc::Pid& pid, core::Text& error);

    /// Lance la premiere application associee a une extension de fichier.
    [[nodiscard]] const Descriptor* CandidatesFor(core::StringView path,
                                                  const Descriptor*& first,
                                                  std::size_t& count);

    /// Libere la session d'une application terminee.
    /// Libere les applications dont le processus a disparu sans passer par
    /// `Release`. Sans ce balayage, une application qui echoue avant
    /// `AppOpen` immobiliserait une surface jusqu'au redemarrage.
    void ReapSessions();

    void Release(kernel::proc::Pid pid);

    /// Boucle commune : ouvre la fenetre, traite les entrees, dessine.
    class Application {
    public:
        virtual ~Application() = default;
        virtual void Draw(gfx::Canvas& canvas) = 0;
        virtual bool OnEvent(const ui::Event& event) = 0;
        virtual void OnMessage(const kernel::proc::Message& message) {
            (void)message;
        }
        virtual void OnTick(std::uint64_t uptime_ms) { (void)uptime_ms; }
    };

    void Run(Context& context, Application& application);

} /* namespace aura::app */
