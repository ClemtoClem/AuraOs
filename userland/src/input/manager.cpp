#include "input/manager.hpp"

namespace aura::input {

namespace {

    constinit std::int32_t g_screen_width = 0;
    constinit std::int32_t g_screen_height = 0;
    constinit std::uint8_t g_screen_rotation = 0;

    [[nodiscard]] bool IsModifier(Scancode code) {
        return code == Scancode::LeftShift || code == Scancode::RightShift ||
               code == Scancode::LeftCtrl || code == Scancode::RightCtrl ||
               code == Scancode::LeftAlt || code == Scancode::RightAlt ||
               code == Scancode::LeftGui || code == Scancode::RightGui ||
               code == Scancode::CapsLock || code == Scancode::NumLockClear;
    }

} /* namespace */

void PublishScreenBounds(std::int32_t width, std::int32_t height) {
    __atomic_store_n(&g_screen_width, width, __ATOMIC_RELEASE);
    __atomic_store_n(&g_screen_height, height, __ATOMIC_RELEASE);
}

void PublishScreenRotation(std::uint8_t rotation) {
    __atomic_store_n(&g_screen_rotation, rotation, __ATOMIC_RELEASE);
}

std::uint8_t ScreenRotation() {
    return __atomic_load_n(&g_screen_rotation, __ATOMIC_ACQUIRE);
}

gfx::Size<std::int32_t> ScreenBounds() {
    return gfx::Size<std::int32_t>{__atomic_load_n(&g_screen_width, __ATOMIC_ACQUIRE),
                                   __atomic_load_n(&g_screen_height, __ATOMIC_ACQUIRE)};
}

void Manager::SetBounds(std::int32_t width, std::int32_t height) {
    if (width <= 0 || height <= 0) return;
    if (width == m_bounds.width && height == m_bounds.height) return;
    // Le curseur garde sa position relative quand la resolution change.
    m_cursor.x = (m_cursor.x * width) / (m_bounds.width > 0 ? m_bounds.width : width);
    m_cursor.y = (m_cursor.y * height) / (m_bounds.height > 0 ? m_bounds.height : height);
    m_bounds = gfx::Size<std::int32_t>{width, height};
    if (m_cursor.x >= width) m_cursor.x = width - 1;
    if (m_cursor.y >= height) m_cursor.y = height - 1;
}

void Manager::UpdateModifiers(Scancode code, bool pressed) {
    switch (code) {
    case Scancode::LeftShift:
    case Scancode::RightShift: m_modifiers.shift = pressed; break;
    case Scancode::LeftCtrl:
    case Scancode::RightCtrl: m_modifiers.control = pressed; break;
    case Scancode::LeftAlt: m_modifiers.alt = pressed; break;
    case Scancode::RightAlt:
        m_modifiers.alt = pressed;
        m_modifiers.altgr = pressed;
        break;
    case Scancode::LeftGui:
    case Scancode::RightGui: m_modifiers.gui = pressed; break;
    case Scancode::CapsLock:
        if (pressed) m_modifiers.caps_lock = !m_modifiers.caps_lock;
        break;
    case Scancode::NumLockClear:
        if (pressed) m_modifiers.num_lock = !m_modifiers.num_lock;
        break;
    default: break;
    }
}

void Manager::TranslateKey(const aura::kernel::input::RawEvent& raw, Batch& batch) {
    const Scancode code = raw.scancode;
    const bool pressed = raw.pressed;
    const bool repeat = pressed && !IsModifier(code) && m_last_scancode == code && m_last_pressed;
    m_last_scancode = code;
    m_last_pressed = pressed;
    UpdateModifiers(code, pressed);

    const Translation translated =
        pressed ? m_layout.OnKeyDown(code, m_modifiers) : m_layout.OnKeyUp(code, m_modifiers);
    if (pressed) m_last_logical = translated.key;

    m_source = ui::InputSource::Keyboard;
    ui::Event key = ui::KeyEvent(translated.key, pressed,
                                 translated.has_text ? translated.codepoint : 0,
                                 m_modifiers.shift, m_modifiers.control, m_modifiers.alt,
                                 m_modifiers.altgr);
    key.gui = m_modifiers.gui;
    key.repeat = repeat;
    key.source = ui::InputSource::Keyboard;
    batch.Push(key);

    if (!translated.has_text) return;
    // Ctrl, Super et Alt seul composent des raccourcis, pas du texte. Le
    // relachement d'Alt termine une composition Alt+pave : son texte passe.
    const bool shortcut = m_modifiers.control || m_modifiers.gui ||
                          (m_modifiers.alt && !m_modifiers.altgr);
    if (!pressed || !shortcut) {
        batch.Push(ui::TextEvent(translated.codepoint));
    }
}

ui::Event Manager::MouseEvent(ui::EventType type) const {
    ui::Event event = ui::MouseEvent(type, m_cursor, m_buttons);
    event.source = m_source;
    event.pressure = m_pressure;
    event.shift = m_modifiers.shift;
    event.control = m_modifiers.control;
    event.alt = m_modifiers.alt;
    event.gui = m_modifiers.gui;
    return event;
}

void Manager::MoveTo(std::int32_t x, std::int32_t y, Batch& batch) {
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= m_bounds.width) x = m_bounds.width - 1;
    if (y >= m_bounds.height) y = m_bounds.height - 1;
    if (x != m_cursor.x || y != m_cursor.y) {
        m_cursor = gfx::Point<std::int32_t>{x, y};
        batch.Push(MouseEvent(ui::EventType::MouseMove));
    }
}

