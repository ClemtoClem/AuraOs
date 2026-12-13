/**
 * @file main.cpp
 * @brief Parametres systeme.
 *
 * Bureau : navigation laterale et page de reglages. Mobile : sections en
 * onglets au-dessus d'une page pleine largeur. Chaque reglage est applique a
 * chaud par `config::Apply` : le compositeur, le service d'entree et les
 * autres applications le voient au tour de boucle suivant.
 */

#include "app/widget_application.hpp"

#include "config/settings.hpp"
#include "config/timezone.hpp"
#include "lib/text.hpp"
#include "gfx/font_system.hpp"
#include "gfx/wallpaper.hpp"
#include "security/accounts.hpp"
#include "security/password.hpp"
#include "security/sha512.hpp"
#include "service/display_config.hpp"
#include "sys/abi.hpp"
#include "ui/avatar.hpp"
#include "version.hpp"

namespace {

    namespace app = aura::app;
    namespace config = aura::config;
    namespace gfx = aura::gfx;
    namespace security = aura::security;
    namespace tz = aura::config::timezone;
    namespace ui = aura::ui;

    enum class Section : std::uint8_t {
        Personalisation, Display, System, Keyboard, Profile, Users, About, Count
    };

    constexpr const char* SECTION_NAMES[] = {"Personnalisation", "Affichage", "Systeme",
                                             "Clavier et langue", "Mon compte",
                                             "Utilisateurs", "A propos"};
    constexpr ui::Glyph SECTION_GLYPHS[] = {ui::Glyph::Image, ui::Glyph::Monitor, ui::Glyph::Gear,
                                            ui::Glyph::Language, ui::Glyph::User,
                                            ui::Glyph::Users, ui::Glyph::Info};
    static_assert(sizeof(SECTION_NAMES) / sizeof(SECTION_NAMES[0]) ==
                  static_cast<std::size_t>(Section::Count));

    /// Champs de saisie. Leurs valeurs vivent dans l'application : l'arbre de
    /// widgets est reconstruit a chaque changement de parametre.
    enum InputId : std::size_t {
        PROFILE_DISPLAY, PROFILE_IMAGE, PROFILE_CURRENT, PROFILE_NEW, PROFILE_CONFIRM,
        ADMIN_PASSWORD,
        ADD_NAME, ADD_DISPLAY, ADD_PASSWORD, ADD_CONFIRM,
        EDIT_DISPLAY, EDIT_IMAGE, EDIT_PASSWORD, EDIT_CONFIRM,
        INPUT_COUNT
    };
    constexpr bool SECRET[INPUT_COUNT] = {false, false, true,  true,  true,  true,  false,
                                          false, true,  true,  false, false, true,  true};

    constexpr security::Role ROLES[] = {security::Role::Admin, security::Role::CoAdmin,
                                        security::Role::Standard, security::Role::Limited};
    constexpr std::size_t ROLE_COUNT = sizeof(ROLES) / sizeof(ROLES[0]);
    constexpr std::size_t NO_ACCOUNT = security::MAX_ACCOUNTS;
    constexpr std::size_t MAX_ZONES = 32;

    /// Un reglage a choix multiples : cle, valeurs stockees et libelles.
    struct Choice {
        const char* title;
        const char* description;
        const char* values[3];
        const char* labels[3];
        std::size_t count;
    };

    enum ChoiceId : std::size_t { THEME, MODE, KEYBOARD, LANGUAGE, VSYNC, CHOICE_COUNT };

    constexpr Choice CHOICES[CHOICE_COUNT] = {
        {"Theme", "Couleurs des fenetres et des applications", {"dark", "light", ""},
         {"Sombre", "Clair", ""}, 2},
        {"Disposition", "Tablette : fenetres plein ecran", {"auto", "desktop", "tablet"},
         {"Auto", "Bureau", "Tablette"}, 3},
        {"Clavier", "Disposition des touches", {"azerty", "qwerty", ""},
         {"AZERTY", "QWERTY", ""}, 2},
        {"Langue", "Langue de l'interface", {"fr", "en", ""}, {"Francais", "English", ""}, 2},
        {"Synchronisation verticale", "Limite le rafraichissement a l'ecran",
         {"on", "off", ""}, {"Activee", "Desactivee", ""}, 2},
    };

    class SettingsApplication final : public app::WidgetApp<150 * 1024> {
    public:
        explicit SettingsApplication(app::Context& context)
            : WidgetApp(context), m_settings(config::Current()) {}

        void OnSettingsChanged(const config::SystemSettings& settings) override {
            // Toute la page reflete les parametres : on la reconstruit, avec
            // la palette du theme eventuellement change.
            m_settings = settings;
            m_theme = ui::Theme::Named(aura::kernel::lib::StringView{settings.theme});
            Rebuild();
        }

        bool OnEvent(const ui::Event& event) override;
        void OnTick(std::uint64_t uptime_ms) override;

    protected:
        void Build(ui::NodeBuilder& root) override;
        void OnBeforeRebuild() override;

    private:
        struct Binding {
            SettingsApplication* self = nullptr;
            std::size_t first = 0;
            std::size_t second = 0;
        };

        static void OnSection(void* context, ui::Widget&);
        static void OnChoice(void* context, ui::Widget&);
        static void OnOption(void* context, ui::Widget&);
        static void OnZone(void* context, ui::Widget&);

        // --- Comptes ---
        ui::NodeBuilder ZoneCard();
        void ProfilePage(ui::NodeBuilder& page);
        void UsersPage(ui::NodeBuilder& page);
        ui::NodeBuilder AccountsCard();
        ui::NodeBuilder EditCard(const security::AccountInfo& account);
        ui::NodeBuilder AddCard();
        ui::NodeBuilder RolesCard();
        ui::NodeBuilder RoleButtons(security::Role selected, std::size_t first_binding,
                                    ui::Widget::Action action);
        ui::NodeBuilder Field(InputId id, const char* placeholder);
        ui::NodeBuilder MessageLine();
        void SyncInputs();
        void ClearValue(InputId id);
        /// Change une valeur et son champ : la recopie qui precede chaque
        /// reconstruction ne doit pas ramener l'ancien texte.
        void SetValue(InputId id, aura::kernel::lib::StringView text);
        void ClearSecrets();
        void Report(security::Status status, const char* success);
        [[nodiscard]] bool Unlocked() const;
        [[nodiscard]] bool SelectedAccount(security::AccountInfo& account) const;

        void Unlock();
        void Lock();
        void SaveProfileDisplay();
        void ImportProfileImage();
        void ChangeProfilePassword();
        void AddUser();
        void SaveEditDisplay();
        void ImportEditImage();
        void ResetEditPassword();
        void DeleteUser(bool confirmed);

        enum ActionId : std::size_t {
            ACT_UNLOCK, ACT_LOCK, ACT_PROFILE_DISPLAY, ACT_PROFILE_IMAGE, ACT_PROFILE_PASSWORD,
            ACT_ADD, ACT_EDIT_DISPLAY, ACT_EDIT_IMAGE, ACT_EDIT_PASSWORD, ACT_DELETE,
            ACT_DELETE_CONFIRM, ACT_DELETE_CANCEL, ACT_COUNT
        };
        Binding* ActionBinding(ActionId id);
        void RunAction(std::size_t id);
        void ReloadAccounts();

        static void OnSubmit(void* context, aura::kernel::lib::StringView value);
        static void OnAction(void* context, ui::Widget&);
        static void OnSelectAccount(void* context, ui::Widget&);
        static void OnEditRole(void* context, ui::Widget&);
        static void OnAddRole(void* context, ui::Widget&);
        static void DrawProfileAvatar(void* context, gfx::Canvas& canvas,
                                      gfx::Rect<std::int32_t> bounds, const ui::Theme& theme);
        static void DrawPresets(void* context, gfx::Canvas& canvas, gfx::Rect<std::int32_t> bounds,
                                const ui::Theme& theme);
        static bool HandlePresets(void* context, const ui::Event& event);
        static void DrawAccountAvatar(void* context, gfx::Canvas& canvas,
                                      gfx::Rect<std::int32_t> bounds, const ui::Theme& theme);

        /// Reglage dont les choix viennent du materiel (sorties, modes...).
        struct OptionList {
            const char* title = "";
            const char* description = "";
            char* field = nullptr;
            std::size_t capacity = 0;
            aura::kernel::lib::BasicText<20> values[10]{};
            aura::kernel::lib::BasicText<20> labels[10]{};
            std::size_t count = 0;

            void Add(aura::kernel::lib::StringView value, aura::kernel::lib::StringView label) {
                if (count >= 10) return;
                values[count].Assign(value);
                labels[count].Assign(label);
                ++count;
            }
        };
        static constexpr std::size_t OPTION_LISTS = 7;

