#pragma once

/**
 * @file desktop.hpp
 * @brief Gestionnaire de fenetres : bureau, fenetres, barre des taches (dock),
 *        menu Demarrer et curseur.
 *
 * ## Un arbre de widgets, un seul tampon
 * Le bureau dessine d'abord le fond d'ecran (mis en cache), puis les fenetres
 * de bas en haut, puis la barre des taches, le menu et le curseur. Chaque
 * fenetre delegue son contenu a un widget. Le resultat est un tampon XRGB que
 * le service d'affichage presente : aucun widget ne connait le framebuffer.
 *
 * ## Composition par zones
 * Le bureau tient lui-meme la liste des zones modifiees (`gfx::Damage`) :
 * bouger la souris n'invalide que l'ancien et le nouveau rectangle du curseur,
 * deplacer une fenetre que son ancien et son nouveau cadre. `Compose` ne
 * redessine que ces zones et les rend a l'appelant, qui ne presente qu'elles.
 *
 * ## Comportement
 * - Barre des taches centree : bouton Demarrer, applications epinglees avec
 *   indicateur d'execution, zone de notification (memoire, horloge, date).
 * - Fenetres : deplacement, redimensionnement par les bords, reduction,
 *   agrandissement (double-clic sur la barre de titre), ancrage par glisser
 *   contre un bord (haut : plein ecran ; gauche/droite : moitie).
 * - Clavier : Super ouvre le menu, Alt+Tab change de fenetre, Alt+F4 ferme,
 *   Super+fleches agrandit, reduit ou ancre, Ctrl+Alt+T ouvre un terminal.
 * - Mode tablette (ecran etroit ou portrait) : fenetres plein ecran.
 */

#include <cstddef>
#include <cstdint>

#include "lib/text.hpp"
#include "gfx/canvas.hpp"
#include "ui/builder.hpp"
#include "ui/theme.hpp"
#include "ui/widget.hpp"

namespace aura::ui {

    class Window final : public Widget {
    public:
        using CloseCallback = void (*)(void* context, Window& window);

        /// Parties d'une fenetre, du point de vue de la souris.
        enum class Part : std::uint8_t {
            None, Client, Caption, Minimize, Maximize, Close,
            ResizeLeft, ResizeRight, ResizeTop, ResizeBottom,
            ResizeTopLeft, ResizeTopRight, ResizeBottomLeft, ResizeBottomRight,
        };

        static constexpr std::int32_t TITLE_HEIGHT = 34;
        static constexpr std::int32_t BUTTON_WIDTH = 46;
        static constexpr std::int32_t RADIUS = 8;
        static constexpr std::int32_t RESIZE_MARGIN = 6;
        static constexpr std::int32_t SHADOW = 18;
        static constexpr std::int32_t MIN_WIDTH = 260;
        static constexpr std::int32_t MIN_HEIGHT = 170;

        Window();
        explicit Window(aura::kernel::lib::StringView title);

        void SetTitle(aura::kernel::lib::StringView title) { m_title.Assign(title); }
        [[nodiscard]] aura::kernel::lib::StringView Title() const { return m_title.View(); }
        void SetAppId(aura::kernel::lib::StringView id) { m_app_id.Assign(id); }
        [[nodiscard]] aura::kernel::lib::StringView AppId() const { return m_app_id.View(); }
        void SetContent(Widget& content) { m_content = &content; }
        [[nodiscard]] Widget* Content() const { return m_content; }
        void SetCloseCallback(CloseCallback callback, void* context) {
            m_close_callback = callback;
            m_close_context = context;
        }
        /// Demande la fermeture : la fenetre ne disparait que si le
        /// proprietaire le decide dans son rappel.
        void RequestClose();

        void Arrange(gfx::Rect<std::int32_t> bounds) override;
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        /// Ne transmet que les evenements du contenu ; le cadre est gere par
        /// le bureau.
        bool OnEvent(const Event& event) override;

        void MoveTo(gfx::Point<std::int32_t> position);
        void SetFocus(bool focused) override;
        void SetFocusedWindow(bool focused) { m_active = focused; }
        [[nodiscard]] bool IsActive() const { return m_active; }

