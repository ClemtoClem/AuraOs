/**
 * @file main.cpp
 * @brief Application Doom d'AuraOS.
 *
 * Le jeu est un moteur C++ natif : il lit directement DOOM1.WAD (incruste dans
 * l'image), affiche le monde par un renderer logiciel en virgule fixe et parle
 * au compositeur par la surface d'application habituelle. Aucune bibliotheque
 * externe n'est necessaire.
 */

#include "app/application.hpp"

#include "lib/text.hpp"
#include "doom/assets.hpp"
#include "doom/game.hpp"
#include "doom/renderer.hpp"
#include "doom/wad.hpp"
#include "gfx/canvas.hpp"
#include "ui/event.hpp"

extern "C" const unsigned char aura_doom_wad_start[];
extern "C" const unsigned char aura_doom_wad_end[];

namespace {

    namespace app = aura::app;
    namespace doom = ::doom;
    namespace gfx = aura::gfx;
    namespace ui = aura::ui;

    // Les gros objets du moteur (WAD, caches d'images, framebuffer 320x200)
    // vivent hors du stockage de session, comme les tampons de la visionneuse
    // multimedia. Une seule instance du jeu tourne a la fois.
    alignas(64) unsigned char g_wad_storage[sizeof(doom::WadFile)]{};
    alignas(64) unsigned char g_assets_storage[sizeof(doom::AssetStore)]{};
    alignas(64) unsigned char g_renderer_storage[sizeof(doom::Renderer)]{};

    doom::WadFile* g_wad = nullptr;
    doom::AssetStore* g_assets = nullptr;
    doom::Renderer* g_renderer = nullptr;

    class DoomApplication final : public app::Application {
    public:
        explicit DoomApplication(app::Context& context) : m_context(context) {
            if (g_wad == nullptr) {
                g_wad = new (g_wad_storage) doom::WadFile();
                g_assets = new (g_assets_storage) doom::AssetStore();
                g_renderer = new (g_renderer_storage) doom::Renderer();
            }
            m_open = g_wad->Open(aura_doom_wad_start,
                                 static_cast<std::size_t>(aura_doom_wad_end -
                                                          aura_doom_wad_start)) &&
                     g_assets->Open(*g_wad) &&
                     g_renderer->Initialise(*g_wad, *g_assets);
            if (m_open) {
                (void)m_game.Initialise(*g_wad, *g_assets, *g_renderer);
            }
        }

        void Draw(gfx::Canvas& canvas) override {
            if (!m_open) {
                canvas.Clear(gfx::Color::Rgb(0x080808));
                canvas.DrawText(32, 60, "DOOM : WAD introuvable", gfx::Color::Rgb(0xE5645B));
                return;
            }
            m_game.Draw(canvas);
        }

        bool OnEvent(const ui::Event& event) override {
            if (event.type == ui::EventType::KeyDown) {
                HandleKey(event, true);
                if (!event.repeat) {
                    HandlePressed(event);
                }
                return true;
            }
            if (event.type == ui::EventType::KeyUp) {
                HandleKey(event, false);
                return true;
            }
            if (event.type == ui::EventType::MouseDown) {
                if ((event.buttons & ui::LEFT) != 0) {
                    m_mouse_fire = true;
                    SyncControls();
                } else if ((event.buttons & ui::RIGHT) != 0) {
                    m_game.PressUse();
                }
                return true;
            }
            if (event.type == ui::EventType::MouseUp) {
                if ((event.buttons & ui::LEFT) == 0) {
                    m_mouse_fire = false;
                    SyncControls();
                }
                return true;
            }
            if (event.type == ui::EventType::Wheel) {
                if (event.wheel > 0) {
                    m_game.NextWeapon();
                } else if (event.wheel < 0) {
                    m_game.NextWeapon();
                }
                return true;
            }
            return false;
        }

        void OnTick(std::uint64_t uptime_ms) override {
            if (!m_open) return;
            m_game.Tick(uptime_ms);
            const doom::Screen screen = m_game.CurrentScreen();
            if (screen != m_last_screen || screen == doom::Screen::Playing ||
                screen == doom::Screen::Dead) {
                m_last_screen = screen;
                m_context.Damage();
            }
            if (m_game.QuitRequested()) {
                m_context.RequestClose();
            }
        }

        void OnResize(std::int32_t, std::int32_t) override { m_context.Damage(); }