        void DisplayPage(ui::NodeBuilder& page);
        ui::NodeBuilder OptionCard(std::size_t list);
        static void DrawWallpapers(void* context, gfx::Canvas& canvas,
                                   gfx::Rect<std::int32_t> bounds, const ui::Theme& theme);
        static bool HandleWallpapers(void* context, const ui::Event& event);

        ui::NodeBuilder Page();
        ui::NodeBuilder ChoiceCard(std::size_t choice);
        [[nodiscard]] std::size_t Selected(std::size_t choice) const;
        void Select(std::size_t choice, std::size_t option);
        void Commit();

        // --- Polices ---
        static constexpr std::size_t MAX_FONT_CHOICES = 8;
        static constexpr std::size_t FONT_SIZE_COUNT = 5;
        static constexpr std::int32_t FONT_SIZES[FONT_SIZE_COUNT] = {12, 14, 16, 20, 24};
        ui::NodeBuilder FontCard();
        ui::NodeBuilder FontChoices(std::size_t role);
        static void OnFont(void* context, ui::Widget&);
        static void OnFontSize(void* context, ui::Widget&);
        gfx::FontEntry m_fonts[MAX_FONT_CHOICES]{};
        std::size_t m_font_count = 0;
        Binding m_font_bindings[2 * (MAX_FONT_CHOICES + 1)]{};
        Binding m_font_size_bindings[FONT_SIZE_COUNT]{};

        [[nodiscard]] gfx::Rect<std::int32_t> TileRect(std::size_t index) const;
        [[nodiscard]] std::int32_t Columns(std::int32_t width) const;

        config::SystemSettings m_settings;
        Section m_section = Section::Personalisation;
        Binding m_section_bindings[static_cast<std::size_t>(Section::Count)]{};
        Binding m_choice_bindings[CHOICE_COUNT * 3]{};
        OptionList m_options[OPTION_LISTS]{};
        Binding m_option_bindings[OPTION_LISTS * 10]{};
        gfx::Rect<std::int32_t> m_gallery{};
        ui::Widget* m_status = nullptr;

        Binding m_zone_bindings[MAX_ZONES]{};
        aura::kernel::lib::BasicText<128> m_values[INPUT_COUNT]{};
        ui::TextInput* m_inputs[INPUT_COUNT]{};
        Binding m_input_bindings[INPUT_COUNT]{};
        std::size_t m_focus = INPUT_COUNT;
        /// Champ a activer a la prochaine reconstruction (apres une erreur).
        std::size_t m_focus_request = INPUT_COUNT;
        /// Defilement de la page, conserve d'une reconstruction a l'autre.
        ui::Container* m_page = nullptr;
        std::int32_t m_scroll = 0;
        bool m_profile_loaded = false;

        security::Grant m_grant{};
        security::AccountInfo m_accounts[security::MAX_ACCOUNTS]{};
        std::size_t m_account_count = 0;
        std::size_t m_selected = NO_ACCOUNT;
        char m_selected_name[security::NAME_CAPACITY]{};
        std::uint32_t m_account_generation = 0;
        bool m_confirm_delete = false;
        security::Role m_add_role = security::Role::Standard;
        Binding m_account_bindings[security::MAX_ACCOUNTS]{};
        Binding m_role_bindings[ROLE_COUNT * 2]{};
        Binding m_action_bindings[16]{};
        Binding m_preset_bindings[2]{};
        Binding m_avatar_bindings[security::MAX_ACCOUNTS + 1]{};
        gfx::Rect<std::int32_t> m_preset_rects[2]{};
        aura::kernel::lib::BasicText<160> m_message{};
        bool m_message_error = false;
        bool m_was_unlocked = false;
    };

    std::size_t SettingsApplication::Selected(std::size_t choice) const {
        aura::kernel::lib::StringView value;
        switch (choice) {
        case THEME: value = aura::kernel::lib::StringView{m_settings.theme}; break;
        case MODE: value = aura::kernel::lib::StringView{m_settings.mode}; break;
        case KEYBOARD: value = aura::kernel::lib::StringView{m_settings.keyboard}; break;
        case LANGUAGE: value = aura::kernel::lib::StringView{m_settings.language}; break;
        case VSYNC: return m_settings.vsync ? 0 : 1;
        default: return 0;
        }
        for (std::size_t option = 0; option < CHOICES[choice].count; ++option) {
            if (value == aura::kernel::lib::StringView{CHOICES[choice].values[option]}) return option;
        }
        return 0;
    }

    void SettingsApplication::Select(std::size_t choice, std::size_t option) {
        const aura::kernel::lib::StringView value{CHOICES[choice].values[option]};
        switch (choice) {
        case THEME: config::Assign(m_settings.theme, value); break;
        case MODE: config::Assign(m_settings.mode, value); break;
        case KEYBOARD: config::Assign(m_settings.keyboard, value); break;
        case LANGUAGE: config::Assign(m_settings.language, value); break;
        case VSYNC: m_settings.vsync = option == 0; break;
        default: break;
        }
        Commit();
    }

    void SettingsApplication::Commit() {
        aura::kernel::lib::Text error;
        const bool saved = config::Apply(m_settings, &error);
        // Le changement de generation declenchera OnSettingsChanged, donc une
        // reconstruction : l'etat affiche suit toujours le cache partage.
        SetLabel(m_status, saved ? aura::kernel::lib::StringView{"Modifications enregistrees"} : error.View());
        Damage();
    }

    ui::NodeBuilder SettingsApplication::ChoiceCard(std::size_t choice) {
        const Choice& spec = CHOICES[choice];
        ui::NodeBuilder options = ui::Row().Gap(6);
        for (std::size_t option = 0; option < spec.count; ++option) {
            Binding& binding = m_choice_bindings[choice * 3 + option];
            binding = Binding{this, choice, option};
            ui::NodeBuilder button =
                ui::factory::Button(spec.labels[option], &SettingsApplication::OnChoice, &binding);
            if (option == Selected(choice)) button.Primary().Icon(ui::Glyph::Check);
            // Avec Grow, chaque bouton part de sa largeur mesuree : sans lui,
            // la rangee les egalise et un libelle large (« ✓ Sombre » dans
            // une police proportionnelle) deborde de son bouton.
            button.Grow(1);
            options.Add(button);
        }
        ui::NodeBuilder text = ui::Column().Gap(2).Grow(1).Children({
            Title(spec.title).Margin(0),
            Caption(spec.description),
        });
        if (Compact()) {
            return Card().Children({text, options});
        }
        return Card().Children({ui::Row().Gap(12).AlignItems(ui::Align::Center).Children(
            {text, options})});
    }

    // ========================================================================
    // POLICES
    // ========================================================================

    /// Choix d'une police pour un role : 0 pour l'interface, 1 pour le
    /// terminal. La police integree vient toujours en premier.
    ui::NodeBuilder SettingsApplication::FontChoices(std::size_t role) {
        const aura::kernel::lib::StringView current{role == 0 ? m_settings.font : m_settings.font_mono};
        // Une colonne : la liste s'allonge avec les polices installees sans
        // deborder de la carte.
        ui::NodeBuilder options = ui::Column().Gap(4).Grow(1);
        options.Add(Caption(role == 0 ? "Interface" : "Terminal et editeur"));
        for (std::size_t option = 0; option <= m_font_count; ++option) {
            Binding& binding = m_font_bindings[role * (MAX_FONT_CHOICES + 1) + option];
            binding = Binding{this, role, option};
            const aura::kernel::lib::StringView name =
                option == 0 ? aura::kernel::lib::StringView{gfx::BUILTIN_FONT}
                            : aura::kernel::lib::StringView{m_fonts[option - 1].name};
            ui::NodeBuilder button = ui::factory::Button(
                option == 0 ? aura::kernel::lib::StringView{"Terminus (integree)"} : name,
                &SettingsApplication::OnFont, &binding);
            if (current == name) button.Primary().Icon(ui::Glyph::Check);
            options.Add(button);
        }
        return options;
    }

    ui::NodeBuilder SettingsApplication::FontCard() {
        m_font_count = gfx::ListFonts(m_fonts, MAX_FONT_CHOICES);
        ui::NodeBuilder sizes = ui::Row().Gap(6);
        for (std::size_t index = 0; index < FONT_SIZE_COUNT; ++index) {
            m_font_size_bindings[index] = Binding{this, index, 0};
            aura::kernel::lib::BasicText<8> label;
            label.AppendSigned(FONT_SIZES[index]);
            label.Append(" px");
            ui::NodeBuilder button = ui::factory::Button(label.View(), &SettingsApplication::OnFontSize,
                                                         &m_font_size_bindings[index]);
            if (m_settings.font_size == FONT_SIZES[index]) button.Primary().Icon(ui::Glyph::Check);
            sizes.Add(button.Grow(1));
        }
        return Card().Children({
            Title("Polices").Margin(0),
            Caption("TrueType, OpenType ou PSF, utilisees telles quelles"),
            Caption("Ajoutez les votres dans /etc/aura/fonts"),
            Compact() ? ui::Column().Gap(8).Children({FontChoices(0), FontChoices(1)})
                      : ui::Row().Gap(16).Children({FontChoices(0), FontChoices(1)}),
            Caption("Taille (hauteur de ligne)"),
            sizes,
        });
    }

