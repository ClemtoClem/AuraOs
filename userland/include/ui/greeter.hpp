#pragma once

/**
 * @file greeter.hpp
 * @brief Ecrans d'accueil : demarrage, premier demarrage, connexion, verrouillage.
 *
 * Le greeter est une couche plein ecran du bureau (`ui::Overlay`) construite
 * avec les widgets natifs (`Label`, `ProgressBar`, `TextInput`, `Button`,
 * cartes). Il tourne dans le service d'affichage, comme un gestionnaire de
 * connexion : aucune application de session n'est visible ni ne recoit
 * d'evenement tant qu'il est actif.
 *
 * Enchainement :
 *
 *     Demarrage --(aucun administrateur)--> Premier demarrage --> bureau
 *               \--(comptes existants)----> Connexion ---------> bureau
 *     bureau --(Super+L, menu)--> Verrouillage --> bureau
 *
 * Le service d'affichage pilote les etapes de demarrage (`SetBootStep`) en
 * executant le vrai travail entre deux images : l'ecran ne gele pas et ne
 * clignote pas, la barre de progression avance au rythme reel.
 *
 * L'ecran de demarrage n'est pas fait de widgets : c'est celui du noyau
 * (`gfx/boot_screen.hpp`), rendu par la meme fonction. Le greeter le reprend
 * a l'identique, sans saut d'image, et ajoute ses etapes a celle du noyau.
 */

#include <cstddef>
#include <cstdint>

#include "gfx/boot_screen.hpp"
#include "lib/text.hpp"
#include "security/accounts.hpp"
#include "ui/desktop.hpp"
#include "ui/factory.hpp"

namespace aura::ui {

    struct GreeterCallbacks {
        void* context = nullptr;
        /// Session ouverte (connexion, fin du premier demarrage) ou deverrouillee.
        void (*session_opened)(void* context) = nullptr;
        void (*power)(void* context, PowerAction action) = nullptr;
        /// Changement d'utilisateur depuis l'ecran verrouille : fermer la session.
        void (*switch_user)(void* context) = nullptr;
    };

    class Greeter final : public Overlay {
    public:
        enum class Mode : std::uint8_t { Boot, Setup, Login, Lock };

        static constexpr std::size_t MAX_BOOT_STEPS = 8;
        static constexpr std::size_t ARENA_SIZE = 112 * 1024;

        Greeter(Desktop& desktop, const Theme& theme);

        void SetCallbacks(const GreeterCallbacks& callbacks) { m_callbacks = callbacks; }
        void SetTheme(const Theme& theme);
        void SetClock(aura::kernel::lib::StringView time, aura::kernel::lib::StringView date);

        // --- Demarrage ---
        /// Reprend l'ecran de demarrage du noyau (`gfx/boot_screen.hpp`) la ou
        /// il s'est arrete : etape du noyau terminee, barre a sa part.
        void BeginBoot(bool english);
        /// Etape `index` du service d'affichage en cours (0 : la premiere apres
        /// le noyau) ; les precedentes sont terminees.
        void SetBootStep(std::size_t index, aura::kernel::lib::StringView detail = aura::kernel::lib::StringView{});
        /// Toutes les etapes sont faites : premier demarrage ou connexion
        /// suivent des que la barre a fini sa course.
        void FinishBoot();

        void ShowSetup();
        void ShowLogin();
        void ShowLock();

        [[nodiscard]] Mode GetMode() const { return m_mode; }

        // --- Overlay ---
        void Draw(gfx::Canvas& canvas, const Theme& theme, gfx::Rect<std::int32_t> area) override;
        bool Handle(const Event& event) override;
        void Tick(std::uint64_t now_ms) override;
        [[nodiscard]] bool Opaque() const override { return m_mode == Mode::Boot; }

    private:
        enum class SetupPage : std::uint8_t { Language, Region, Display, Account, Count };

        struct Binding {
            Greeter* self = nullptr;
            std::size_t value = 0;
        };

        // Construction.
        void Rebuild();
        void RequestRebuild() { m_rebuild = true; }
        void BuildSetup(NodeBuilder& root);
        void BuildLogin(NodeBuilder& root);
        NodeBuilder SetupLanguage();
        NodeBuilder SetupRegion();
        NodeBuilder SetupDisplay();
        NodeBuilder SetupAccount();
        NodeBuilder Card(std::int32_t width) const;
        NodeBuilder Caption(aura::kernel::lib::StringView text) const;
        NodeBuilder Choice(aura::kernel::lib::StringView label, bool selected, Widget::Action action,
                           Binding& binding) const;
        TextInput& Input(aura::kernel::lib::StringView placeholder, aura::kernel::lib::BasicText<128>& value, bool password);
        NodeBuilder ErrorLine();

