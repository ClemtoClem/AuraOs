#include "ui/greeter.hpp"

#include "config/settings.hpp"
#include "config/timezone.hpp"
#include "security/password.hpp"
#include "security/sha512.hpp"
#include "service/display_config.hpp"
#include "sys/abi.hpp"
#include "ui/avatar.hpp"
#include "ui/icons.hpp"
#include "version.hpp"

namespace aura::ui {

namespace {

    using Rect = gfx::Rect<std::int32_t>;
    using Point = gfx::Point<std::int32_t>;

    constexpr std::int32_t CARD_WIDTH = 640;
    constexpr std::int32_t LOGIN_WIDTH = 380;
    constexpr std::int32_t AVATAR_DISC = 40;
    constexpr std::int32_t USER_TILE = 92;

    /// Decalage court : `+1`, `-3`, `+5:30`.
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

    template <std::size_t Capacity>
    void Store(char (&field)[Capacity], aura::kernel::lib::StringView value) {
        config::Assign(field, value);
    }

} /* namespace */

Greeter::Greeter(Desktop& desktop, const Theme& theme)
    : m_desktop(desktop), m_theme(theme), m_ui(m_arena, sizeof(m_arena), theme) {}

const char* Greeter::T(const char* french, const char* english) const {
    return aura::kernel::lib::StringView{m_language} == aura::kernel::lib::StringView{"en"} ? english : french;
}

Greeter::Binding& Greeter::Bind(std::size_t value) {
    if (m_binding_count >= sizeof(m_bindings) / sizeof(m_bindings[0])) {
        return m_bindings[sizeof(m_bindings) / sizeof(m_bindings[0]) - 1];
    }
    Binding& binding = m_bindings[m_binding_count++];
    binding = Binding{this, value};
    return binding;
}

void Greeter::SetTheme(const Theme& theme) {
    m_theme = theme;
    RequestRebuild();
    Invalidate();
}

void Greeter::SetClock(aura::kernel::lib::StringView time, aura::kernel::lib::StringView date) {
    if (m_time.View() == time && m_date.View() == date) return;
    m_time.Assign(time);
    m_date.Assign(date);
    if (m_mode == Mode::Login || m_mode == Mode::Lock) {
        RequestRebuild();
        Invalidate();
    }
}

void Greeter::Invalidate() {
    if (m_area.width > 0) {
        m_desktop.Invalidate(m_area);
    } else {
        m_desktop.InvalidateAll();
    }
}

// ============================================================================
// ENCHAINEMENT
// ============================================================================

void Greeter::BeginBoot(bool english) {
    namespace boot = aura::kernel::gfx::boot;
    static_assert(boot::STEP_COUNT <= MAX_BOOT_STEPS);
    m_mode = Mode::Boot;
    m_step_count = boot::STEP_COUNT;
    for (std::size_t index = 0; index < m_step_count; ++index) {
        m_steps[index] = english ? boot::STEPS_EN[index] : boot::STEPS_FR[index];
    }
    // Le noyau a fini son etape et laisse la barre a sa part : on repart de
    // la, sur la meme image.
    m_step = boot::FIRST_USER_STEP;
    m_progress = boot::KERNEL_SHARE;
    m_progress_target = boot::KERNEL_SHARE;
    m_boot_finished = false;
    m_boot_complete_at = 0;
    const config::SystemSettings settings = config::Current();
    Store(m_language, aura::kernel::lib::StringView{settings.language});
    RequestRebuild();
    m_desktop.InvalidateAll();
}

void Greeter::SetBootStep(std::size_t index, aura::kernel::lib::StringView detail) {
    namespace boot = aura::kernel::gfx::boot;
    if (m_mode != Mode::Boot || m_step_count == 0) return;
    const std::size_t step = boot::FIRST_USER_STEP + index;
    m_step = step < m_step_count ? step : m_step_count - 1;
    m_detail.Assign(detail);
    // L'etape en cours compte pour moitie : la barre avance pendant le travail.
    m_progress_target = boot::StepProgress(m_step, m_step_count);
    Invalidate();
}

void Greeter::FinishBoot() {
    m_boot_finished = true;
    m_progress_target = 1000;
}

void Greeter::ShowSetup() {
    m_mode = Mode::Setup;
    m_page = SetupPage::Language;
    const config::SystemSettings settings = config::Current();
    Store(m_language, aura::kernel::lib::StringView{settings.language});
    Store(m_keyboard, aura::kernel::lib::StringView{settings.keyboard});
    if (aura::kernel::lib::StringView{settings.timezone} != aura::kernel::lib::StringView{"UTC"}) {
        Store(m_zone, aura::kernel::lib::StringView{settings.timezone});
    } else if (aura::kernel::lib::StringView{m_language} == aura::kernel::lib::StringView{"fr"}) {
        Store(m_zone, aura::kernel::lib::StringView{"Europe/Paris"});
    }
    Store(m_mode_choice, aura::kernel::lib::StringView{settings.display_mode});
    m_error.Clear();
    m_focus = 0;
    RequestRebuild();
    m_desktop.InvalidateAll();
}

void Greeter::ShowLogin() {
    m_mode = Mode::Login;
    const config::SystemSettings settings = config::Current();
    Store(m_language, aura::kernel::lib::StringView{settings.language});
    ReloadAccounts();
    m_password.Clear();
    m_error.Clear();
    m_focus = 0;
    m_auth_pending = false;
    RequestRebuild();
    m_desktop.InvalidateAll();
}

void Greeter::ShowLock() {
    m_mode = Mode::Lock;
    const config::SystemSettings settings = config::Current();
    Store(m_language, aura::kernel::lib::StringView{settings.language});
    ReloadAccounts();
    security::AccountInfo current;
    if (security::CurrentUser(current)) {
        for (std::size_t index = 0; index < m_account_count; ++index) {
            if (aura::kernel::lib::StringView{m_accounts[index].name} == aura::kernel::lib::StringView{current.name}) {
                m_selected = index;
            }
        }
    }
    m_password.Clear();
    m_error.Clear();
    m_focus = 0;
    m_auth_pending = false;
    RequestRebuild();
    m_desktop.InvalidateAll();
}

void Greeter::ReloadAccounts() {
    m_account_count = 0;
    for (std::size_t index = 0; index < security::MAX_ACCOUNTS; ++index) {
        if (!security::AccountAt(index, m_accounts[m_account_count])) break;
        ++m_account_count;
    }
    if (m_selected >= m_account_count) m_selected = 0;
}

void Greeter::ReloadModes() {
    namespace display = service::display;
    m_mode_count = 0;
    aura::kernel::gfx::OutputInfo output;
    bool found = false;
    for (std::uint32_t index = 0; index < aura::kernel::gfx::MAX_OUTPUTS && !found; ++index) {
        if (aura::kernel::sys::OutputAt(index, output).value == 0) break;
        found = output.connected;
    }
    if (!found) return;
    aura::kernel::lib::BasicText<24> preferred;
    display::FormatMode(display::PreferredMode(output), preferred);
    m_mode_values[m_mode_count].Assign("preferred");
    m_mode_labels[m_mode_count].Assign(T("Preferee ", "Preferred "));
    m_mode_labels[m_mode_count].Append('(');
    m_mode_labels[m_mode_count].Append(preferred.View());
    m_mode_labels[m_mode_count].Append(')');
    ++m_mode_count;
    for (std::size_t index = 0; index < output.edid.mode_count && m_mode_count < 10; ++index) {
        aura::kernel::lib::BasicText<24> mode;
        display::FormatMode(output.edid.modes[index], mode);
        bool duplicate = false;
        for (std::size_t seen = 1; seen < m_mode_count; ++seen) {
            if (m_mode_values[seen].View() == mode.View()) duplicate = true;
        }
        if (duplicate) continue;
        m_mode_values[m_mode_count].Assign(mode.View());
        m_mode_labels[m_mode_count].Assign(mode.View());
        ++m_mode_count;
    }
}

// ============================================================================
// CONSTRUCTION
// ============================================================================

NodeBuilder Greeter::Card(std::int32_t width) const {
    return Column()
        .Justify(Justify::Start)
        .Padding(24)
        .Gap(12)
        .Radius(16)
        .Width(width)
        .Background(m_theme.palette.surface.WithAlpha(236))
        .Border(m_theme.palette.border.WithAlpha(180));
}

NodeBuilder Greeter::Caption(aura::kernel::lib::StringView text) const {
    NodeBuilder caption = factory::Text(text);
    static_cast<Label&>(caption.Target()).SetRole(Role::Dim);
    return caption;
}

NodeBuilder Greeter::Choice(aura::kernel::lib::StringView label, bool selected, Widget::Action action,
                            Binding& binding) const {
    NodeBuilder button = factory::Button(label, action, &binding).Grow(1);
    if (selected) button.Primary().Icon(Glyph::Check);
    return button;
}

TextInput& Greeter::Input(aura::kernel::lib::StringView placeholder, aura::kernel::lib::BasicText<128>& value, bool password) {
    TextInput& input = m_ui.Create<TextInput>();
    input.SetPlaceholder(placeholder);
    input.SetText(value.View());
    input.SetPassword(password);
    input.SetMaxLength(password ? security::MAX_PASSWORD : 47);
    input.SetSubmitCallback(&Greeter::OnSubmit, this);
    input.SetHeight(Dimension::Px(38));
    if (m_input_count < MAX_INPUTS) {
        m_inputs[m_input_count] = &input;
        m_input_values[m_input_count] = &value;
        ++m_input_count;
    }
    return input;
}

NodeBuilder Greeter::ErrorLine() {
    NodeBuilder line = factory::Text(m_error.View());
    static_cast<Label&>(line.Target()).SetRole(m_auth_pending ? Role::Dim : Role::Danger);
    return line;
}

void Greeter::Rebuild() {
    m_rebuild = false;
    // Les valeurs sont deja recopiees apres chaque evenement : on n'en relit
    // pas ici (un champ efface par programme reviendrait). Les anciens champs
    // sont essuyes avant que l'arene ne soit reutilisee.
    for (std::size_t index = 0; index < m_input_count; ++index) {
        if (m_inputs[index] != nullptr) m_inputs[index]->Wipe();
        m_inputs[index] = nullptr;
        m_input_values[index] = nullptr;
    }
    m_input_count = 0;
    const BuildScope scope(m_ui);
    m_ui.Reset();
    m_ui.SetTheme(m_theme);
    m_binding_count = 0;

    NodeBuilder root = Column().Justify(Justify::Center).AlignItems(Align::Center).Gap(16).Padding(24);
    switch (m_mode) {
    case Mode::Boot: break;  // dessine directement, voir DrawBoot
    case Mode::Setup: BuildSetup(root); break;
    case Mode::Login:
    case Mode::Lock: BuildLogin(root); break;
    }
    m_ui.Root(root);
    if (m_input_count != 0) FocusInput(m_focus < m_input_count ? m_focus : 0);
}

void Greeter::BuildSetup(NodeBuilder& root) {
    const auto page = static_cast<std::size_t>(m_page);
    constexpr const char* FRENCH[] = {"Langue", "Region", "Ecran", "Compte"};
    constexpr const char* ENGLISH[] = {"Language", "Region", "Display", "Account"};
    aura::kernel::lib::BasicText<96> header;
    header.Append(T("Configuration - etape ", "Setup - step "));
    header.AppendUnsigned(page + 1);
    header.Append(T(" sur 4 : ", " of 4: "));
    header.Append(T(FRENCH[page], ENGLISH[page]));

    NodeBuilder card = Card(CARD_WIDTH);
    card.Add(Caption(header.View()));
    ProgressBar& bar = m_ui.Create<ProgressBar>();
    bar.SetValue(static_cast<std::uint32_t>((page + 1) * 25));
    card.Add(NodeBuilder(bar, m_ui).Height(6));

    switch (m_page) {
    case SetupPage::Language: card.Add(SetupLanguage()); break;
    case SetupPage::Region: card.Add(SetupRegion()); break;
    case SetupPage::Display: card.Add(SetupDisplay()); break;
    default: card.Add(SetupAccount()); break;
    }

    card.Add(ErrorLine());
    NodeBuilder navigation = Row().Gap(8).Justify(Justify::End);
    if (m_page != SetupPage::Language) {
        navigation.Add(factory::Button(T("Precedent", "Back"), &Greeter::OnPrevious, this)
                           .Icon(Glyph::Left)
                           .Flat());
    }
    navigation.Add(factory::Spacer().Grow(1));
    if (m_page == SetupPage::Account) {
        navigation.Add(factory::Button(m_auth_pending ? T("Creation...", "Creating...")
                                                      : T("Creer le compte et terminer",
                                                          "Create account and finish"),
                                       &Greeter::OnFinish, this)
                           .Primary()
                           .Icon(Glyph::Check)
                           .Enabled(!m_auth_pending));
    } else {
        navigation.Add(factory::Button(T("Suivant", "Next"), &Greeter::OnNext, this)
                           .Primary()
                           .Icon(Glyph::Right));
    }
    card.Add(navigation);
    root.Add(card);
}

NodeBuilder Greeter::SetupLanguage() {
    NodeBuilder column = Column().Gap(10).Justify(Justify::Start);
    Label& title = m_ui.Create<Label>(aura::kernel::lib::StringView{T("Bienvenue sur AuraOS", "Welcome to AuraOS")});
    title.SetBold(true);
    column.Add(NodeBuilder(title, m_ui).FontSize(32));
    column.Add(Caption(T("Choisissez la langue de l'interface et la disposition du clavier.",
                         "Choose the interface language and the keyboard layout.")));
    const bool english = aura::kernel::lib::StringView{m_language} == aura::kernel::lib::StringView{"en"};
    column.Add(Row().Gap(8).Children({
        Choice("Francais", !english, &Greeter::OnLanguage, Bind(0)),
        Choice("English", english, &Greeter::OnLanguage, Bind(1)),
    }));
    column.Add(Caption(T("Clavier", "Keyboard")));
    const bool qwerty = aura::kernel::lib::StringView{m_keyboard} == aura::kernel::lib::StringView{"qwerty"};
    column.Add(Row().Gap(8).Children({
        Choice(T("AZERTY (France)", "AZERTY (French)"), !qwerty, &Greeter::OnKeyboard, Bind(0)),
        Choice(T("QWERTY (Etats-Unis)", "QWERTY (US)"), qwerty, &Greeter::OnKeyboard, Bind(1)),
    }));
    return column;
}

NodeBuilder Greeter::SetupRegion() {
    namespace tz = config::timezone;
    NodeBuilder column = Column().Gap(6).Justify(Justify::Start);
    column.Add(factory::Text(T("Fuseau horaire", "Time zone")).Bold());
    column.Add(Caption(T("Heure normale de la zone, sans passage a l'heure d'ete.",
                         "Standard time of the zone, without daylight saving.")));
    NodeBuilder row = Row().Gap(6);
    std::size_t in_row = 0;
    for (std::size_t index = 0; index < tz::Count(); ++index) {
        const tz::Zone& zone = tz::At(index);
        aura::kernel::lib::BasicText<16> offset;
        ShortOffset(zone.offset, offset);
        aura::kernel::lib::BasicText<48> label;
        label.Append(offset.View());
        if (aura::kernel::lib::StringView{zone.city} != offset.View()) {
            label.Append(' ');
            label.Append(zone.city);
        }
        const bool selected = aura::kernel::lib::StringView{m_zone} == aura::kernel::lib::StringView{zone.id};
        row.Add(Choice(label.View(), selected, &Greeter::OnZone, Bind(index)));
        if (++in_row == 3 || index + 1 == tz::Count()) {
            column.Add(row);
            row = Row().Gap(6);
            in_row = 0;
        }
    }
    return column;
}

NodeBuilder Greeter::SetupDisplay() {
    ReloadModes();
    NodeBuilder column = Column().Gap(8).Justify(Justify::Start);
    column.Add(factory::Text(T("Resolution de l'ecran", "Screen resolution")).Bold());
    if (m_mode_count == 0) {
        column.Add(Caption(T("Resolution fixee par le chargeur de demarrage.",
                             "Resolution set by the boot loader.")));
        return column;
    }
    column.Add(Caption(T("Appliquee immediatement, conservee au redemarrage.",
                         "Applied immediately and kept after a restart.")));
    NodeBuilder row = Row().Gap(6);
    for (std::size_t index = 0; index < m_mode_count; ++index) {
        const bool selected = aura::kernel::lib::StringView{m_mode_choice} == m_mode_values[index].View();
        row.Add(Choice(m_mode_labels[index].View(), selected, &Greeter::OnMode, Bind(index)));
        if ((index + 1) % 3 == 0 || index + 1 == m_mode_count) {
            column.Add(row);
            row = Row().Gap(6);
        }
    }
    return column;
}

NodeBuilder Greeter::SetupAccount() {
    NodeBuilder column = Column().Gap(8).Justify(Justify::Start);
    column.Add(factory::Text(T("Votre compte", "Your account")).Bold());
    column.Add(Caption(T("Ce premier compte administre la machine.",
                         "This first account administers the machine.")));
    column.Add(factory::Canvas(&Greeter::DrawAvatars, &Greeter::HandleAvatars, this)
                   .Height(AVATAR_DISC + 8));
    column.Add(NodeBuilder(Input(T("Nom affiche (ex. Marie Dupont)", "Display name (e.g. Mary Smith)"),
                                 m_display, false),
                           m_ui));
    column.Add(NodeBuilder(Input(T("Identifiant (ex. marie)", "User name (e.g. mary)"), m_username,
                                 false),
                           m_ui));
    column.Add(NodeBuilder(Input(T("Mot de passe (4 caracteres minimum)", "Password (at least 4 characters)"),
                                 m_password, true),
                           m_ui));
    column.Add(NodeBuilder(Input(T("Confirmer le mot de passe", "Confirm the password"), m_confirmation,
                                 true),
                           m_ui));
    return column;
}

void Greeter::BuildLogin(NodeBuilder& root) {
    Label& time = m_ui.Create<Label>(m_time.View());
    time.SetCentered(true);
    time.SetBold(true);
    root.Add(NodeBuilder(time, m_ui).Width(LOGIN_WIDTH).FontSize(64));
    root.Add(Caption(m_date.View()));

    NodeBuilder card = Card(LOGIN_WIDTH).AlignItems(Align::Stretch);
    if (m_mode == Mode::Login && m_account_count > 1) {
        card.Add(factory::Canvas(&Greeter::DrawUsers, &Greeter::HandleUsers, this).Height(USER_TILE));
    }
    card.Add(factory::Canvas(&Greeter::DrawSelectedUser, nullptr, this).Height(104));
    if (m_account_count != 0) {
        const security::AccountInfo& user = m_accounts[m_selected];
        Label& name = m_ui.Create<Label>(aura::kernel::lib::StringView{user.display});
        name.SetCentered(true);
        card.Add(NodeBuilder(name, m_ui).FontSize(32));
        Label& detail = m_ui.Create<Label>(aura::kernel::lib::StringView{m_mode == Mode::Lock
                                                                ? T("Session verrouillee", "Session locked")
                                                                : security::RoleLabel(user.role)});
        detail.SetCentered(true);
        detail.SetRole(Role::Dim);
        card.Add(NodeBuilder(detail, m_ui));
    }
    card.Add(NodeBuilder(Input(T("Mot de passe", "Password"), m_password, true), m_ui));
    card.Add(ErrorLine());
    card.Add(factory::Button(m_auth_pending ? T("Verification...", "Checking...")
                                            : (m_mode == Mode::Lock ? T("Deverrouiller", "Unlock")
                                                                    : T("Se connecter", "Sign in")),
                             &Greeter::OnLogin, this)
                 .Primary()
                 .Icon(Glyph::Right)
                 .Enabled(!m_auth_pending));
    if (m_mode == Mode::Lock) {
        card.Add(factory::Button(T("Changer d'utilisateur", "Switch user"), &Greeter::OnSwitchUser, this)
                     .Icon(Glyph::Users)
                     .Flat());
    }
    root.Add(card);

    root.Add(Row().Gap(8).Children({
        factory::Button(T("Redemarrer", "Restart"), &Greeter::OnPower, &Bind(1)).Icon(Glyph::Restart).Flat(),
        factory::Button(T("Eteindre", "Shut down"), &Greeter::OnPower, &Bind(0)).Icon(Glyph::Power).Flat(),
    }));
}

// ============================================================================
// DESSINS PERSONNALISES
// ============================================================================

aura::kernel::gfx::boot::Layout Greeter::BootLayout() const {
    return aura::kernel::gfx::boot::Compute(m_area.width, m_area.height, m_step_count);
}

void Greeter::DrawBoot(gfx::Canvas& canvas, Rect area) const {
    namespace boot = aura::kernel::gfx::boot;
    if (area.width <= 0 || area.height <= 0) return;
    const std::int32_t width = area.width < boot::MAX_WIDTH ? area.width : boot::MAX_WIDTH;
    const boot::Layout layout = boot::Compute(width, area.height, m_step_count);
    boot::State state;
    state.steps = m_steps;
    state.step_count = m_step_count;
    state.current = m_step;
    state.finished = m_boot_finished && m_progress >= 1000;
    state.progress = m_progress;
    state.detail = m_detail.CStr();

    // Seules les lignes de la zone a recomposer sont calculees.
    std::int32_t first = 0;
    std::int32_t last = area.height;
    const Rect clip = canvas.ClipRect();
    if (!clip.Empty()) {
        if (clip.y - area.y > first) first = clip.y - area.y;
        if (clip.Bottom() - area.y < last) last = clip.Bottom() - area.y;
    }
    static std::uint32_t row[boot::MAX_WIDTH];
    for (std::int32_t y = first; y < last; ++y) {
        boot::RenderRow(row, layout, state, y);
        canvas.DrawPixels(row, width, 1, Rect{area.x, area.y + y, width, 1});
    }
}

void Greeter::DrawAvatars(void* context, gfx::Canvas& canvas, Rect bounds, const Theme& theme) {
    auto* self = static_cast<Greeter*>(context);
    self->m_avatar_rect = bounds;
    const aura::kernel::lib::StringView label = self->m_display.Empty() ? aura::kernel::lib::StringView{"?"} : self->m_display.View();
    for (std::size_t index = 0; index < avatar::PRESET_COUNT; ++index) {
        const Rect disc{bounds.x + 4 + static_cast<std::int32_t>(index) * (AVATAR_DISC + 12), bounds.y + 4,
                        AVATAR_DISC, AVATAR_DISC};
        avatar::DrawPreset(canvas, disc, index, label);
        if (index == self->m_avatar) {
            canvas.DrawCircle({disc.x + AVATAR_DISC / 2, disc.y + AVATAR_DISC / 2}, AVATAR_DISC / 2 + 3,
                              theme.palette.accent, 2);
        }
    }
}

bool Greeter::HandleAvatars(void* context, const Event& event) {
    auto* self = static_cast<Greeter*>(context);
    if (event.type != EventType::MouseDown || !self->m_avatar_rect.Contains(event.position)) return false;
    const std::int32_t index = (event.position.x - self->m_avatar_rect.x - 4) / (AVATAR_DISC + 12);
    if (index < 0 || index >= static_cast<std::int32_t>(avatar::PRESET_COUNT)) return false;
    self->SelectAvatar(static_cast<std::size_t>(index));
    return true;
}

void Greeter::DrawUsers(void* context, gfx::Canvas& canvas, Rect bounds, const Theme& theme) {
    auto* self = static_cast<Greeter*>(context);
    self->m_users_rect = bounds;
    const auto count = static_cast<std::int32_t>(self->m_account_count);
    const std::int32_t tile = 76;
    const std::int32_t total = count * tile;
    const std::int32_t left = bounds.x + (bounds.width - total) / 2;
    for (std::int32_t index = 0; index < count; ++index) {
        const Rect cell{left + index * tile, bounds.y, tile, bounds.height};
        const bool selected = static_cast<std::size_t>(index) == self->m_selected;
        if (selected) canvas.FillRoundedRect(cell.Inset(2), 10, theme.palette.selection.WithAlpha(120));
        avatar::Draw(canvas, Rect{cell.x + (tile - 44) / 2, cell.y + 8, 44, 44},
                     self->m_accounts[index]);
        // Identifiant centre, raccourci s'il deborde de sa case.
        aura::kernel::lib::BasicText<40> label;
        const aura::kernel::lib::StringView name{self->m_accounts[index].name};
        const std::size_t fits = static_cast<std::size_t>((tile - 8) / 8);
        if (name.Size() <= fits) {
            label.Append(name);
        } else {
            label.Append(name.Sub(0, fits - 2));
            label.Append("..");
        }
        const std::int32_t width = gfx::Canvas::TextWidth(label.View());
        canvas.DrawTextClipped(cell.Inset(2), cell.x + (tile - width) / 2, cell.y + 60, label.View(),
                               selected ? theme.palette.text : theme.palette.text_dim);
    }
}

bool Greeter::HandleUsers(void* context, const Event& event) {
    auto* self = static_cast<Greeter*>(context);
    if (event.type != EventType::MouseDown || !self->m_users_rect.Contains(event.position)) return false;
    const auto count = static_cast<std::int32_t>(self->m_account_count);
    const std::int32_t tile = 76;
    const std::int32_t left = self->m_users_rect.x + (self->m_users_rect.width - count * tile) / 2;
    const std::int32_t index = (event.position.x - left) / tile;
    if (event.position.x < left || index < 0 || index >= count) return false;
    self->SelectUser(static_cast<std::size_t>(index));
    return true;
}

void Greeter::DrawSelectedUser(void* context, gfx::Canvas& canvas, Rect bounds, const Theme& theme) {
    auto* self = static_cast<Greeter*>(context);
    const Rect disc{bounds.x + (bounds.width - 96) / 2, bounds.y + 4, 96, 96};
    canvas.FillCircle({disc.x + 48, disc.y + 48}, 51, theme.palette.border.WithAlpha(140));
    if (self->m_account_count == 0) {
        avatar::DrawPreset(canvas, disc, 7, "?");
        return;
    }
    avatar::Draw(canvas, disc, self->m_accounts[self->m_selected]);
}

// ============================================================================
// OVERLAY
// ============================================================================

void Greeter::Draw(gfx::Canvas& canvas, const Theme& theme, Rect area) {
    (void)theme;
    if (area.width != m_area.width || area.height != m_area.height || area.x != m_area.x ||
        area.y != m_area.y) {
        m_area = area;
    }
    if (m_rebuild) Rebuild();
    if (m_mode == Mode::Boot) {
        // L'image du noyau, au pixel pres : la transition ne se voit pas.
        DrawBoot(canvas, area);
        return;
    }
    m_ui.Render(canvas, area);
    // Le message d'attente est a l'ecran : le hachage peut commencer.
    if (m_auth_pending && !m_rebuild) m_auth_shown = true;
}

void Greeter::SyncInputs() {
    for (std::size_t index = 0; index < m_input_count; ++index) {
        if (m_inputs[index] != nullptr && m_input_values[index] != nullptr) {
            m_input_values[index]->Assign(m_inputs[index]->Text());
        }
    }
}

void Greeter::FocusInput(std::size_t index) {
    for (std::size_t input = 0; input < m_input_count; ++input) {
        m_inputs[input]->SetFocus(input == index);
    }
    m_focus = index;
}

void Greeter::CycleFocus(bool backwards) {
    if (m_input_count == 0) return;
    const std::size_t next = backwards ? (m_focus + m_input_count - 1) % m_input_count
                                       : (m_focus + 1) % m_input_count;
    FocusInput(next);
}

bool Greeter::Handle(const Event& event) {
    if (m_mode == Mode::Boot || m_auth_pending) return true;
    if (m_rebuild) Rebuild();

    if (event.type == EventType::KeyDown && event.key == static_cast<std::uint32_t>(Key::Tab)) {
        CycleFocus(event.shift);
        Invalidate();
        return true;
    }
    // Entree fait avancer l'assistant de configuration : les boutons de
    // navigation restent accessibles a la souris, mais un clavier seul suffit.
    if (m_mode == Mode::Setup && event.type == EventType::KeyDown &&
        event.key == static_cast<std::uint32_t>(Key::Enter) &&
        m_page != SetupPage::Account) {
        NextPage();
        Invalidate();
        return true;
    }
    if (event.type == EventType::MouseDown) {
        for (std::size_t index = 0; index < m_input_count; ++index) m_inputs[index]->SetFocus(false);
    }
    const bool handled = m_ui.Handle(event);
    if (event.type == EventType::MouseDown) {
        bool focused = false;
        for (std::size_t index = 0; index < m_input_count; ++index) {
            if (m_inputs[index]->HasFocus()) {
                m_focus = index;
                focused = true;
            }
        }
        // Un clic hors des champs garde la saisie la ou elle etait.
        if (!focused && m_focus < m_input_count) m_inputs[m_focus]->SetFocus(true);
    }
    SyncInputs();
    if (m_mode == Mode::Setup && m_page == SetupPage::Account && !m_name_edited &&
        (event.type == EventType::Text || event.type == EventType::KeyDown) && m_focus == 0) {
        SuggestName();
    }
    if (m_mode == Mode::Setup && m_focus == 1 && event.type == EventType::Text) m_name_edited = true;
    if (handled || event.type == EventType::Text || event.type == EventType::KeyDown) Invalidate();
    return true;
}

void Greeter::Tick(std::uint64_t now_ms) {
    const std::uint64_t elapsed = m_now == 0 ? 16 : now_ms - m_now;
    m_now = now_ms;
    if (m_mode == Mode::Boot) {
        if (m_progress < m_progress_target) {
            // Environ 0,6 s pour une course complete : assez pour etre lue.
            std::int32_t step = static_cast<std::int32_t>(elapsed * 2);
            if (step < 1) step = 1;
            m_progress = m_progress + step > m_progress_target ? m_progress_target : m_progress + step;
            const aura::kernel::gfx::boot::Box bar = BootLayout().bar;
            m_desktop.Invalidate(Rect{m_area.x + bar.x, m_area.y + bar.y, bar.width, bar.height});
        }
        if (m_boot_finished && m_progress >= 1000) {
            if (m_boot_complete_at == 0) {
                m_boot_complete_at = now_ms;
                RequestRebuild();
                Invalidate();
            } else if (now_ms - m_boot_complete_at >= 250) {
                if (security::FirstBootRequired()) {
                    ShowSetup();
                } else {
                    ShowLogin();
                }
            }
        }
        return;
    }
    if (m_auth_pending && m_auth_shown) RunAuthentication();
    if (m_rebuild) {
        Rebuild();
        Invalidate();
    }
}

// ============================================================================
// ACTIONS
// ============================================================================

void Greeter::SelectLanguage(std::size_t index) {
    config::SystemSettings settings = config::Current();
    config::Assign(settings.language, aura::kernel::lib::StringView{index == 1 ? "en" : "fr"});
    Store(m_language, aura::kernel::lib::StringView{settings.language});
    (void)config::Apply(settings);
    RequestRebuild();
}

void Greeter::SelectKeyboard(std::size_t index) {
    config::SystemSettings settings = config::Current();
    config::Assign(settings.keyboard, aura::kernel::lib::StringView{index == 1 ? "qwerty" : "azerty"});
    Store(m_keyboard, aura::kernel::lib::StringView{settings.keyboard});
    (void)config::Apply(settings);
    RequestRebuild();
}

void Greeter::SelectZone(std::size_t index) {
    const config::timezone::Zone& zone = config::timezone::At(index);
    config::SystemSettings settings = config::Current();
    config::Assign(settings.timezone, aura::kernel::lib::StringView{zone.id});
    Store(m_zone, aura::kernel::lib::StringView{zone.id});
    (void)config::Apply(settings);
    RequestRebuild();
}

void Greeter::SelectMode(std::size_t index) {
    if (index >= m_mode_count) return;
    aura::kernel::gfx::VideoMode parsed;
    const aura::kernel::lib::StringView value = m_mode_values[index].View();
    if (value != aura::kernel::lib::StringView{"preferred"} && !service::display::ParseMode(value, parsed)) {
        m_error.Assign(T("Resolution invalide", "Invalid resolution"));
        RequestRebuild();
        return;
    }
    config::SystemSettings settings = config::Current();
    config::Assign(settings.display_output, aura::kernel::lib::StringView{"auto"});
    config::Assign(settings.display_mode, value);
    Store(m_mode_choice, value);
    // Le service d'affichage reconfigure les sorties a la generation suivante.
    (void)config::Apply(settings);
    m_error.Clear();
    RequestRebuild();
}

void Greeter::SelectAvatar(std::size_t index) {
    m_avatar = index % avatar::PRESET_COUNT;
    Invalidate();
}

void Greeter::SelectUser(std::size_t index) {
    if (index >= m_account_count || index == m_selected) return;
    m_selected = index;
    m_password.Clear();
    m_error.Clear();
    m_focus = 0;
    RequestRebuild();
}

void Greeter::NextPage() {
    m_error.Clear();
    const auto page = static_cast<std::size_t>(m_page);
    if (page + 1 < static_cast<std::size_t>(SetupPage::Count)) {
        m_page = static_cast<SetupPage>(page + 1);
        m_focus = 0;
    }
    RequestRebuild();
}

void Greeter::PreviousPage() {
    m_error.Clear();
    const auto page = static_cast<std::size_t>(m_page);
    if (page > 0) m_page = static_cast<SetupPage>(page - 1);
    m_focus = 0;
    RequestRebuild();
}

void Greeter::SuggestName() {
    // Identifiant derive du nom affiche : minuscules ASCII, accents retires.
    aura::kernel::lib::BasicText<128> name;
    std::size_t index = 0;
    const aura::kernel::lib::StringView display = m_display.View();
    while (index < display.Size() && name.Size() < security::NAME_CAPACITY - 1) {
        std::uint32_t c = gfx::DecodeUtf8(display, index);
        if (c >= 'A' && c <= 'Z') c += 32;
        if (c >= 0xC0 && c <= 0xDE && c != 0xD7) c += 32;
        char ascii = 0;
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_') {
            ascii = static_cast<char>(c);
        } else if (c >= 0xE0 && c <= 0xE5) {
            ascii = 'a';
        } else if (c == 0xE7) {
            ascii = 'c';
        } else if (c >= 0xE8 && c <= 0xEB) {
            ascii = 'e';
        } else if (c >= 0xEC && c <= 0xEF) {
            ascii = 'i';
        } else if ((c >= 0xF2 && c <= 0xF6) || c == 0xF8) {
            ascii = 'o';
        } else if (c >= 0xF9 && c <= 0xFC) {
            ascii = 'u';
        }
        if (ascii == 0) continue;
        if (name.Empty() && !(ascii >= 'a' && ascii <= 'z')) continue;
        name.Append(ascii);
    }
    m_username.Assign(name.View());
    if (m_input_count > 1) m_inputs[1]->SetText(m_username.View());
}