void Manager::SetButtons(std::uint8_t buttons, Batch& batch) {
    // Une transition par bouton, dans l'ordre : chaque evenement porte l'etat
    // des boutons *apres* son changement.
    const std::uint8_t changed = static_cast<std::uint8_t>(m_buttons ^ buttons);
    for (std::uint8_t bit = 0; bit < 3; ++bit) {
        const auto mask = static_cast<std::uint8_t>(1u << bit);
        if ((changed & mask) == 0) continue;
        const bool down = (buttons & mask) != 0;
        m_buttons = static_cast<std::uint8_t>(down ? (m_buttons | mask) : (m_buttons & ~mask));
        batch.Push(MouseEvent(down ? ui::EventType::MouseDown : ui::EventType::MouseUp));
    }
}

void Manager::PushKey(ui::Key key, bool down, Batch& batch) {
    ui::Event event = ui::KeyEvent(key, down, 0, m_modifiers.shift, m_modifiers.control,
                                   m_modifiers.alt, m_modifiers.altgr);
    event.gui = key == ui::Key::LeftGui ? down : m_modifiers.gui;
    event.source = ui::InputSource::Gamepad;
    batch.Push(event);
}

void Manager::TranslatePointer(const aura::kernel::input::RawEvent& raw, Batch& batch) {
    m_source = ui::InputSource::Mouse;
    m_pressure = 0;
    MoveTo(m_cursor.x + raw.dx, m_cursor.y + raw.dy, batch);
    SetButtons(raw.buttons, batch);
    if (raw.wheel != 0) {
        ui::Event wheel = MouseEvent(ui::EventType::Wheel);
        wheel.wheel = raw.wheel;
        batch.Push(wheel);
    }
}