        [[nodiscard]] gfx::Rect<std::int32_t> ContentBounds() const;
        [[nodiscard]] gfx::Rect<std::int32_t> TitleBounds() const;
        /// Cadre complet, ombre comprise : la zone a invalider.
        [[nodiscard]] gfx::Rect<std::int32_t> FrameBounds() const;
        [[nodiscard]] gfx::Rect<std::int32_t> PartBounds(Part part) const;
        [[nodiscard]] Part HitTest(gfx::Point<std::int32_t> point, bool resizable) const;

        // --- Etats geres par le bureau ---
        [[nodiscard]] bool Minimized() const { return m_minimized; }
        [[nodiscard]] bool Maximized() const { return m_maximized; }
        [[nodiscard]] bool Snapped() const { return m_snapped; }
        void SetMinimized(bool minimized) { m_minimized = minimized; }
        /// Agrandit dans `area` en memorisant la geometrie a restaurer.
        void Maximize(gfx::Rect<std::int32_t> area);
        /// Ancre (moitie d'ecran) en memorisant la geometrie a restaurer.
        void Snap(gfx::Rect<std::int32_t> area);
        /// Revient a la geometrie flottante memorisee.
        void Restore();
        [[nodiscard]] gfx::Rect<std::int32_t> RestoreBounds() const { return m_restore; }
        void SetHot(Part hot, Part pressed) { m_hot = hot; m_pressed = pressed; }
        [[nodiscard]] Part Hot() const { return m_hot; }
        [[nodiscard]] Part Pressed() const { return m_pressed; }
        void SetShowMaximize(bool show) { m_show_maximize = show; }

        class Builder : public ::aura::ui::Builder {
        public:
            Builder(Window& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme), m_self(widget) {}
            Builder& Title(aura::kernel::lib::StringView title) {
                m_self.SetTitle(title);
                return *this;
            }
            Builder& AppId(aura::kernel::lib::StringView id) {
                m_self.SetAppId(id);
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
        void DrawCaption(gfx::Canvas& canvas, const Theme& theme);
        void DrawContent(gfx::Canvas& canvas, const Theme& theme);

        aura::kernel::lib::BasicText<96> m_title{};
        aura::kernel::lib::BasicText<32> m_app_id{};
        Widget* m_content = nullptr;
        CloseCallback m_close_callback = nullptr;
        void* m_close_context = nullptr;
        gfx::Rect<std::int32_t> m_restore{};
        Part m_hot = Part::None;
        Part m_pressed = Part::None;
        bool m_active = false;
        bool m_minimized = false;
        bool m_maximized = false;
        bool m_snapped = false;
        bool m_show_maximize = true;
    };

    /// Application proposee par le dock et le menu Demarrer.
    struct LauncherEntry {
        const char* id = "";
        const char* name = "";
        const char* description = "";
    };

    enum class PowerAction : std::uint8_t { Shutdown, Restart };

    /// Disposition du bureau : `Auto` passe en tablette sur un ecran etroit.
    enum class DesktopMode : std::uint8_t { Auto, Desktop, Tablet };

    /// Rappels vers le service qui heberge le bureau.
    struct DesktopCallbacks {
        void* context = nullptr;
        void (*launch)(void* context, aura::kernel::lib::StringView id) = nullptr;
        void (*power)(void* context, PowerAction action) = nullptr;
        /// La zone cliente d'une fenetre a change de taille (fin de
        /// redimensionnement, agrandissement, changement de resolution).
        void (*resized)(void* context, Window& window) = nullptr;
        /// Verrouillage de la session (Super+L, bouton du menu Demarrer).
        void (*lock)(void* context) = nullptr;
    };