    void SettingsApplication::OnFont(void* context, ui::Widget&) {
        auto* binding = static_cast<Binding*>(context);
        SettingsApplication& self = *binding->self;
        const aura::kernel::lib::StringView name =
            binding->second == 0 || binding->second > self.m_font_count
                ? aura::kernel::lib::StringView{gfx::BUILTIN_FONT}
                : aura::kernel::lib::StringView{self.m_fonts[binding->second - 1].name};
        if (binding->first == 0) {
            config::Assign(self.m_settings.font, name);
        } else {
            config::Assign(self.m_settings.font_mono, name);
        }
        self.Commit();
    }

    void SettingsApplication::OnFontSize(void* context, ui::Widget&) {
        auto* binding = static_cast<Binding*>(context);
        SettingsApplication& self = *binding->self;
        self.m_settings.font_size = FONT_SIZES[binding->first % FONT_SIZE_COUNT];
        self.Commit();
    }

    std::int32_t SettingsApplication::Columns(std::int32_t width) const {
        const std::int32_t columns = width / 148;
        return columns < 2 ? 2 : (columns > 4 ? 4 : columns);
    }

    gfx::Rect<std::int32_t> SettingsApplication::TileRect(std::size_t index) const {
        const std::int32_t columns = Columns(m_gallery.width);
        const std::int32_t width = (m_gallery.width - (columns - 1) * 12) / columns;
        const std::int32_t height = (width * 9) / 16;
        const auto slot = static_cast<std::int32_t>(index);
        return gfx::Rect<std::int32_t>{m_gallery.x + (slot % columns) * (width + 12),
                                       m_gallery.y + (slot / columns) * (height + 34), width,
                                       height};
    }

    void SettingsApplication::DrawWallpapers(void* context, gfx::Canvas& canvas,
                                             gfx::Rect<std::int32_t> bounds,
                                             const ui::Theme& theme) {
        auto* self = static_cast<SettingsApplication*>(context);
        self->m_gallery = bounds;
        const std::size_t selected =
            gfx::wallpaper::IndexOf(aura::kernel::lib::StringView{self->m_settings.wallpaper});
        for (std::size_t index = 0; index < gfx::wallpaper::Count(); ++index) {
            const gfx::Rect<std::int32_t> tile = self->TileRect(index);
            const gfx::Rect<std::int32_t> visible =
                gfx::Rect<std::int32_t>::Intersection(tile, gfx::Rect<std::int32_t>{
                                                                0, 0, canvas.Width(),
                                                                canvas.Height()});
            if (visible == tile) {
                // Apercu reel : le style est calcule directement dans la
                // surface de l'application, a la taille de la vignette.
                gfx::Canvas preview{canvas.Pixels() + tile.y * canvas.Stride() + tile.x,
                                    tile.width, tile.height, canvas.Stride()};
                (void)gfx::wallpaper::Render(aura::kernel::lib::StringView{gfx::wallpaper::At(index).id},
                                             preview);
            }
            const bool active = index == selected;
            canvas.DrawRoundedRect(tile.Expand(active ? 3 : 1), 8,
                                   active ? theme.palette.accent : theme.palette.border,
                                   active ? 3 : 1);
            canvas.DrawText(tile.x, tile.Bottom() + 8, gfx::wallpaper::At(index).name,
                            active ? theme.palette.text : theme.palette.text_dim);
        }
    }

    bool SettingsApplication::HandleWallpapers(void* context, const ui::Event& event) {
        auto* self = static_cast<SettingsApplication*>(context);
        if (event.type != ui::EventType::MouseDown) return false;
        for (std::size_t index = 0; index < gfx::wallpaper::Count(); ++index) {
            if (self->TileRect(index).Expand(4).Contains(event.position)) {
                config::Assign(self->m_settings.wallpaper,
                               aura::kernel::lib::StringView{gfx::wallpaper::At(index).id});
                self->Commit();
                return true;
            }
        }
        return false;
    }

    ui::NodeBuilder SettingsApplication::Page() {
        // La page defile : sur un petit ecran, les cartes gardent leur hauteur.
        ui::NodeBuilder page = ui::Column().Gap(10).Grow(1).Padding(Compact() ? 0 : 4).Overflow(
            ui::Overflow::Scroll);
        // Une action reconstruit la page : elle reste ou l'utilisateur l'a
        // laissee (la mise en page borne la valeur si la page a raccourci).
        m_page = &static_cast<ui::Container&>(page.Target());
        m_page->SetScrollY(m_scroll);
        page.Add(ui::factory::Text(SECTION_NAMES[static_cast<std::size_t>(m_section)])
                     .FontSize(Compact() ? 16 : 32)
                     .Bold());
        switch (m_section) {
        case Section::Personalisation: {
            page.Add(ChoiceCard(THEME));
            page.Add(FontCard());
            const std::int32_t width = m_context.Width() - (Compact() ? 24 : 290);
            const std::int32_t columns = Columns(width);
            const std::int32_t tile_height = ((width - (columns - 1) * 12) / columns * 9) / 16;
            const auto rows = static_cast<std::int32_t>(
                (gfx::wallpaper::Count() + static_cast<std::size_t>(columns) - 1) /
                static_cast<std::size_t>(columns));
            page.Add(Card().Children({
                Title("Fond d'ecran").Margin(0),
                Caption("Image BMP : Explorateur > Fond d'ecran"),
                ui::factory::Canvas(&SettingsApplication::DrawWallpapers,
                                    &SettingsApplication::HandleWallpapers, this)
                    .Height(rows * (tile_height + 34) + 4),
            }));
            page.Add(ChoiceCard(MODE));
            break;
        }
        case Section::Display:
            DisplayPage(page);
            break;
        case Section::System:
            page.Add(ZoneCard());
            page.Add(ChoiceCard(VSYNC));
            break;
        case Section::Profile:
            ProfilePage(page);
            break;
        case Section::Users:
            UsersPage(page);
            break;
        case Section::Keyboard:
            page.Add(ChoiceCard(KEYBOARD));
            page.Add(ChoiceCard(LANGUAGE));
            break;
        default:
            page.Add(Card().Children({
                Title(AURA_OS_NAME " " AURA_OS_VERSION " \"" AURA_OS_CODENAME "\"").Margin(0),
                Caption("Noyau bare-metal C++23 : x86_64, AArch64, RISC-V 64"),
                Caption("Bureau compose en logiciel, applications en sessions isolees"),
                Caption(config::SETTINGS_PATH),
            }));
            break;
        }
        page.Add(Caption("").Ref(m_status));
        page.Add(Fill());
        return page;
    }

    void SettingsApplication::Build(ui::NodeBuilder& root) {
        const std::size_t count = static_cast<std::size_t>(Section::Count);
        ui::NodeBuilder navigation =
            Compact() ? ui::Row().Gap(4) : ui::Column().Gap(4).Width(230).MinWidth(230);
        if (!Compact()) navigation.Add(Title("Parametres").Margin(8));
        for (std::size_t index = 0; index < count; ++index) {
            m_section_bindings[index] = Binding{this, index, 0};
            ui::NodeBuilder entry =
                ui::factory::Button(Compact() ? aura::kernel::lib::StringView{} : SECTION_NAMES[index],
                                    &SettingsApplication::OnSection, &m_section_bindings[index])
                    .Icon(SECTION_GLYPHS[index])
                    .Flat(index != static_cast<std::size_t>(m_section));
            if (Compact()) entry.Grow(1);
            if (index == static_cast<std::size_t>(m_section)) entry.Primary();
            navigation.Add(entry);
        }
        if (!Compact()) navigation.Add(Fill());
        if (Compact()) {
            root.Padding(8).Gap(8);
            root.Add(navigation);
            root.Add(Page());
        } else {
            root.Add(ui::Row().Grow(1).Children({
                navigation.Padding(10).Background(m_theme.palette.surface),
                Page().Padding(18),
            }));
        }
    }

    void SettingsApplication::OnSection(void* context, ui::Widget&) {
        auto* binding = static_cast<Binding*>(context);
        SettingsApplication& self = *binding->self;
        // Changer de page oublie les saisies secretes et les messages.
        self.ClearSecrets();
        self.m_message.Clear();
        self.m_confirm_delete = false;
        self.m_profile_loaded = false;
        self.m_focus = INPUT_COUNT;
        self.m_scroll = 0;
        self.m_page = nullptr;  // nouvelle page : en haut
        self.m_section = static_cast<Section>(binding->first);
        self.RequestRebuild();
    }