void Manager::TranslateAbsolute(const aura::kernel::input::RawEvent& raw, Batch& batch) {
    if (raw.source == aura::kernel::input::InputSource::Touchpad) {
        TranslateTouchpad(raw, batch);
        return;
    }
    // Tablette, stylet, ecran tactile : la position designe directement un
    // point de l'ecran ; aucune acceleration, aucun saut.
    m_source = static_cast<ui::InputSource>(raw.source);
    m_pressure = raw.pressure;
    const std::int64_t max = aura::kernel::input::ABSOLUTE_MAX;
    // Position sur l'ecran physique, ramenee dans le bureau s'il est tourne
    // (inverse de la rotation appliquee a l'affichage).
    std::int64_t u = raw.x;
    std::int64_t v = raw.y;
    switch (m_rotation) {
    case 1: { const std::int64_t t = u; u = v; v = max - t; break; }
    case 2: u = max - u; v = max - v; break;
    case 3: { const std::int64_t t = u; u = max - v; v = t; break; }
    default: break;
    }
    const auto x = static_cast<std::int32_t>((u * (m_bounds.width - 1) + max / 2) / max);
    const auto y = static_cast<std::int32_t>((v * (m_bounds.height - 1) + max / 2) / max);
    MoveTo(x, y, batch);
    SetButtons(raw.buttons, batch);
    if (raw.wheel != 0) {
        ui::Event wheel = MouseEvent(ui::EventType::Wheel);
        wheel.wheel = raw.wheel;
        batch.Push(wheel);
    }
}