    /**
     * @brief Couche plein ecran : demarrage, premier demarrage, connexion,
     *        verrouillage.
     *
     * Active, elle masque fenetres, barre des taches et menus, et recoit seule
     * le clavier et la souris. Le bureau garde ce qu'il sait faire : fond
     * d'ecran, composition par zones, curseur. Le pointeur reste donc aussi
     * fluide sur l'ecran de connexion que sur le bureau.
     */
    class Overlay {
    public:
        virtual ~Overlay() = default;
        /// Dessine dans `area` (ecran principal) ; le clip du canevas est pose.
        virtual void Draw(gfx::Canvas& canvas, const Theme& theme,
                          gfx::Rect<std::int32_t> area) = 0;
        virtual bool Handle(const Event& event) = 0;
        virtual void Tick(std::uint64_t now_ms) { (void)now_ms; }
        /// `true` : la couche peint tout l'ecran elle-meme, sans fond d'ecran.
        [[nodiscard]] virtual bool Opaque() const { return false; }
    };

    class Desktop {
    public:
        static constexpr std::size_t MAX_WINDOWS = 8;
        static constexpr std::size_t MAX_LAUNCHERS = 16;

        explicit Desktop(const Theme& theme = Theme::Dark()) : m_theme(theme) {}

        /// Prepare le bureau pour un canevas. Ne possede ni le canevas ni les widgets.
        void Initialise(gfx::Canvas& canvas);
        /// Adapte les fenetres a une nouvelle taille de canevas.
        void Resize(gfx::Canvas& canvas);

        Window* AddWindow(Window& window);
        void CloseWindow(Window& window);
        void Focus(Window& window);
        void Minimize(Window& window);
        void ToggleMaximize(Window& window);
        [[nodiscard]] Window* Focused() const { return m_focused; }
        [[nodiscard]] std::size_t WindowCount() const { return m_count; }
        [[nodiscard]] Window* WindowAtIndex(std::size_t index) const {
            return index < m_count ? m_windows[index] : nullptr;
        }

        void SetLaunchers(const LauncherEntry* entries, std::size_t count);
        void SetCallbacks(const DesktopCallbacks& callbacks) { m_callbacks = callbacks; }

        // --- Zone de notification ---
        void SetClock(aura::kernel::lib::StringView time, aura::kernel::lib::StringView date = aura::kernel::lib::StringView{});
        void SetMemory(std::uint64_t free_mib, std::uint64_t total_mib);
        void SetProcessCount(std::uint32_t count);
        void SetDeviceCount(std::uint32_t count);
        /// Affiche une notification quelques secondes au-dessus de l'horloge.
        void SetNotification(aura::kernel::lib::StringView text);

        [[nodiscard]] const Theme& GetTheme() const { return m_theme; }
        void SetTheme(const Theme& theme);
        void SetMode(DesktopMode mode);
        [[nodiscard]] bool Tablet() const;

        /// Tampon du fond d'ecran (au moins largeur x hauteur logiques). Sans
        /// tampon, le fond est un degrade recalcule a chaque image.
        void SetWallpaperBuffer(std::uint32_t* pixels, std::size_t capacity);
        void SetWallpaper(aura::kernel::lib::StringView spec);

        /// Horloge monotone (ms) : double-clic et notifications temporisees.
        void Tick(std::uint64_t now_ms);

        bool Handle(const Event& event);

        // --- Composition ---
        void Invalidate(gfx::Rect<std::int32_t> rect) { m_damage.Add(rect); }
        void InvalidateAll() { m_damage.AddAll(); }
        void InvalidateContent(Window& window);
        [[nodiscard]] bool NeedsCompose() const { return m_damage.Pending(); }
        /// Redessine les zones en attente et les ajoute a `presented`.
        void Compose(gfx::Damage& presented);
        /// Redessin complet immediat (tests, captures).
        void Draw();

        [[nodiscard]] gfx::Point<std::int32_t> Cursor() const { return m_cursor; }
        void SetCursor(gfx::Point<std::int32_t> point);