    ui::NodeBuilder SettingsApplication::OptionCard(std::size_t list) {
        OptionList& options = m_options[list];
        const aura::kernel::lib::StringView current{options.field};
        // Plusieurs rangees de boutons si les choix sont nombreux.
        ui::NodeBuilder rows = ui::Column().Gap(6).Justify(ui::Justify::Start);
        ui::NodeBuilder row = ui::Row().Gap(6);
        const std::size_t per_row = Compact() ? 2 : 5;
        for (std::size_t option = 0; option < options.count; ++option) {
            Binding& binding = m_option_bindings[list * 10 + option];
            binding = Binding{this, list, option};
            ui::NodeBuilder button = ui::factory::Button(options.labels[option].View(),
                                                         &SettingsApplication::OnOption, &binding)
                                         .Grow(1);
            if (current == options.values[option].View()) button.Primary();
            row.Add(button);
            if ((option + 1) % per_row == 0 || option + 1 == options.count) {
                rows.Add(row);
                row = ui::Row().Gap(6);
            }
        }
        return Card().Children({
            Title(options.title).Margin(0),
            Caption(options.description),
            rows,
        });
    }

    void SettingsApplication::DisplayPage(ui::NodeBuilder& page) {
        namespace display = aura::service::display;
        aura::kernel::gfx::OutputInfo outputs[aura::kernel::gfx::MAX_OUTPUTS]{};
        std::size_t count = 0;
        while (count < aura::kernel::gfx::MAX_OUTPUTS &&
               aura::kernel::sys::OutputAt(static_cast<std::uint32_t>(count), outputs[count]).value != 0) {
            ++count;
        }
        // Sorties detectees : connecteur, ecran, mode courant.
        ui::NodeBuilder detected = Card().Children({Title("Sorties detectees").Margin(0)});
        if (count == 0) {
            detected.Add(Caption("Aucun controleur de sorties : framebuffer du chargeur."));
        }
        for (std::size_t index = 0; index < count; ++index) {
            const aura::kernel::gfx::OutputInfo& output = outputs[index];
            aura::kernel::lib::BasicText<96> head;
            head.Append(output.name);
            head.Append("  -  ");
            head.Append(aura::kernel::gfx::ConnectorLabel(output.type));
            aura::kernel::lib::BasicText<128> detail;
            if (!output.connected) {
                detail.Append("deconnecte");
            } else {
                detail.Append(output.enabled ? "active" : "connecte, eteint");
                if (output.edid.monitor[0] != '\0') {
                    detail.Append(" - ");
                    detail.Append(output.edid.monitor);
                }
                if (output.enabled) {
                    aura::kernel::lib::BasicText<24> mode;
                    display::FormatMode(output.current, mode);
                    detail.Append(" - ");
                    detail.Append(mode.View());
                }
                if (output.edid.width_mm != 0) {
                    detail.Append(" - ");
                    detail.AppendUnsigned(output.edid.width_mm);
                    detail.Append('x');
                    detail.AppendUnsigned(output.edid.height_mm);
                    detail.Append(" mm");
                }
                if (output.edid.hdmi) detail.Append(" - HDMI");
                detail.Append(" - ");
                detail.AppendUnsigned(output.edid.mode_count);
                detail.Append(" modes");
            }
            detected.Add(ui::factory::Text(head.View()).Bold());
            detected.Add(Caption(detail.View()));
        }
        page.Add(detected);
        if (count == 0) return;

        // Sortie reglee : celle dont on propose les modes.
        OptionList& target = m_options[0];
        target = OptionList{"Sortie reglee", "Mode, echelle, orientation et position s'y appliquent",
                            m_settings.display_output, sizeof(m_settings.display_output)};
        target.Add("auto", "Auto");
        target.Add("primary", "Principale");
        std::size_t chosen = count;
        for (std::size_t index = 0; index < count; ++index) {
            if (!outputs[index].connected) continue;
            target.Add(outputs[index].name, outputs[index].name);
            if (aura::kernel::lib::StringView{outputs[index].name} == aura::kernel::lib::StringView{m_settings.display_output}) {
                chosen = index;
            }
        }
        if (chosen == count) {
            for (std::size_t index = 0; index < count; ++index) {
                if (outputs[index].connected) {
                    chosen = index;
                    break;
                }
            }
        }

        OptionList& modes = m_options[1];
        modes = OptionList{"Resolution et frequence", "Modes annonces par l'ecran (EDID)",
                           m_settings.display_mode, sizeof(m_settings.display_mode)};
        modes.Add("preferred", "Preferee");
        if (chosen < count) {
            const aura::kernel::gfx::EdidInfo& edid = outputs[chosen].edid;
            for (std::size_t index = 0; index < edid.mode_count && modes.count < 10; ++index) {
                aura::kernel::lib::BasicText<24> mode;
                display::FormatMode(edid.modes[index], mode);
                modes.Add(mode.View(), mode.View());
            }
        }

        OptionList& scale = m_options[2];
        scale = OptionList{"Echelle", "Taille des elements a l'ecran (HiDPI)", m_settings.display_scale,
                           sizeof(m_settings.display_scale)};
        scale.Add("auto", "Auto");
        scale.Add("1", "100 %");
        scale.Add("1.25", "125 %");
        scale.Add("1.5", "150 %");
        scale.Add("2", "200 %");

        OptionList& rotation = m_options[3];
        rotation = OptionList{"Orientation", "Rotation de la sortie reglee", m_settings.display_rotation,
                              sizeof(m_settings.display_rotation)};
        rotation.Add("normal", "Paysage");
        rotation.Add("right", "Portrait (droite)");
        rotation.Add("inverted", "Paysage inverse");
        rotation.Add("left", "Portrait (gauche)");

        OptionList& layout = m_options[4];
        layout = OptionList{"Plusieurs ecrans", "Bureau etendu, duplique ou ecran principal seul",
                            m_settings.display_layout, sizeof(m_settings.display_layout)};
        layout.Add("extend", "Etendu");
        layout.Add("mirror", "Miroir");
        layout.Add("single", "Principal seul");

        OptionList& primary = m_options[5];
        primary = OptionList{"Ecran principal", "Il porte la barre des taches",
                             m_settings.display_primary, sizeof(m_settings.display_primary)};
        primary.Add("auto", "Auto");
        for (std::size_t index = 0; index < count; ++index) {
            if (outputs[index].connected) primary.Add(outputs[index].name, outputs[index].name);
        }

        OptionList& position = m_options[6];
        position = OptionList{"Position", "Place de la sortie reglee par rapport a l'ecran principal",
                              m_settings.display_position, sizeof(m_settings.display_position)};
        position.Add("right", "A droite");
        position.Add("left", "A gauche");
        position.Add("above", "Au-dessus");
        position.Add("below", "En dessous");

        for (std::size_t list = 0; list < OPTION_LISTS; ++list) page.Add(OptionCard(list));
    }

    void SettingsApplication::OnOption(void* context, ui::Widget&) {
        auto* binding = static_cast<Binding*>(context);
        SettingsApplication& self = *binding->self;
        OptionList& options = self.m_options[binding->first];
        const aura::kernel::lib::StringView value = options.values[binding->second].View();
        std::size_t length = value.Size() < options.capacity - 1 ? value.Size() : options.capacity - 1;
        for (std::size_t index = 0; index < length; ++index) options.field[index] = value[index];
        options.field[length] = '\0';
        // Changer de sortie reglee repart de son mode prefere.
        if (binding->first == 0) config::Assign(self.m_settings.display_mode, aura::kernel::lib::StringView{"preferred"});
        self.Commit();
    }

    void SettingsApplication::OnChoice(void* context, ui::Widget&) {
        auto* binding = static_cast<Binding*>(context);
        binding->self->Select(binding->first, binding->second);
    }

    // ========================================================================
    // FUSEAU HORAIRE
    // ========================================================================

    /// `+1`, `-3`, `+5:30`, `UTC`.
    void ShortOffset(std::int32_t minutes, aura::kernel::lib::BasicText<16>& text) {
        text.Clear();
        if (minutes == 0) {
            text.Append("UTC");
            return;
        }
        text.Append(minutes < 0 ? '-' : '+');
        const std::int32_t absolute = minutes < 0 ? -minutes : minutes;
        text.AppendUnsigned(static_cast<std::uint32_t>(absolute / 60));
        if (absolute % 60 != 0) {
            text.Append(':');
            text.AppendUnsigned(static_cast<std::uint32_t>(absolute % 60));
        }
    }

