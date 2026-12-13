#pragma once

/**
 * @file application.hpp
 * @brief Registre, lancement et boucle commune des applications integrees.
 *
 * Une application est un programme userland independant, compile par son
 * propre Makefile. Son descripteur est depose en section `user_apps`, comme les
 * tests en `ktests`, et ne contient que des chaines statiques et un pointeur
 * d'entree : aucun constructeur statique n'est necessaire.
 *
 * ## Sessions
 * Chaque lancement recoit une session : un contexte, une zone de stockage pour
 * l'objet application (plusieurs instances d'une meme application coexistent
 * donc sans se marcher dessus) et une surface de composition prise dans un
 * reservoir commun. La surface suit la taille de la fenetre : agrandir une
 * fenetre reserve une surface plus grande, la memoire n'est jamais figee par
 * la taille maximale d'un ecran.
 *
 * ## Boucle
 * `Run` traite tout ce qui est commun : evenements d'entree, redimensionnement
 * annonce par le compositeur, fermeture, changement de parametres (theme),
 * redessin differe et signalement des zones modifiees. Une application ne
 * redefinit que ce qui lui est propre.
 */

#include <cstddef>
#include <cstdint>
#include <new>

#include "config/settings.hpp"
#include "lib/text.hpp"
#include "gfx/canvas.hpp"
#include "proc/message.hpp"
#include "ui/event.hpp"

namespace aura::app {

    /// Nombre maximal d'applications simultanees ; le bureau reserve autant
    /// de fenetres.
    inline constexpr std::size_t MAX_SESSIONS = 8;
    /// Place reservee a l'objet application de chaque session.
    inline constexpr std::size_t APP_STORAGE = 192 * 1024;
    /// Largeur sous laquelle une application passe en disposition mobile.
    inline constexpr std::int32_t COMPACT_WIDTH = 640;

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
        Context(const Descriptor& descriptor, std::uint32_t* pixels, std::size_t capacity,
                std::int32_t width, std::int32_t height, std::int32_t slot,
                aura::kernel::proc::Pid display, aura::kernel::lib::StringView argument, void* storage);

        [[nodiscard]] const Descriptor& GetDescriptor() const { return m_descriptor; }
        [[nodiscard]] gfx::Canvas& Canvas() { return m_canvas; }
        [[nodiscard]] std::int32_t Width() const { return m_width; }
        [[nodiscard]] std::int32_t Height() const { return m_height; }
        /// Vrai si la zone cliente est etroite : disposition mobile.
        [[nodiscard]] bool Compact() const { return m_width < COMPACT_WIDTH; }
        [[nodiscard]] std::int32_t Slot() const { return m_slot; }
        [[nodiscard]] aura::kernel::proc::Pid Display() const { return m_display; }
        [[nodiscard]] aura::kernel::lib::StringView Argument() const { return m_argument.View(); }
        [[nodiscard]] aura::kernel::proc::Pid Pid() const;
        /// Zone de `APP_STORAGE` octets reservee a l'objet application.
        [[nodiscard]] void* Storage() const { return m_storage; }
        /// Surface courante et sa capacite en pixels (reservoir partage).
        [[nodiscard]] std::uint32_t* Surface() const { return m_pixels; }
        [[nodiscard]] std::size_t SurfaceCapacity() const { return m_capacity; }

        void SetArgument(aura::kernel::lib::StringView argument) { m_argument.Assign(argument); }
        void RequestClose();

        /// Ajuste la surface a la zone cliente annoncee par le compositeur,
        /// en reservant une surface plus grande si necessaire.
        void Resize(std::int32_t width, std::int32_t height);

        bool SendDisplay(const aura::kernel::proc::Message& message);
        bool SendShell(const aura::kernel::proc::Message& message);
        bool SendTo(aura::kernel::proc::Pid pid, const aura::kernel::proc::Message& message);

        /// Signale que la surface a change. Le dessin et l'envoi de
        /// `AppDamage` sont differes a la fin du tour de boucle, pour que le
        /// compositeur ne lise jamais une surface a moitie mise a jour.
        void Damage() { m_damage_pending = true; }
        [[nodiscard]] bool NeedsRedraw() const { return m_damage_pending; }

        /// Encadre un dessin par le compteur de sequence : le compositeur peut
        /// ainsi detecter une surface en cours de mise a jour.
        void BeginDraw() { __atomic_fetch_add(&m_draw_sequence, 1, __ATOMIC_ACQ_REL); }
        void EndDraw() { __atomic_fetch_add(&m_draw_sequence, 1, __ATOMIC_RELEASE); }
        [[nodiscard]] const std::uint32_t* DrawSequence() const { return &m_draw_sequence; }