        // --- Ecrans multiples ---
        static constexpr std::size_t MAX_MONITORS = 8;
        /// Rectangles des ecrans dans le canevas (espace logique) et indice de
        /// l'ecran principal, qui porte la barre des taches. Sans appel, le
        /// canevas entier est un seul ecran.
        void SetMonitors(const gfx::Rect<std::int32_t>* monitors, std::size_t count,
                         std::size_t primary);
        [[nodiscard]] std::size_t MonitorCount() const { return m_monitor_count == 0 ? 1 : m_monitor_count; }
        [[nodiscard]] gfx::Rect<std::int32_t> PrimaryMonitor() const;
        /// Ecran qui contient le point (le plus proche sinon).
        [[nodiscard]] gfx::Rect<std::int32_t> MonitorAt(gfx::Point<std::int32_t> point) const;
        /// Zone utile de l'ecran principal (sans la barre des taches).
        [[nodiscard]] gfx::Rect<std::int32_t> WorkArea() const;
        /// Zone utile de l'ecran qui contient le point.
        [[nodiscard]] gfx::Rect<std::int32_t> WorkAreaAt(gfx::Point<std::int32_t> point) const;
        // --- Couche plein ecran (connexion, verrouillage) ---
        void SetOverlay(Overlay* overlay);
        [[nodiscard]] Overlay* GetOverlay() const { return m_overlay; }
        /// Calcule le fond d'ecran maintenant s'il est perime (etape de
        /// demarrage), plutot qu'a la premiere image du bureau.
        void PrepareWallpaper();

        [[nodiscard]] bool StartMenuOpen() const { return m_menu_open; }
        void SetStartMenuOpen(bool open);

    private:
        enum class CursorShape : std::uint8_t { Arrow, ResizeH, ResizeV, ResizeNWSE, ResizeNESW };

        enum class DragKind : std::uint8_t { None, Move, Resize };

        struct TaskItem {
            gfx::Rect<std::int32_t> bounds{};
            const LauncherEntry* launcher = nullptr;  ///< null : fenetre sans lanceur
            Window* window = nullptr;                 ///< fenetre representative
            bool start = false;
        };
        static constexpr std::size_t MAX_TASK_ITEMS = MAX_LAUNCHERS + MAX_WINDOWS + 1;

        // Dessin.
        void DrawScene();
        void DrawBackground();
        void DrawTaskbar();
        void DrawTaskItem(const TaskItem& item, bool hovered);
        void DrawTray();
        void DrawStartMenu();
        void DrawSnapPreview();
        void DrawToast();
        void DrawCursor();

        // Geometrie.
        [[nodiscard]] gfx::Rect<std::int32_t> TaskbarRect() const;
        [[nodiscard]] gfx::Rect<std::int32_t> TrayRect() const;
        [[nodiscard]] gfx::Rect<std::int32_t> ShowDesktopRect() const;
        [[nodiscard]] gfx::Rect<std::int32_t> SummaryRect() const;
        [[nodiscard]] gfx::Rect<std::int32_t> StartMenuRect() const;
        [[nodiscard]] gfx::Rect<std::int32_t> SearchRect() const;
        [[nodiscard]] gfx::Rect<std::int32_t> PowerButtonRect(PowerAction action) const;
        [[nodiscard]] gfx::Rect<std::int32_t> LockButtonRect() const;
        [[nodiscard]] gfx::Rect<std::int32_t> MenuItemRect(std::size_t slot) const;
        [[nodiscard]] gfx::Rect<std::int32_t> ToastRect() const;
        [[nodiscard]] gfx::Rect<std::int32_t> CursorRect(gfx::Point<std::int32_t> point) const;
        void LayoutTaskbar();
        [[nodiscard]] std::size_t TaskItemAt(gfx::Point<std::int32_t> point) const;

        // Comportement.
        [[nodiscard]] Window* WindowAt(gfx::Point<std::int32_t> point) const;
        [[nodiscard]] std::size_t IndexOf(const Window* window) const;
        [[nodiscard]] bool Resizable(const Window& window) const;
        void Raise(std::size_t index);
        void FocusTopmost();
        void SetGeometry(Window& window, gfx::Rect<std::int32_t> bounds, bool notify);
        void NotifyResized(Window& window);
        void ActivateTaskItem(const TaskItem& item);
        void CycleWindows();
        void Launch(aura::kernel::lib::StringView id);
        bool HandleMouse(const Event& event);
        bool HandleKey(const Event& event);
        bool HandleMenuMouse(const Event& event);
        bool HandleMenuKey(const Event& event);
        void UpdateHover(gfx::Point<std::int32_t> point);
        void BeginDrag(Window& window, Window::Part part, gfx::Point<std::int32_t> point);
        void UpdateDrag(gfx::Point<std::int32_t> point);
        void EndDrag(gfx::Point<std::int32_t> point);
        [[nodiscard]] gfx::Rect<std::int32_t> SnapTarget(gfx::Point<std::int32_t> point) const;
        [[nodiscard]] CursorShape ShapeFor(Window::Part part) const;
        void SetHotWindow(Window* window, Window::Part part);
        void SetMenuSelection(std::size_t selection);
        void UpdateMenuResults();
        void RenderWallpaper();
        void InvalidateTaskbar() { m_damage.Add(TaskbarRect()); }
        void InvalidateMenu();