    ui::NodeBuilder SettingsApplication::ZoneCard() {
        ui::NodeBuilder rows = ui::Column().Gap(6).Justify(ui::Justify::Start);
        ui::NodeBuilder row = ui::Row().Gap(6);
        const std::size_t per_row = Compact() ? 1 : 3;
        const std::size_t count = tz::Count() < MAX_ZONES ? tz::Count() : MAX_ZONES;
        std::size_t in_row = 0;
        for (std::size_t index = 0; index < count; ++index) {
            const tz::Zone& zone = tz::At(index);
            aura::kernel::lib::BasicText<16> offset;
            ShortOffset(zone.offset, offset);
            aura::kernel::lib::BasicText<64> label;
            label.Append(offset.View());
            if (aura::kernel::lib::StringView{zone.city} != offset.View()) {
                label.Append(' ');
                label.Append(zone.city);
            }
            m_zone_bindings[index] = Binding{this, index, 0};
            ui::NodeBuilder button = ui::factory::Button(label.View(), &SettingsApplication::OnZone,
                                                         &m_zone_bindings[index])
                                         .Grow(1);
            if (aura::kernel::lib::StringView{m_settings.timezone} == aura::kernel::lib::StringView{zone.id}) {
                button.Primary().Icon(ui::Glyph::Check);
            }
            row.Add(button);
            if (++in_row == per_row || index + 1 == count) {
                rows.Add(row);
                row = ui::Row().Gap(6);
                in_row = 0;
            }
        }
        std::int32_t minutes = 0;
        (void)tz::OffsetOf(aura::kernel::lib::StringView{m_settings.timezone}, minutes);
        aura::kernel::lib::BasicText<16> offset;
        tz::FormatOffset(minutes, offset);
        aura::kernel::lib::BasicText<128> current;
        current.Append("Actuel : ");
        current.Append(aura::kernel::lib::StringView{m_settings.timezone});
        current.Append(" (");
        current.Append(offset.View());
        current.Append(") - heure normale, sans heure d'ete");
        return Card().Children({
            Title("Fuseau horaire").Margin(0),
            Caption(current.View()),
            rows,
        });
    }

    void SettingsApplication::OnZone(void* context, ui::Widget&) {
        auto* binding = static_cast<Binding*>(context);
        SettingsApplication& self = *binding->self;
        if (binding->first >= tz::Count()) return;
        config::Assign(self.m_settings.timezone, aura::kernel::lib::StringView{tz::At(binding->first).id});
        self.Commit();
    }

    // ========================================================================
    // SAISIES
    // ========================================================================

    ui::NodeBuilder SettingsApplication::Field(InputId id, const char* placeholder) {
        ui::TextInput& input = m_ui.Create<ui::TextInput>();
        input.SetPlaceholder(aura::kernel::lib::StringView{placeholder});
        input.SetPassword(SECRET[id]);
        const bool path = id == PROFILE_IMAGE || id == EDIT_IMAGE;
        input.SetMaxLength(SECRET[id] ? security::MAX_PASSWORD : (path ? 120 : 47));
        input.SetText(m_values[id].View());
        m_input_bindings[id] = Binding{this, id, 0};
        input.SetSubmitCallback(&SettingsApplication::OnSubmit, &m_input_bindings[id]);
        if (m_focus == id) input.SetFocus(true);
        m_inputs[id] = &input;
        return ui::NodeBuilder(input, m_ui).Height(34);
    }

    void SettingsApplication::SyncInputs() {
        for (std::size_t id = 0; id < INPUT_COUNT; ++id) {
            if (m_inputs[id] == nullptr) continue;
            m_values[id].Assign(m_inputs[id]->Text());
            if (m_inputs[id]->HasFocus()) m_focus = id;
        }
    }

    void SettingsApplication::OnBeforeRebuild() {
        // Les widgets sont encore valides : on garde leurs valeurs, puis on
        // efface leurs tampons avant que l'arene ne serve au nouvel arbre.
        SyncInputs();
        if (m_page != nullptr) m_scroll = m_page->ScrollY();
        m_page = nullptr;
        if (m_focus_request != INPUT_COUNT) {
            m_focus = m_focus_request;
            m_focus_request = INPUT_COUNT;
        }
        for (ui::TextInput*& input : m_inputs) {
            if (input != nullptr) input->Wipe();
            input = nullptr;
        }
    }

    void SettingsApplication::ClearValue(InputId id) {
        security::SecureZero(m_values[id].Data(), aura::kernel::lib::BasicText<128>::CAPACITY);
        m_values[id].Clear();
        if (m_inputs[id] != nullptr) m_inputs[id]->Wipe();
    }

    void SettingsApplication::SetValue(InputId id, aura::kernel::lib::StringView text) {
        m_values[id].Assign(text);
        if (m_inputs[id] != nullptr) m_inputs[id]->SetText(text);
    }

    void SettingsApplication::ClearSecrets() {
        for (std::size_t id = 0; id < INPUT_COUNT; ++id) {
            if (SECRET[id]) ClearValue(static_cast<InputId>(id));
        }
    }

    bool SettingsApplication::OnEvent(const ui::Event& event) {
        if (event.type == ui::EventType::MouseDown) {
            for (ui::TextInput* input : m_inputs) {
                if (input != nullptr) input->SetFocus(false);
            }
            m_focus = INPUT_COUNT;
        }
        if (event.type == ui::EventType::KeyDown &&
            event.key == static_cast<std::uint32_t>(ui::Key::Tab)) {
            // Tabulation : champ suivant (ou precedent) dans l'ordre de la page.
            std::size_t built[INPUT_COUNT]{};
            std::size_t count = 0;
            std::size_t position = INPUT_COUNT;
            for (std::size_t id = 0; id < INPUT_COUNT; ++id) {
                if (m_inputs[id] == nullptr) continue;
                if (id == m_focus) position = count;
                built[count++] = id;
            }
            if (count != 0) {
                std::size_t next = 0;
                if (position != INPUT_COUNT) {
                    next = event.shift ? (position + count - 1) % count : (position + 1) % count;
                }
                for (std::size_t index = 0; index < count; ++index) {
                    m_inputs[built[index]]->SetFocus(index == next);
                }
                m_focus = built[next];
                Damage();
                return true;
            }
        }
        const bool handled = WidgetApplication::OnEvent(event);
        SyncInputs();
        if (handled) Damage();
        return handled;
    }

    void SettingsApplication::OnTick(std::uint64_t uptime_ms) {
        (void)uptime_ms;
        if (m_section == Section::Users && m_was_unlocked && !Unlocked()) {
            // Autorisation expiree : la page se referme d'elle-meme.
            m_was_unlocked = false;
            m_selected = NO_ACCOUNT;
            m_selected_name[0] = '\0';
            ClearSecrets();
            m_message.Assign("Autorisation expiree : la gestion des comptes est verrouillee");
            m_message_error = true;
            RequestRebuild();
        }
        if ((m_section == Section::Users || m_section == Section::Profile) &&
            security::Generation() != m_account_generation) {
            // Comptes modifies ailleurs (shell, autre fenetre) : page a jour.
            m_account_generation = security::Generation();
            RequestRebuild();
        }
    }

    void SettingsApplication::OnSubmit(void* context, aura::kernel::lib::StringView value) {
        (void)value;
        auto* binding = static_cast<Binding*>(context);
        SettingsApplication& self = *binding->self;
        self.SyncInputs();
        const auto id = static_cast<InputId>(binding->first);
        const auto next = [&self](InputId current) {
            const auto following = static_cast<InputId>(current + 1);
            if (self.m_inputs[current] != nullptr) self.m_inputs[current]->SetFocus(false);
            if (self.m_inputs[following] != nullptr) self.m_inputs[following]->SetFocus(true);
            self.m_focus = following;
            self.Damage();
        };
        switch (id) {
        case PROFILE_DISPLAY: self.RunAction(ACT_PROFILE_DISPLAY); break;
        case PROFILE_IMAGE: self.RunAction(ACT_PROFILE_IMAGE); break;
        case PROFILE_CONFIRM: self.RunAction(ACT_PROFILE_PASSWORD); break;
        case ADMIN_PASSWORD: self.RunAction(ACT_UNLOCK); break;
        case ADD_CONFIRM: self.RunAction(ACT_ADD); break;
        case EDIT_DISPLAY: self.RunAction(ACT_EDIT_DISPLAY); break;
        case EDIT_IMAGE: self.RunAction(ACT_EDIT_IMAGE); break;
        case EDIT_CONFIRM: self.RunAction(ACT_EDIT_PASSWORD); break;
        case PROFILE_CURRENT:
        case PROFILE_NEW:
        case ADD_NAME:
        case ADD_DISPLAY:
        case ADD_PASSWORD:
        case EDIT_PASSWORD: next(id); break;
        default: break;
        }
    }

    // ========================================================================
    // MESSAGES ET ETAT
    // ========================================================================

    void SettingsApplication::Report(security::Status status, const char* success) {
        if (status == security::Status::Ok) {
            m_message.Assign(aura::kernel::lib::StringView{success});
            m_message_error = false;
        } else if (status == security::Status::Forbidden && m_section == Section::Users && !Unlocked()) {
            m_message.Assign("Autorisation expiree : deverrouillez de nouveau");
            m_message_error = true;
        } else {
            m_message.Assign(aura::kernel::lib::StringView{security::Describe(status)});
            m_message_error = true;
        }
        RequestRebuild();
    }