void Manager::TranslateTouchpad(const aura::kernel::input::RawEvent& raw, Batch& batch) {
    m_source = ui::InputSource::Touchpad;
    m_pressure = raw.pressure;
    const std::int32_t x = raw.x;
    const std::int32_t y = raw.y;
    if (raw.contacts == 0) {
        // Doigt leve : une tape breve et immobile vaut un clic.
        if (m_pad_active && m_pad_contacts == 1 && m_pad_travel < 1200 &&
            raw.timestamp_ms - m_pad_since < 200 && raw.buttons == 0) {
            SetButtons(ui::LEFT, batch);
            SetButtons(0, batch);
        }
        m_pad_active = false;
        m_pad_contacts = 0;
        SetButtons(raw.buttons, batch);
        return;
    }
    if (!m_pad_active || raw.contacts != m_pad_contacts) {
        // Nouveau contact (ou changement du nombre de doigts) : on repart
        // de cette position sans deplacer le curseur.
        if (!m_pad_active) {
            m_pad_since = raw.timestamp_ms;
            m_pad_travel = 0;
        }
        m_pad_active = true;
        m_pad_contacts = raw.contacts;
        m_pad_x = x;
        m_pad_y = y;
        m_pad_scroll = 0;
        SetButtons(raw.buttons, batch);
        return;
    }
    const std::int32_t dx = x - m_pad_x;
    const std::int32_t dy = y - m_pad_y;
    m_pad_x = x;
    m_pad_y = y;
    m_pad_travel += (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
    if (raw.contacts >= 2) {
        // Deux doigts : defilement, un cran tous les 1/24 du pave.
        m_pad_scroll += dy;
        while (m_pad_scroll >= 2730 || m_pad_scroll <= -2730) {
            ui::Event wheel = MouseEvent(ui::EventType::Wheel);
            wheel.wheel = m_pad_scroll > 0 ? -1 : 1;  // doigts vers le bas : contenu vers le haut
            m_pad_scroll += m_pad_scroll > 0 ? -2730 : 2730;
            batch.Push(wheel);
        }
    } else {
        // Un doigt : le pave entier vaut environ un ecran et demi.
        const std::int32_t mx = static_cast<std::int32_t>((static_cast<std::int64_t>(dx) * m_bounds.width * 3) / (2 * 65535));
        const std::int32_t my = static_cast<std::int32_t>((static_cast<std::int64_t>(dy) * m_bounds.height * 3) / (2 * 65535));
        MoveTo(m_cursor.x + mx, m_cursor.y + my, batch);
    }
    SetButtons(raw.buttons, batch);
}

void Manager::TranslateGamepad(const aura::kernel::input::RawEvent& raw, Batch& batch) {
    using aura::kernel::input::GamepadControl;
    if (aura::kernel::input::IsAxis(raw.control)) {
        // Zone morte : une manette au repos ne derive pas.
        std::int32_t value = raw.value;
        if (value > -6000 && value < 6000) value = 0;
        switch (raw.control) {
        case GamepadControl::AxisLeftX: m_stick_x = value; break;
        case GamepadControl::AxisLeftY: m_stick_y = value; break;
        case GamepadControl::AxisRightY: m_stick_scroll = value; break;
        default: break;
        }
        return;
    }
    m_source = ui::InputSource::Gamepad;
    m_pressure = 0;
    switch (raw.control) {
    case GamepadControl::South:  // A : clic gauche
        SetButtons(static_cast<std::uint8_t>(raw.pressed ? (m_buttons | ui::LEFT) : (m_buttons & ~ui::LEFT)), batch);
        break;
    case GamepadControl::East:  // B : clic droit
        SetButtons(static_cast<std::uint8_t>(raw.pressed ? (m_buttons | ui::RIGHT) : (m_buttons & ~ui::RIGHT)), batch);
        break;
    case GamepadControl::DpadUp: PushKey(ui::Key::Up, raw.pressed, batch); break;
    case GamepadControl::DpadDown: PushKey(ui::Key::Down, raw.pressed, batch); break;
    case GamepadControl::DpadLeft: PushKey(ui::Key::Left, raw.pressed, batch); break;
    case GamepadControl::DpadRight: PushKey(ui::Key::Right, raw.pressed, batch); break;
    case GamepadControl::North: PushKey(ui::Key::Enter, raw.pressed, batch); break;
    case GamepadControl::Back: PushKey(ui::Key::Escape, raw.pressed, batch); break;
    case GamepadControl::Start:
    case GamepadControl::Guide: PushKey(ui::Key::LeftGui, raw.pressed, batch); break;
    default: break;
    }
}

Manager::Batch Manager::Tick(std::uint64_t now_ms) {
    Batch batch{};
    const std::uint64_t elapsed = m_last_tick == 0 ? 0 : now_ms - m_last_tick;
    m_last_tick = now_ms;
    if (elapsed == 0 || elapsed > 100 || (m_stick_x == 0 && m_stick_y == 0 && m_stick_scroll == 0)) {
        return batch;
    }
    m_source = ui::InputSource::Gamepad;
    // Vitesse quadratique : precise pres du centre, rapide en butee
    // (environ 1,5 ecran par seconde a fond).
    const auto speed = [&](std::int32_t value, std::int32_t extent, std::int32_t& carry) {
        const std::int64_t magnitude = static_cast<std::int64_t>(value) * (value < 0 ? -value : value) / 32768;
        const std::int64_t scaled = magnitude * extent * 3 * static_cast<std::int64_t>(elapsed) / (2 * 32768 * 1000 / 256);
        carry += static_cast<std::int32_t>(scaled);
        const std::int32_t step = carry / 256;
        carry -= step * 256;
        return step;
    };
    const std::int32_t dx = speed(m_stick_x, m_bounds.width, m_carry_x);
    const std::int32_t dy = speed(m_stick_y, m_bounds.height, m_carry_y);
    MoveTo(m_cursor.x + dx, m_cursor.y + dy, batch);
    const std::int32_t scroll = speed(m_stick_scroll, 40, m_carry_scroll);
    if (scroll != 0) {
        ui::Event wheel = MouseEvent(ui::EventType::Wheel);
        wheel.wheel = -scroll;
        batch.Push(wheel);
    }
    return batch;
}

Manager::Batch Manager::Translate(const aura::kernel::input::RawEvent& raw) {
    Batch batch{};
    if (raw.kind == aura::kernel::input::RawKind::Key) {
        TranslateKey(raw, batch);
    } else if (raw.kind == aura::kernel::input::RawKind::Pointer) {
        TranslatePointer(raw, batch);
    } else if (raw.kind == aura::kernel::input::RawKind::Absolute) {
        TranslateAbsolute(raw, batch);
    } else if (raw.kind == aura::kernel::input::RawKind::Gamepad) {
        TranslateGamepad(raw, batch);
    }
    return batch;
}

} /* namespace aura::input */