        gfx::Canvas* m_canvas = nullptr;
        Theme m_theme{};
        DesktopCallbacks m_callbacks{};
        DesktopMode m_mode = DesktopMode::Auto;
        gfx::Damage m_damage{};

        Window* m_windows[MAX_WINDOWS]{};
        std::size_t m_count = 0;
        Window* m_focused = nullptr;

        LauncherEntry m_launchers[MAX_LAUNCHERS]{};
        std::size_t m_launcher_count = 0;
        TaskItem m_items[MAX_TASK_ITEMS]{};
        std::size_t m_item_count = 0;
        std::size_t m_hover_item = MAX_TASK_ITEMS;
        bool m_hover_show_desktop = false;

        // Menu Demarrer.
        bool m_menu_open = false;
        aura::kernel::lib::BasicText<32> m_query{};
        std::size_t m_results[MAX_LAUNCHERS]{};
        std::size_t m_result_count = 0;
        std::size_t m_menu_selection = 0;
        std::size_t m_menu_hover = MAX_LAUNCHERS;
        std::int32_t m_power_hover = -1;

        // Zone de notification.
        aura::kernel::lib::BasicText<16> m_clock{"--:--"};
        aura::kernel::lib::BasicText<16> m_date{};
        aura::kernel::lib::BasicText<64> m_summary{};
        std::uint64_t m_free_mib = 0;
        std::uint64_t m_total_mib = 0;
        std::uint32_t m_processes = 0;
        std::uint32_t m_devices = 0;
        aura::kernel::lib::BasicText<100> m_notification{};
        std::uint64_t m_notification_until = 0;
        bool m_toast_visible = false;

        // Souris et operations en cours.
        gfx::Point<std::int32_t> m_cursor{400, 300};
        CursorShape m_cursor_shape = CursorShape::Arrow;
        bool m_cursor_visible = true;
        std::uint8_t m_buttons = 0;
        Window* m_hot_window = nullptr;
        Window* m_capture = nullptr;      ///< fenetre qui recoit la souris pendant un clic
        Window* m_button_window = nullptr;
        Window::Part m_button_part = Window::Part::None;
        DragKind m_drag = DragKind::None;
        Window* m_drag_window = nullptr;
        Window::Part m_drag_part = Window::Part::None;
        gfx::Point<std::int32_t> m_drag_origin{};
        gfx::Rect<std::int32_t> m_drag_start{};
        gfx::Rect<std::int32_t> m_snap_preview{};
        Window* m_last_caption_window = nullptr;
        std::uint64_t m_last_caption_click = 0;

        // Clavier.
        bool m_super_down = false;
        bool m_super_used = false;
        bool m_alt_down = false;

        // Fond d'ecran.
        std::uint32_t* m_wallpaper = nullptr;
        std::size_t m_wallpaper_capacity = 0;
        bool m_wallpaper_ready = false;
        bool m_wallpaper_dirty = false;  ///< a recalculer avant la prochaine image
        aura::kernel::lib::BasicText<96> m_wallpaper_spec{"aurora"};

        gfx::Rect<std::int32_t> m_monitors[MAX_MONITORS]{};
        std::size_t m_monitor_count = 0;
        std::size_t m_primary = 0;

        std::uint64_t m_now = 0;
        Overlay* m_overlay = nullptr;
        std::int32_t m_last_width = 0;
        std::int32_t m_last_height = 0;
    };

} /* namespace aura::ui */