    ui::NodeBuilder SettingsApplication::MessageLine() {
        ui::NodeBuilder line = ui::factory::Text(m_message.View());
        static_cast<ui::Label&>(line.Target())
            .SetRole(m_message_error ? ui::Role::Danger : ui::Role::Success);
        return line;
    }

    bool SettingsApplication::Unlocked() const {
        return security::GrantAllows(m_grant, security::Permission::ManageUsers);
    }

    void SettingsApplication::ReloadAccounts() {
        m_account_count = 0;
        for (std::size_t index = 0; index < security::MAX_ACCOUNTS; ++index) {
            if (!security::AccountAt(index, m_accounts[m_account_count])) break;
            ++m_account_count;
        }
        m_selected = NO_ACCOUNT;
        for (std::size_t index = 0; index < m_account_count; ++index) {
            if (aura::kernel::lib::StringView{m_accounts[index].name} == aura::kernel::lib::StringView{m_selected_name}) {
                m_selected = index;
            }
        }
        if (m_selected == NO_ACCOUNT) m_selected_name[0] = '\0';
        m_account_generation = security::Generation();
    }

    bool SettingsApplication::SelectedAccount(security::AccountInfo& account) const {
        if (m_selected >= m_account_count) return false;
        account = m_accounts[m_selected];
        return true;
    }

    SettingsApplication::Binding* SettingsApplication::ActionBinding(ActionId id) {
        m_action_bindings[id] = Binding{this, id, 0};
        return &m_action_bindings[id];
    }

    void SettingsApplication::OnAction(void* context, ui::Widget&) {
        auto* binding = static_cast<Binding*>(context);
        binding->self->SyncInputs();
        binding->self->RunAction(binding->first);
    }

    void SettingsApplication::RunAction(std::size_t id) {
        switch (static_cast<ActionId>(id)) {
        case ACT_UNLOCK: Unlock(); break;
        case ACT_LOCK: Lock(); break;
        case ACT_PROFILE_DISPLAY: SaveProfileDisplay(); break;
        case ACT_PROFILE_IMAGE: ImportProfileImage(); break;
        case ACT_PROFILE_PASSWORD: ChangeProfilePassword(); break;
        case ACT_ADD: AddUser(); break;
        case ACT_EDIT_DISPLAY: SaveEditDisplay(); break;
        case ACT_EDIT_IMAGE: ImportEditImage(); break;
        case ACT_EDIT_PASSWORD: ResetEditPassword(); break;
        case ACT_DELETE: DeleteUser(false); break;
        case ACT_DELETE_CONFIRM: DeleteUser(true); break;
        case ACT_DELETE_CANCEL:
            m_confirm_delete = false;
            RequestRebuild();
            break;
        case ACT_COUNT: break;
        }
    }

    // ========================================================================
    // ACTIONS : PROFIL DE LA SESSION
    // ========================================================================

    void SettingsApplication::SaveProfileDisplay() {
        Report(security::ChangeOwnDisplayName(m_values[PROFILE_DISPLAY].View()),
               "Nom affiche enregistre");
    }

    void SettingsApplication::ImportProfileImage() {
        const security::Status status = security::ImportOwnAvatar(m_values[PROFILE_IMAGE].View());
        if (status == security::Status::Ok) ClearValue(PROFILE_IMAGE);
        Report(status, "Image importee : elle apparait a la connexion");
    }

    void SettingsApplication::ChangeProfilePassword() {
        const security::Status status = security::ChangeOwnPassword(
            m_values[PROFILE_CURRENT].View(), m_values[PROFILE_NEW].View(),
            m_values[PROFILE_CONFIRM].View());
        ClearValue(PROFILE_CURRENT);
        ClearValue(PROFILE_NEW);
        ClearValue(PROFILE_CONFIRM);
        if (status != security::Status::Ok) m_focus_request = PROFILE_CURRENT;
        Report(status, "Mot de passe modifie");
    }

    // ========================================================================
    // ACTIONS : ADMINISTRATION
    // ========================================================================

    void SettingsApplication::Unlock() {
        const security::Status status = security::Elevate(
            security::Permission::ManageUsers, aura::kernel::lib::StringView{}, m_values[ADMIN_PASSWORD].View(),
            m_grant);
        ClearValue(ADMIN_PASSWORD);
        if (status != security::Status::Ok) m_focus_request = ADMIN_PASSWORD;
        Report(status, "Gestion des comptes deverrouillee pour 5 minutes");
    }

    void SettingsApplication::Lock() {
        security::RevokeGrant(m_grant);
        m_selected = NO_ACCOUNT;
        m_selected_name[0] = '\0';
        m_confirm_delete = false;
        ClearSecrets();
        Report(security::Status::Ok, "Gestion des comptes verrouillee");
    }

    void SettingsApplication::AddUser() {
        char avatar[8] = "preset0";
        avatar[6] = static_cast<char>('0' + m_account_count % ui::avatar::PRESET_COUNT);
        const security::Status status = security::AddAccount(
            m_grant, m_values[ADD_NAME].View(), m_values[ADD_DISPLAY].View(),
            m_values[ADD_PASSWORD].View(), m_values[ADD_CONFIRM].View(), m_add_role,
            aura::kernel::lib::StringView{avatar});
        ClearValue(ADD_PASSWORD);
        ClearValue(ADD_CONFIRM);
        if (status == security::Status::Ok) {
            // Le nouveau compte est selectionne pour le personnaliser.
            config::Assign(m_selected_name, m_values[ADD_NAME].View());
            SetValue(EDIT_DISPLAY, m_values[ADD_DISPLAY].View());
            ClearValue(ADD_NAME);
            ClearValue(ADD_DISPLAY);
            m_add_role = security::Role::Standard;
        }
        Report(status, "Compte cree");
    }

    void SettingsApplication::SaveEditDisplay() {
        Report(security::SetDisplayName(m_grant, aura::kernel::lib::StringView{m_selected_name},
                                        m_values[EDIT_DISPLAY].View()),
               "Nom affiche modifie");
    }

    void SettingsApplication::ImportEditImage() {
        const security::Status status = security::ImportAvatar(
            m_grant, aura::kernel::lib::StringView{m_selected_name}, m_values[EDIT_IMAGE].View());
        if (status == security::Status::Ok) ClearValue(EDIT_IMAGE);
        Report(status, "Image importee");
    }

    void SettingsApplication::ResetEditPassword() {
        const security::Status status = security::ResetPassword(
            m_grant, aura::kernel::lib::StringView{m_selected_name}, m_values[EDIT_PASSWORD].View(),
            m_values[EDIT_CONFIRM].View());
        ClearValue(EDIT_PASSWORD);
        ClearValue(EDIT_CONFIRM);
        Report(status, "Mot de passe reinitialise");
    }

    void SettingsApplication::DeleteUser(bool confirmed) {
        if (!confirmed) {
            // Premiere etape : demander confirmation, rien n'est supprime.
            m_confirm_delete = true;
            RequestRebuild();
            return;
        }
        m_confirm_delete = false;
        const security::Status status =
            security::RemoveAccount(m_grant, aura::kernel::lib::StringView{m_selected_name});
        if (status == security::Status::Ok) {
            m_selected = NO_ACCOUNT;
            m_selected_name[0] = '\0';
            ClearSecrets();
            // La page raccourcit : retour en haut, ou s'affiche le message.
            m_scroll = 0;
            m_page = nullptr;
        }
        Report(status, "Compte supprime");
    }

    void SettingsApplication::OnSelectAccount(void* context, ui::Widget&) {
        auto* binding = static_cast<Binding*>(context);
        SettingsApplication& self = *binding->self;
        self.SyncInputs();
        self.ClearValue(EDIT_PASSWORD);
        self.ClearValue(EDIT_CONFIRM);
        self.ClearValue(EDIT_IMAGE);
        self.m_confirm_delete = false;
        self.m_message.Clear();
        if (binding->first == self.m_selected || binding->first >= self.m_account_count) {
            self.m_selected = NO_ACCOUNT;
            self.m_selected_name[0] = '\0';
        } else {
            const security::AccountInfo& account = self.m_accounts[binding->first];
            self.m_selected = binding->first;
            config::Assign(self.m_selected_name, aura::kernel::lib::StringView{account.name});
            self.SetValue(EDIT_DISPLAY, aura::kernel::lib::StringView{account.display});
        }
        self.RequestRebuild();
    }

