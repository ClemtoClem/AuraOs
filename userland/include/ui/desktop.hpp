#pragma once

/**
 * @file desktop.hpp
 * @brief Compositeur : bureau, fenetres, barre des taches et curseur.
 *
 * ## Un arbre de widgets, un seul tampon
 * Le bureau dessine d'abord le fond, puis les fenetres de bas en haut, puis les
 * barres systeme, puis le curseur. Chaque fenetre delegue son contenu a un
 * widget. Le resultat est un tampon XRGB que le service d'affichage presente en
 * un appel : aucun widget ne connait le framebuffer materiel.
 *
 * ## Evenements
 * La souris est routee vers la fenetre la plus haute sous le curseur ; le
 * clavier va a la fenetre qui a le focus. Le deplacement d'une fenetre ne
 * reveille que son propre rectangle — le reste du bureau n'est pas recalcule.
 */

#include <cstdint>

#include "core/text.hpp"
#include "gfx/canvas.hpp"
#include "ui/builder.hpp"
#include "ui/theme.hpp"
#include "ui/widget.hpp"

namespace aura::ui {

    class Window final : public Widget {
    public:
        using CloseCallback = void (*)(void* context, Window& window);

        Window();
        explicit Window(core::StringView title);

        void SetTitle(core::StringView title) { m_title.Assign(title); }
        [[nodiscard]] core::StringView Title() const { return m_title.View(); }
        void SetContent(Widget& content) { m_content = &content; }
        [[nodiscard]] Widget* Content() const { return m_content; }
        void SetCloseCallback(CloseCallback callback, void* context) {
            m_close_callback = callback;
            m_close_context = context;
        }

        void Arrange(gfx::Rect<std::int32_t> bounds) override;
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;

        void MoveTo(gfx::Point<std::int32_t> position);
        void SetFocus(bool focused) override;
        void SetFocusedWindow(bool focused) { m_active = focused; }
        [[nodiscard]] bool IsActive() const { return m_active; }
        [[nodiscard]] gfx::Rect<std::int32_t> ContentBounds() const;

        static constexpr std::int32_t CLOSE_SIZE = 18;

        class Builder : public ::aura::ui::Builder {
        public:
            Builder(Window& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme), m_self(widget) {}
            Builder& Title(core::StringView title) {
                m_self.SetTitle(title);
                return *this;
            }
            Builder& Content(Widget& content) {
                m_self.SetContent(content);
                return *this;
            }
            Builder& Close(Window::CloseCallback callback, void* context) {
                m_self.SetCloseCallback(callback, context);
                return *this;
            }
        private:
            Window& m_self;
        };

    private:
        [[nodiscard]] gfx::Rect<std::int32_t> TitleBounds() const;
        [[nodiscard]] gfx::Rect<std::int32_t> CloseBounds() const;

        core::BasicText<96> m_title{};
        Widget* m_content = nullptr;
        CloseCallback m_close_callback = nullptr;
        void* m_close_context = nullptr;
        bool m_active = false;
        bool m_dragging = false;
        bool m_hover_close = false;
        bool m_pressed_close = false;
        gfx::Point<std::int32_t> m_drag_offset{};
    };

    class Desktop {
    public:
        static constexpr std::size_t MAX_WINDOWS = 8;

        explicit Desktop(const Theme& theme = Theme::Dark()) : m_theme(theme) {}

        /// Prepare le bureau pour un canevas. Ne possede ni le canevas ni les widgets.
        void Initialise(gfx::Canvas& canvas);

        Window* AddWindow(Window& window);
        void CloseWindow(Window& window);
        void Focus(Window& window);
        [[nodiscard]] Window* Focused() const { return m_focused; }

        void SetLauncherWindow(Window& window) { m_launcher = &window; }

        void SetClock(core::StringView clock) { m_clock.Assign(clock); }
        void SetUptime(core::StringView uptime) { m_uptime.Assign(uptime); }
        void SetMemory(core::StringView memory) { m_memory.Assign(memory); }
        void SetProcessCount(std::uint32_t count) { m_processes = count; }
        void SetDeviceCount(std::uint32_t count) { m_devices = count; }
        void SetNotification(core::StringView text) { m_notification.Assign(text); }
        [[nodiscard]] const Theme& GetTheme() const { return m_theme; }
        void SetTheme(const Theme& theme) { m_theme = theme; }

        void Draw();
        bool Handle(const Event& event);

        [[nodiscard]] gfx::Point<std::int32_t> Cursor() const { return m_cursor; }
        void SetCursor(gfx::Point<std::int32_t> point) { m_cursor = point; }

    private:
        void DrawBackground();
        void DrawStatus();
        void DrawTopBar();
        void DrawTaskbar();
        void DrawCursor();
        [[nodiscard]] Window* WindowAt(gfx::Point<std::int32_t> point) const;
        [[nodiscard]] std::size_t TaskbarVisibleCount() const;
        [[nodiscard]] gfx::Rect<std::int32_t> TaskbarTileRect(
            std::size_t slot, std::size_t count) const;
        void Raise(std::size_t index);

        gfx::Canvas* m_canvas = nullptr;
        Theme m_theme{};
        Window* m_windows[MAX_WINDOWS]{};
        std::size_t m_count = 0;
        Window* m_focused = nullptr;
        Window* m_launcher = nullptr;

        core::BasicText<24> m_clock{"--:--"};
        core::BasicText<48> m_uptime{"uptime -"};
        core::BasicText<48> m_memory{"memoire -"};
        core::BasicText<100> m_notification{};
        std::uint32_t m_processes = 0;
        std::uint32_t m_devices = 0;

        gfx::Point<std::int32_t> m_cursor{400, 300};
        bool m_cursor_visible = true;
    };

} /* namespace aura::ui */