void Greeter::FinishSetup() {
    SyncInputs();
    m_error.Assign(T("Creation du compte...", "Creating the account..."));
    m_auth_pending = true;
    m_auth_shown = false;
    RequestRebuild();
}

void Greeter::SubmitLogin() {
    SyncInputs();
    if (m_account_count == 0) return;
    if (m_password.Empty()) {
        m_error.Assign(T("Saisissez le mot de passe", "Enter the password"));
        RequestRebuild();
        return;
    }
    m_error.Assign(T("Verification...", "Checking..."));
    m_auth_pending = true;
    m_auth_shown = false;
    RequestRebuild();
}

void Greeter::RunAuthentication() {
    // Execute au tour suivant celui qui a affiche « Verification... » : le
    // hachage (10 000 tours) ne laisse pas l'ecran fige sans retour.
    m_auth_pending = false;
    m_auth_shown = false;
    if (m_mode == Mode::Setup) {
        char avatar[8] = "preset0";
        avatar[6] = static_cast<char>('0' + m_avatar);
        const security::Status status =
            security::CreateInitialAdmin(m_username.View(), m_display.View(), m_password.View(),
                                         m_confirmation.View(), aura::kernel::lib::StringView{avatar});
        if (status != security::Status::Ok) {
            m_error.Assign(security::Describe(status));
            if (status == security::Status::PasswordMismatch) {
                security::SecureZero(m_confirmation.Data(), m_confirmation.Size());
                m_confirmation.Clear();
            }
            m_focus = status == security::Status::PasswordMismatch ? 3
                      : status == security::Status::InvalidName ? 1
                      : status == security::Status::InvalidDisplayName ? 0
                                                                       : 2;
            RequestRebuild();
            return;
        }
        security::SecureZero(m_password.Data(), m_password.Size());
        security::SecureZero(m_confirmation.Data(), m_confirmation.Size());
        m_password.Clear();
        m_confirmation.Clear();
        (void)security::OpenSession(m_username.View());
        m_error.Clear();
        if (m_callbacks.session_opened != nullptr) m_callbacks.session_opened(m_callbacks.context);
        return;
    }

    const security::AccountInfo& user = m_accounts[m_selected];
    std::uint32_t retry = 0;
    const security::Status status =
        security::Authenticate(aura::kernel::lib::StringView{user.name}, m_password.View(), &retry);
    security::SecureZero(m_password.Data(), m_password.Size());
    m_password.Clear();
    m_focus = 0;
    if (status != security::Status::Ok) {
        m_error.Assign(security::Describe(status));
        if (status == security::Status::Throttled) {
            m_error.Append(" (");
            m_error.AppendUnsigned((retry + 999) / 1000);
            m_error.Append(" s)");
        }
        RequestRebuild();
        return;
    }
    if (m_mode == Mode::Login) (void)security::OpenSession(aura::kernel::lib::StringView{user.name});
    m_error.Clear();
    RequestRebuild();
    if (m_callbacks.session_opened != nullptr) m_callbacks.session_opened(m_callbacks.context);
}