    void SettingsApplication::OnEditRole(void* context, ui::Widget&) {
        auto* binding = static_cast<Binding*>(context);
        SettingsApplication& self = *binding->self;
        self.SyncInputs();
        self.Report(security::SetRole(self.m_grant, aura::kernel::lib::StringView{self.m_selected_name},
                                      ROLES[binding->first % ROLE_COUNT]),
                    "Role modifie");
    }

    void SettingsApplication::OnAddRole(void* context, ui::Widget&) {
        auto* binding = static_cast<Binding*>(context);
        binding->self->SyncInputs();
        binding->self->m_add_role = ROLES[binding->first % ROLE_COUNT];
        binding->self->RequestRebuild();
    }

    // ========================================================================
    // AVATARS
    // ========================================================================

    gfx::Rect<std::int32_t> AvatarBox(gfx::Rect<std::int32_t> bounds) {
        const std::int32_t side = bounds.width < bounds.height ? bounds.width : bounds.height;
        return gfx::Rect<std::int32_t>{bounds.x, bounds.y + (bounds.height - side) / 2, side, side};
    }

    void SettingsApplication::DrawProfileAvatar(void* context, gfx::Canvas& canvas,
                                                gfx::Rect<std::int32_t> bounds, const ui::Theme&) {
        (void)context;
        security::AccountInfo user;
        if (security::CurrentUser(user)) ui::avatar::Draw(canvas, AvatarBox(bounds), user);
    }

    void SettingsApplication::DrawAccountAvatar(void* context, gfx::Canvas& canvas,
                                                gfx::Rect<std::int32_t> bounds, const ui::Theme&) {
        auto* binding = static_cast<Binding*>(context);
        const SettingsApplication& self = *binding->self;
        if (binding->first < self.m_account_count) {
            ui::avatar::Draw(canvas, AvatarBox(bounds), self.m_accounts[binding->first]);
        }
    }

    constexpr std::int32_t PRESET_SIZE = 36;
    constexpr std::int32_t PRESET_STEP = 46;

    void SettingsApplication::DrawPresets(void* context, gfx::Canvas& canvas,
                                          gfx::Rect<std::int32_t> bounds, const ui::Theme& theme) {
        auto* binding = static_cast<Binding*>(context);
        SettingsApplication& self = *binding->self;
        self.m_preset_rects[binding->first] = bounds;
        security::AccountInfo account;
        const bool found = binding->first == 0 ? security::CurrentUser(account)
                                               : self.SelectedAccount(account);
        if (!found) return;
        for (std::size_t index = 0; index < ui::avatar::PRESET_COUNT; ++index) {
            const gfx::Rect<std::int32_t> disc{
                bounds.x + 4 + static_cast<std::int32_t>(index) * PRESET_STEP,
                bounds.y + (bounds.height - PRESET_SIZE) / 2, PRESET_SIZE, PRESET_SIZE};
            ui::avatar::DrawPreset(canvas, disc, index, aura::kernel::lib::StringView{account.display});
            char preset[8] = "preset0";
            preset[6] = static_cast<char>('0' + index);
            if (aura::kernel::lib::StringView{account.avatar} == aura::kernel::lib::StringView{preset}) {
                canvas.DrawCircle({disc.x + PRESET_SIZE / 2, disc.y + PRESET_SIZE / 2},
                                  PRESET_SIZE / 2 + 3, theme.palette.accent, 2);
            }
        }
    }

    bool SettingsApplication::HandlePresets(void* context, const ui::Event& event) {
        auto* binding = static_cast<Binding*>(context);
        SettingsApplication& self = *binding->self;
        const gfx::Rect<std::int32_t> bounds = self.m_preset_rects[binding->first];
        if (event.type != ui::EventType::MouseDown || !bounds.Contains(event.position)) return false;
        const std::int32_t index = (event.position.x - bounds.x - 4) / PRESET_STEP;
        if (index < 0 || index >= static_cast<std::int32_t>(ui::avatar::PRESET_COUNT)) return false;
        char preset[8] = "preset0";
        preset[6] = static_cast<char>('0' + index);
        self.SyncInputs();
        if (binding->first == 0) {
            self.Report(security::ChangeOwnAvatar(aura::kernel::lib::StringView{preset}), "Avatar modifie");
        } else {
            self.Report(security::SetAvatar(self.m_grant, aura::kernel::lib::StringView{self.m_selected_name},
                                            aura::kernel::lib::StringView{preset}),
                        "Avatar modifie");
        }
        return true;
    }

    // ========================================================================
    // PAGES
    // ========================================================================

    void SettingsApplication::ProfilePage(ui::NodeBuilder& page) {
        m_account_generation = security::Generation();
        security::AccountInfo user;
        if (!security::CurrentUser(user)) {
            page.Add(Card().Children({Caption("Aucune session ouverte.")}));
            return;
        }
        if (!m_profile_loaded) {
            m_values[PROFILE_DISPLAY].Assign(aura::kernel::lib::StringView{user.display});
            m_profile_loaded = true;
        }
        aura::kernel::lib::BasicText<96> detail;
        detail.Append(aura::kernel::lib::StringView{user.name});
        detail.Append(" - ");
        detail.Append(security::RoleLabel(user.role));
        page.Add(MessageLine());
        page.Add(Card().Children({ui::Row().Gap(16).AlignItems(ui::Align::Center).Children({
            ui::factory::Canvas(&SettingsApplication::DrawProfileAvatar, nullptr, this)
                .Width(72)
                .Height(72),
            ui::Column().Gap(4).Grow(1).Children({
                Title(aura::kernel::lib::StringView{user.display}).Margin(0),
                Caption(detail.View()),
            }),
        })}));
        page.Add(Card().Children({
            Title("Nom affiche").Margin(0),
            Caption("Visible sur l'ecran de connexion et dans le menu Demarrer"),
            ui::Row().Gap(8).AlignItems(ui::Align::Center).Children({
                Field(PROFILE_DISPLAY, "Nom affiche").Grow(1),
                ui::factory::Button("Enregistrer", &SettingsApplication::OnAction,
                                    ActionBinding(ACT_PROFILE_DISPLAY))
                    .Icon(ui::Glyph::Save),
            }),
        }));
        m_preset_bindings[0] = Binding{this, 0, 0};
        page.Add(Card().Children({
            Title("Avatar").Margin(0),
            Caption("Pastille de couleur, ou image BMP (recadree en 96x96)"),
            ui::factory::Canvas(&SettingsApplication::DrawPresets, &SettingsApplication::HandlePresets,
                                &m_preset_bindings[0])
                .Height(48),
            ui::Row().Gap(8).AlignItems(ui::Align::Center).Children({
                Field(PROFILE_IMAGE, "/chemin/vers/image.bmp").Grow(1),
                ui::factory::Button("Importer l'image", &SettingsApplication::OnAction,
                                    ActionBinding(ACT_PROFILE_IMAGE))
                    .Icon(ui::Glyph::Image),
            }),
        }));
        page.Add(Card().Children({
            Title("Mot de passe").Margin(0),
            Caption("Le mot de passe actuel est toujours demande"),
            Field(PROFILE_CURRENT, "Mot de passe actuel"),
            Field(PROFILE_NEW, "Nouveau mot de passe (4 caracteres minimum)"),
            Field(PROFILE_CONFIRM, "Confirmer le nouveau mot de passe"),
            ui::Row().Justify(ui::Justify::End).Children({
                ui::factory::Button("Changer le mot de passe", &SettingsApplication::OnAction,
                                    ActionBinding(ACT_PROFILE_PASSWORD))
                    .Primary()
                    .Icon(ui::Glyph::Lock),
            }),
        }));
    }

    ui::NodeBuilder SettingsApplication::RoleButtons(security::Role selected, std::size_t first_binding,
                                                     ui::Widget::Action action) {
        ui::NodeBuilder row = ui::Row().Gap(6);
        for (std::size_t index = 0; index < ROLE_COUNT; ++index) {
            Binding& binding = m_role_bindings[first_binding + index];
            binding = Binding{this, index, 0};
            ui::NodeBuilder button =
                ui::factory::Button(security::RoleLabel(ROLES[index]), action, &binding).Grow(1);
            if (ROLES[index] == selected) button.Primary().Icon(ui::Glyph::Check);
            row.Add(button);
        }
        return row;
    }

    ui::NodeBuilder SettingsApplication::RolesCard() {
        return Card().Children({
            Title("Roles et droits").Margin(0),
            Caption("Administrateur : tous les droits, y compris gerer les autres administrateurs."),
            Caption("Co-administrateur : comptes standard et limites, reglages systeme, services,"),
            Caption("   processus et fichiers de /etc et /dev."),
            Caption("Standard : ses propres reglages, les applications, eteindre et redemarrer."),
            Caption("Limite : les applications seulement."),
            Caption("Il reste toujours au moins un administrateur."),
        });
    }