        /// Envoie `AppDamage` si un redessin a ete demande, puis efface le drapeau.
        void FlushDamage();

        /// Ouvre (ou met a jour) la fenetre correspondant a la surface.
        bool OpenWindow(aura::kernel::lib::StringView title);

    private:
        const Descriptor& m_descriptor;
        gfx::Canvas m_canvas;
        std::uint32_t* m_pixels;
        std::size_t m_capacity;
        std::int32_t m_width;
        std::int32_t m_height;
        std::int32_t m_slot;
        aura::kernel::proc::Pid m_display;
        void* m_storage;
        aura::kernel::lib::BasicText<96> m_title{};
        aura::kernel::lib::BasicText<128> m_argument{};
        bool m_damage_pending = true;
        std::uint32_t m_draw_sequence = 0;
    };

    /// Enregistrement par section.
#define APP_REGISTER(descriptor_)                                                     \
    extern "C" const ::aura::app::Descriptor aura_app_descriptor_##descriptor_        \
        [[gnu::used, gnu::section("user_apps"), gnu::aligned(8)]]

    std::size_t Count();
    [[nodiscard]] const Descriptor* At(std::size_t index);
    [[nodiscard]] const Descriptor* Find(aura::kernel::lib::StringView id);
    /// Descripteur de l'application qui tourne sous `pid`, s'il y en a une.
    [[nodiscard]] const Descriptor* DescriptorOf(aura::kernel::proc::Pid pid);

    /// Lance une application par identifiant. `argument` peut etre vide.
    [[nodiscard]] bool Launch(aura::kernel::lib::StringView id, aura::kernel::lib::StringView argument,
                              aura::kernel::proc::Pid& pid, aura::kernel::lib::Text& error);

    /// Premiere application associee a l'extension de `path`, et leur nombre.
    [[nodiscard]] const Descriptor* CandidatesFor(aura::kernel::lib::StringView path,
                                                  const Descriptor*& first,
                                                  std::size_t& count);

    /// Libere les sessions dont le processus a disparu sans passer par
    /// `Release`. Sans ce balayage, une application qui echoue avant
    /// `AppOpen` immobiliserait sa surface jusqu'au redemarrage.
    void ReapSessions();

    /// Libere la session d'une application terminee.
    void Release(aura::kernel::proc::Pid pid);

    /// Base des applications. Seuls `Draw` et `OnEvent` sont obligatoires.
    class Application {
    public:
        virtual ~Application() = default;
        /// Appele une fois, apres la construction, avant la premiere image.
        virtual void OnStart() {}
        virtual void Draw(gfx::Canvas& canvas) = 0;
        virtual bool OnEvent(const ui::Event& event) = 0;
        /// La zone cliente a change de taille (deja appliquee au contexte).
        virtual void OnResize(std::int32_t width, std::int32_t height) {
            (void)width;
            (void)height;
        }
        /// Les parametres systeme ont change (theme, disposition...).
        virtual void OnSettingsChanged(const config::SystemSettings& settings) {
            (void)settings;
        }
        /// Messages propres a l'application (reponses du shell...).
        virtual void OnMessage(const aura::kernel::proc::Message& message) { (void)message; }
        virtual void OnTick(std::uint64_t uptime_ms) { (void)uptime_ms; }
    };

    void Run(Context& context, Application& application);

    /// Construit l'application dans le stockage de sa session et la fait tourner.
    template <typename T>
    void RunApplication(Context& context) {
        static_assert(sizeof(T) <= APP_STORAGE,
                      "l'application depasse APP_STORAGE : reduire ses tampons");
        static_assert(alignof(T) <= 64, "alignement d'application non pris en charge");
        T* application = new (context.Storage()) T(context);
        Run(context, *application);
        application->~T();
    }

    /// Declare et enregistre une application en une ligne :
    ///   AURA_APPLICATION(calculator, "Calculatrice", "...", "", CalculatorApp);
#define AURA_APPLICATION(id_, name_, description_, extensions_, Class_)               \
    namespace {                                                                       \
        void aura_app_entry_##id_(::aura::app::Context& context) {                    \
            ::aura::app::RunApplication<Class_>(context);                             \
        }                                                                             \
    }                                                                                 \
    APP_REGISTER(id_) = {#id_, name_, description_, extensions_, &aura_app_entry_##id_}

} /* namespace aura::app */