    private:
        void HandleKey(const ui::Event& event, bool down) {
            switch (event.key) {
            case static_cast<std::uint32_t>(ui::Key::Z):
            case static_cast<std::uint32_t>(ui::Key::W):
            case static_cast<std::uint32_t>(ui::Key::Up): m_forward = down; break;
            case static_cast<std::uint32_t>(ui::Key::S):
            case static_cast<std::uint32_t>(ui::Key::Down): m_backward = down; break;
            case static_cast<std::uint32_t>(ui::Key::Q):
            case static_cast<std::uint32_t>(ui::Key::A): m_strafe_left = down; break;
            case static_cast<std::uint32_t>(ui::Key::D): m_strafe_right = down; break;
            case static_cast<std::uint32_t>(ui::Key::Left): m_turn_left = down; break;
            case static_cast<std::uint32_t>(ui::Key::Right): m_turn_right = down; break;
            case static_cast<std::uint32_t>(ui::Key::LeftShift):
            case static_cast<std::uint32_t>(ui::Key::RightShift): m_run = down; break;
            case static_cast<std::uint32_t>(ui::Key::LeftCtrl):
            case static_cast<std::uint32_t>(ui::Key::RightCtrl): m_fire = down; break;
            default: return;
            }
            SyncControls();
        }

        void HandlePressed(const ui::Event& event) {
            const bool playing = m_game.CurrentScreen() == doom::Screen::Playing;
            switch (event.key) {
            case static_cast<std::uint32_t>(ui::Key::Escape):
                m_game.PressEscape();
                break;
            case static_cast<std::uint32_t>(ui::Key::Enter):
            case static_cast<std::uint32_t>(ui::Key::KP_Enter):
                if (!playing) m_game.PressEnter();
                break;
            case static_cast<std::uint32_t>(ui::Key::Up):
                if (!playing) m_game.MenuUp();
                break;
            case static_cast<std::uint32_t>(ui::Key::Down):
                if (!playing) m_game.MenuDown();
                break;
            case static_cast<std::uint32_t>(ui::Key::Left):
                if (!playing) m_game.CycleDifficulty(-1);
                break;
            case static_cast<std::uint32_t>(ui::Key::Right):
                if (!playing) m_game.CycleDifficulty(1);
                break;
            case static_cast<std::uint32_t>(ui::Key::Tab):
                m_game.ToggleAutomap();
                break;
            case static_cast<std::uint32_t>(ui::Key::Space):
                if (playing) m_game.PressUse();
                break;
            case static_cast<std::uint32_t>(ui::Key::Num1):
                m_game.SelectWeapon(doom::Weapon::Fist);
                break;
            case static_cast<std::uint32_t>(ui::Key::Num2):
                m_game.SelectWeapon(doom::Weapon::Pistol);
                break;
            case static_cast<std::uint32_t>(ui::Key::Num3):
                m_game.SelectWeapon(doom::Weapon::Shotgun);
                break;
            case static_cast<std::uint32_t>(ui::Key::Num4):
                m_game.SelectWeapon(doom::Weapon::Chaingun);
                break;
            case static_cast<std::uint32_t>(ui::Key::Num5):
                m_game.SelectWeapon(doom::Weapon::RocketLauncher);
                break;
            case static_cast<std::uint32_t>(ui::Key::Num6):
                m_game.SelectWeapon(doom::Weapon::Chainsaw);
                break;
            case static_cast<std::uint32_t>(ui::Key::X):
                m_game.NextWeapon();
                break;
            default:
                break;
            }
            m_context.Damage();
        }

        void SyncControls() {
            doom::Controls controls{};
            controls.forward = m_forward;
            controls.backward = m_backward;
            controls.strafe_left = m_strafe_left;
            controls.strafe_right = m_strafe_right;
            controls.turn_left = m_turn_left;
            controls.turn_right = m_turn_right;
            controls.run = m_run;
            controls.fire = m_fire || m_mouse_fire;
            m_game.SetControls(controls);
        }

        app::Context& m_context;
        doom::Game m_game{};
        bool m_open = false;
        bool m_forward = false;
        bool m_backward = false;
        bool m_strafe_left = false;
        bool m_strafe_right = false;
        bool m_turn_left = false;
        bool m_turn_right = false;
        bool m_run = false;
        bool m_fire = false;
        bool m_mouse_fire = false;
        doom::Screen m_last_screen = doom::Screen::Title;
    };

} // namespace

AURA_APPLICATION(doom, "Doom", "Moteur Doom natif C++ avec WAD shareware",
                 "wad", DoomApplication);