    ui::NodeBuilder SettingsApplication::AccountsCard() {
        aura::kernel::lib::BasicText<64> header;
        header.Append("Comptes (");
        header.AppendUnsigned(m_account_count);
        header.Append(" sur ");
        header.AppendUnsigned(security::MAX_ACCOUNTS);
        header.Append(')');
        ui::NodeBuilder card = Card().Children({Title(header.View()).Margin(0)});
        security::AccountInfo current;
        const bool has_session = security::CurrentUser(current);
        for (std::size_t index = 0; index < m_account_count; ++index) {
            const security::AccountInfo& account = m_accounts[index];
            aura::kernel::lib::BasicText<96> detail;
            detail.Append(aura::kernel::lib::StringView{account.name});
            detail.Append(" - ");
            detail.Append(security::RoleLabel(account.role));
            if (has_session && aura::kernel::lib::StringView{account.name} == aura::kernel::lib::StringView{current.name}) {
                detail.Append(" - session ouverte");
            }
            m_avatar_bindings[index] = Binding{this, index, 0};
            m_account_bindings[index] = Binding{this, index, 0};
            const bool selected = index == m_selected;
            ui::NodeBuilder button =
                ui::factory::Button(selected ? "Fermer" : "Gerer", &SettingsApplication::OnSelectAccount,
                                    &m_account_bindings[index])
                    .Icon(selected ? ui::Glyph::Close : ui::Glyph::Edit);
            if (selected) button.Primary();
            card.Add(ui::Row().Gap(12).AlignItems(ui::Align::Center).Children({
                ui::factory::Canvas(&SettingsApplication::DrawAccountAvatar, nullptr,
                                    &m_avatar_bindings[index])
                    .Width(40)
                    .Height(40),
                ui::Column().Gap(2).Grow(1).Children({
                    ui::factory::Text(aura::kernel::lib::StringView{account.display}).Bold(),
                    Caption(detail.View()),
                }),
                button,
            }));
        }
        return card;
    }

    ui::NodeBuilder SettingsApplication::EditCard(const security::AccountInfo& account) {
        aura::kernel::lib::BasicText<96> title;
        title.Append("Modifier : ");
        title.Append(aura::kernel::lib::StringView{account.display});
        aura::kernel::lib::BasicText<96> identifier;
        identifier.Append("Identifiant : ");
        identifier.Append(aura::kernel::lib::StringView{account.name});
        identifier.Append(" (non modifiable)");
        security::AccountInfo current;
        const bool is_current = security::CurrentUser(current) &&
                                aura::kernel::lib::StringView{current.name} == aura::kernel::lib::StringView{account.name};
        m_preset_bindings[1] = Binding{this, 1, 0};

        ui::NodeBuilder card = Card().Children({
            Title(title.View()).Margin(0),
            Caption(identifier.View()),
            ui::Row().Gap(8).AlignItems(ui::Align::Center).Children({
                Field(EDIT_DISPLAY, "Nom affiche").Grow(1),
                ui::factory::Button("Renommer", &SettingsApplication::OnAction,
                                    ActionBinding(ACT_EDIT_DISPLAY))
                    .Icon(ui::Glyph::Save),
            }),
            ui::factory::Text("Role").Bold(),
            RoleButtons(account.role, 0, &SettingsApplication::OnEditRole),
            ui::factory::Text("Avatar").Bold(),
            ui::factory::Canvas(&SettingsApplication::DrawPresets, &SettingsApplication::HandlePresets,
                                &m_preset_bindings[1])
                .Height(48),
            ui::Row().Gap(8).AlignItems(ui::Align::Center).Children({
                Field(EDIT_IMAGE, "/chemin/vers/image.bmp").Grow(1),
                ui::factory::Button("Importer l'image", &SettingsApplication::OnAction,
                                    ActionBinding(ACT_EDIT_IMAGE))
                    .Icon(ui::Glyph::Image),
            }),
            ui::factory::Text("Reinitialiser le mot de passe").Bold(),
            Field(EDIT_PASSWORD, "Nouveau mot de passe"),
            Field(EDIT_CONFIRM, "Confirmer le mot de passe"),
            ui::Row().Justify(ui::Justify::End).Children({
                ui::factory::Button("Definir le mot de passe", &SettingsApplication::OnAction,
                                    ActionBinding(ACT_EDIT_PASSWORD))
                    .Icon(ui::Glyph::Lock),
            }),
        });

        if (is_current) {
            card.Add(Caption("Le compte de la session ouverte ne peut pas etre supprime ici."));
        } else if (m_confirm_delete) {
            aura::kernel::lib::BasicText<128> warning;
            warning.Append("Supprimer definitivement ");
            warning.Append(aura::kernel::lib::StringView{account.name});
            warning.Append(" et son avatar ?");
            ui::NodeBuilder line = ui::factory::Text(warning.View());
            static_cast<ui::Label&>(line.Target()).SetRole(ui::Role::Danger);
            card.Add(line);
            card.Add(ui::Row().Gap(8).Justify(ui::Justify::End).Children({
                ui::factory::Button("Annuler", &SettingsApplication::OnAction,
                                    ActionBinding(ACT_DELETE_CANCEL))
                    .Flat(),
                ui::factory::Button("Supprimer", &SettingsApplication::OnAction,
                                    ActionBinding(ACT_DELETE_CONFIRM))
                    .Primary()
                    .Icon(ui::Glyph::Trash),
            }));
        } else {
            card.Add(ui::Row().Justify(ui::Justify::End).Children({
                ui::factory::Button("Supprimer le compte", &SettingsApplication::OnAction,
                                    ActionBinding(ACT_DELETE))
                    .Icon(ui::Glyph::Trash),
            }));
        }
        return card;
    }

    ui::NodeBuilder SettingsApplication::AddCard() {
        return Card().Children({
            Title("Ajouter un utilisateur").Margin(0),
            Caption("Identifiant : minuscules, chiffres, - et _ (32 caracteres au plus)"),
            Field(ADD_NAME, "Identifiant (ex. marie)"),
            Field(ADD_DISPLAY, "Nom affiche (ex. Marie Dupont)"),
            Field(ADD_PASSWORD, "Mot de passe initial (4 caracteres minimum)"),
            Field(ADD_CONFIRM, "Confirmer le mot de passe"),
            ui::factory::Text("Role").Bold(),
            RoleButtons(m_add_role, ROLE_COUNT, &SettingsApplication::OnAddRole),
            ui::Row().Justify(ui::Justify::End).Children({
                ui::factory::Button("Creer le compte", &SettingsApplication::OnAction,
                                    ActionBinding(ACT_ADD))
                    .Primary()
                    .Icon(ui::Glyph::Plus),
            }),
        });
    }

    void SettingsApplication::UsersPage(ui::NodeBuilder& page) {
        page.Add(MessageLine());
        m_was_unlocked = Unlocked();
        ReloadAccounts();
        if (!m_was_unlocked) {
            page.Add(Card().Children({
                Title("Zone protegee").Margin(0),
                Caption("Gerer les comptes exige le mot de passe d'un administrateur"),
                Caption("ou d'un co-administrateur, redemande apres 5 minutes."),
                ui::Row().Gap(8).AlignItems(ui::Align::Center).Children({
                    Field(ADMIN_PASSWORD, "Mot de passe administrateur").Grow(1),
                    ui::factory::Button("Deverrouiller", &SettingsApplication::OnAction,
                                        ActionBinding(ACT_UNLOCK))
                        .Primary()
                        .Icon(ui::Glyph::Lock),
                }),
            }));
            page.Add(RolesCard());
            return;
        }
        const auto now = static_cast<std::uint64_t>(aura::kernel::sys::UptimeMs().value);
        const std::uint64_t left = m_grant.expires_ms > now ? m_grant.expires_ms - now : 0;
        aura::kernel::lib::BasicText<128> header;
        header.Append("Deverrouille par ");
        header.Append(aura::kernel::lib::StringView{m_grant.actor});
        header.Append(" (");
        header.Append(security::RoleLabel(m_grant.role));
        header.Append(") - expire dans ");
        header.AppendUnsigned(static_cast<std::uint32_t>((left + 59999) / 60000));
        header.Append(" min");
        page.Add(Card().Children({ui::Row().Gap(12).AlignItems(ui::Align::Center).Children({
            ui::Column().Gap(2).Grow(1).Children({
                Title("Gestion des comptes").Margin(0),
                Caption(header.View()),
            }),
            ui::factory::Button("Verrouiller", &SettingsApplication::OnAction, ActionBinding(ACT_LOCK))
                .Icon(ui::Glyph::Lock),
        })}));
        page.Add(AccountsCard());
        security::AccountInfo selected;
        if (SelectedAccount(selected)) page.Add(EditCard(selected));
        page.Add(AddCard());
        page.Add(RolesCard());
    }

} /* namespace */

AURA_APPLICATION(settings, "Parametres",
                 "Theme, fond d'ecran, disposition, clavier, langue et horloge", "",
                 SettingsApplication);