        // Saisie.
        void SyncInputs();
        void FocusInput(std::size_t index);
        void CycleFocus(bool backwards);
        void Invalidate();

        // Actions.
        void SelectLanguage(std::size_t index);
        void SelectKeyboard(std::size_t index);
        void SelectZone(std::size_t index);
        void SelectMode(std::size_t index);
        void SelectAvatar(std::size_t index);
        void SelectUser(std::size_t index);
        void NextPage();
        void PreviousPage();
        void FinishSetup();
        void SubmitLogin();
        void RunAuthentication();
        void ReloadAccounts();
        void ReloadModes();
        void SuggestName();

        static void OnLanguage(void* context, Widget&);
        static void OnKeyboard(void* context, Widget&);
        static void OnZone(void* context, Widget&);
        static void OnMode(void* context, Widget&);
        static void OnNext(void* context, Widget&);
        static void OnPrevious(void* context, Widget&);
        static void OnFinish(void* context, Widget&);
        static void OnLogin(void* context, Widget&);
        static void OnPower(void* context, Widget&);
        static void OnSwitchUser(void* context, Widget&);
        static void OnSubmit(void* context, aura::kernel::lib::StringView value);
        static void DrawAvatars(void* context, gfx::Canvas& canvas, gfx::Rect<std::int32_t> bounds,
                                const Theme& theme);
        static bool HandleAvatars(void* context, const Event& event);
        static void DrawUsers(void* context, gfx::Canvas& canvas, gfx::Rect<std::int32_t> bounds,
                              const Theme& theme);
        static bool HandleUsers(void* context, const Event& event);
        static void DrawSelectedUser(void* context, gfx::Canvas& canvas,
                                     gfx::Rect<std::int32_t> bounds, const Theme& theme);
        /// Ecran de demarrage, ligne par ligne, comme le noyau le dessine.
        void DrawBoot(gfx::Canvas& canvas, gfx::Rect<std::int32_t> area) const;
        [[nodiscard]] aura::kernel::gfx::boot::Layout BootLayout() const;

        [[nodiscard]] const char* T(const char* french, const char* english) const;

        Desktop& m_desktop;
        Theme m_theme;
        GreeterCallbacks m_callbacks{};
        Mode m_mode = Mode::Boot;
        bool m_rebuild = true;
        gfx::Rect<std::int32_t> m_area{};
        std::uint64_t m_now = 0;

        // Demarrage.
        const char* m_steps[MAX_BOOT_STEPS]{};
        std::size_t m_step_count = 0;
        std::size_t m_step = 0;
        aura::kernel::lib::BasicText<64> m_detail{};
        std::int32_t m_progress = 0;        ///< affiche, pour mille
        std::int32_t m_progress_target = 0;
        bool m_boot_finished = false;
        std::uint64_t m_boot_complete_at = 0;

        // Premier demarrage.
        SetupPage m_page = SetupPage::Language;
        char m_language[8] = "fr";
        char m_keyboard[16] = "azerty";
        char m_zone[40] = "Europe/Paris";
        char m_mode_choice[20] = "preferred";
        aura::kernel::lib::BasicText<20> m_mode_values[10]{};
        aura::kernel::lib::BasicText<32> m_mode_labels[10]{};
        std::size_t m_mode_count = 0;
        std::size_t m_avatar = 0;
        bool m_name_edited = false;
        gfx::Rect<std::int32_t> m_avatar_rect{};

        // Champs de saisie, recrees a chaque construction.
        static constexpr std::size_t MAX_INPUTS = 4;
        TextInput* m_inputs[MAX_INPUTS]{};
        aura::kernel::lib::BasicText<128>* m_input_values[MAX_INPUTS]{};
        std::size_t m_input_count = 0;
        std::size_t m_focus = 0;
        aura::kernel::lib::BasicText<128> m_display{};
        aura::kernel::lib::BasicText<128> m_username{};
        aura::kernel::lib::BasicText<128> m_password{};
        aura::kernel::lib::BasicText<128> m_confirmation{};

        // Connexion.
        security::AccountInfo m_accounts[security::MAX_ACCOUNTS]{};
        std::size_t m_account_count = 0;
        std::size_t m_selected = 0;
        gfx::Rect<std::int32_t> m_users_rect{};
        bool m_auth_pending = false;
        bool m_auth_shown = false;

        aura::kernel::lib::BasicText<160> m_error{};
        aura::kernel::lib::BasicText<16> m_time{"--:--"};
        aura::kernel::lib::BasicText<40> m_date{};

        Binding m_bindings[48]{};
        std::size_t m_binding_count = 0;
        Binding& Bind(std::size_t value);

        alignas(16) unsigned char m_arena[ARENA_SIZE];
        Ui m_ui;
    };

} /* namespace aura::ui */