// --- Rappels des widgets ---

void Greeter::OnLanguage(void* context, Widget&) {
    auto* binding = static_cast<Binding*>(context);
    binding->self->SelectLanguage(binding->value);
}

void Greeter::OnKeyboard(void* context, Widget&) {
    auto* binding = static_cast<Binding*>(context);
    binding->self->SelectKeyboard(binding->value);
}

void Greeter::OnZone(void* context, Widget&) {
    auto* binding = static_cast<Binding*>(context);
    binding->self->SelectZone(binding->value);
}

void Greeter::OnMode(void* context, Widget&) {
    auto* binding = static_cast<Binding*>(context);
    binding->self->SelectMode(binding->value);
}

void Greeter::OnNext(void* context, Widget&) { static_cast<Greeter*>(context)->NextPage(); }

void Greeter::OnPrevious(void* context, Widget&) { static_cast<Greeter*>(context)->PreviousPage(); }

void Greeter::OnFinish(void* context, Widget&) { static_cast<Greeter*>(context)->FinishSetup(); }

void Greeter::OnLogin(void* context, Widget&) { static_cast<Greeter*>(context)->SubmitLogin(); }

void Greeter::OnPower(void* context, Widget&) {
    auto* binding = static_cast<Binding*>(context);
    Greeter& self = *binding->self;
    if (self.m_callbacks.power != nullptr) {
        self.m_callbacks.power(self.m_callbacks.context,
                               binding->value == 1 ? PowerAction::Restart : PowerAction::Shutdown);
    }
}

void Greeter::OnSwitchUser(void* context, Widget&) {
    auto* self = static_cast<Greeter*>(context);
    if (self->m_callbacks.switch_user != nullptr) self->m_callbacks.switch_user(self->m_callbacks.context);
    self->ShowLogin();
}

void Greeter::OnSubmit(void* context, aura::kernel::lib::StringView value) {
    (void)value;
    auto* self = static_cast<Greeter*>(context);
    self->SyncInputs();
    if (self->m_mode == Mode::Login || self->m_mode == Mode::Lock) {
        self->SubmitLogin();
        return;
    }
    if (self->m_mode == Mode::Setup && self->m_page == SetupPage::Account) {
        if (self->m_focus + 1 < self->m_input_count) {
            self->FocusInput(self->m_focus + 1);
            self->Invalidate();
        } else {
            self->FinishSetup();
        }
    }
}

} /* namespace aura::ui */
