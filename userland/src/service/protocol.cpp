#include "service/protocol.hpp"

namespace aura::service {

namespace {

    constexpr std::uint64_t TYPE_SHIFT = 8;
    constexpr std::uint64_t SOURCE_SHIFT = 16;
    constexpr std::uint64_t PRESSURE_SHIFT = 24;
    constexpr std::uint64_t INPUT_GUI = 1u << 5;
    constexpr std::uint64_t INPUT_REPEAT = 1u << 6;

    void CopyText(aura::kernel::proc::Message& message, aura::kernel::lib::StringView text) {
        std::size_t length = text.Size();
        if (length >= aura::kernel::proc::MESSAGE_TEXT) {
            length = aura::kernel::proc::MESSAGE_TEXT - 1;
        }
        for (std::size_t index = 0; index < length; ++index) {
            message.text[index] = text[index];
        }
        message.text[length] = '\0';
    }

    [[nodiscard]] std::uint64_t PackPoint(std::int32_t x, std::int32_t y) {
        return (static_cast<std::uint64_t>(static_cast<std::uint16_t>(x)) << 16) |
               static_cast<std::uint64_t>(static_cast<std::uint16_t>(y));
    }

} /* namespace */

aura::kernel::proc::Message MakeKeyMessage(std::uint32_t key, std::uint32_t codepoint, bool pressed,
                                     bool shift, bool control, bool alt, bool altgr) {
    ui::Event event = ui::KeyEvent(static_cast<ui::Key>(key), pressed, codepoint, shift,
                                   control, alt, altgr);
    return MakeInputMessage(event);
}

aura::kernel::proc::Message MakeTextMessage(std::uint32_t codepoint) {
    return MakeInputMessage(ui::TextEvent(codepoint));
}

aura::kernel::proc::Message MakeMouseMessage(std::int16_t x, std::int16_t y, std::uint8_t buttons,
                                       std::int32_t wheel, ui::EventType type,
                                       ui::InputSource source, std::uint16_t pressure) {
    aura::kernel::proc::Message message;
    message.kind = aura::kernel::proc::MessageKind::Input;
    message.a = static_cast<std::uint64_t>(InputKind::Mouse);
    message.b = static_cast<std::uint64_t>(buttons) |
                (static_cast<std::uint64_t>(type) << TYPE_SHIFT) |
                (static_cast<std::uint64_t>(source) << SOURCE_SHIFT) |
                (static_cast<std::uint64_t>(pressure) << PRESSURE_SHIFT);
    message.c = PackPoint(x, y);
    message.d = static_cast<std::uint64_t>(static_cast<std::int64_t>(wheel));
    return message;
}

aura::kernel::proc::Message MakeInputMessage(const ui::Event& event) {
    aura::kernel::proc::Message message;
    message.kind = aura::kernel::proc::MessageKind::Input;
    switch (event.type) {
    case ui::EventType::KeyDown:
    case ui::EventType::KeyUp: {
        message.a = static_cast<std::uint64_t>(InputKind::Key);
        message.b = event.key;
        std::uint64_t flags = event.type == ui::EventType::KeyDown ? static_cast<std::uint64_t>(INPUT_PRESSED) : 0u;
        if (event.shift) flags |= INPUT_SHIFT;
        if (event.control) flags |= INPUT_CONTROL;
        if (event.alt) flags |= INPUT_ALT;
        if (event.altgr) flags |= INPUT_ALTGR;
        if (event.gui) flags |= INPUT_GUI;
        if (event.repeat) flags |= INPUT_REPEAT;
        message.c = flags;
        message.d = event.codepoint;
        return message;
    }
    case ui::EventType::Text:
        message.a = static_cast<std::uint64_t>(InputKind::Text);
        message.d = event.codepoint;
        return message;
    default:
        return MakeMouseMessage(static_cast<std::int16_t>(event.position.x),
                                static_cast<std::int16_t>(event.position.y), event.buttons,
                                event.wheel, event.type, event.source, event.pressure);
    }
}

ui::Event DecodeInput(const aura::kernel::proc::Message& message, std::uint8_t& previous_buttons) {
    if (message.a == static_cast<std::uint64_t>(InputKind::Key)) {
        const std::uint64_t flags = message.c;
        ui::Event event = ui::KeyEvent(static_cast<ui::Key>(message.b),
                                       (flags & INPUT_PRESSED) != 0,
                                       static_cast<std::uint32_t>(message.d),
                                       (flags & INPUT_SHIFT) != 0, (flags & INPUT_CONTROL) != 0,
                                       (flags & INPUT_ALT) != 0, (flags & INPUT_ALTGR) != 0);
        event.gui = (flags & INPUT_GUI) != 0;
        event.repeat = (flags & INPUT_REPEAT) != 0;
        return event;
    }
    if (message.a == static_cast<std::uint64_t>(InputKind::Text)) {
        return ui::TextEvent(static_cast<std::uint32_t>(message.d));
    }
    const auto buttons = static_cast<std::uint8_t>(message.b & 0xFFu);
    auto type = static_cast<ui::EventType>((message.b >> TYPE_SHIFT) & 0xFFu);
    const auto wheel = static_cast<std::int32_t>(static_cast<std::int64_t>(message.d));
    if (type == ui::EventType::None) {
        if ((buttons & ~previous_buttons) != 0) {
            type = ui::EventType::MouseDown;
        } else if ((previous_buttons & ~buttons) != 0) {
            type = ui::EventType::MouseUp;
        } else if (wheel != 0) {
            type = ui::EventType::Wheel;
        } else {
            type = ui::EventType::MouseMove;
        }
    }
    previous_buttons = buttons;
    const auto packed = static_cast<std::uint32_t>(message.c);
    ui::Event event = ui::MouseEvent(
        type,
        gfx::Point<std::int32_t>{static_cast<std::int16_t>(packed >> 16),
                                 static_cast<std::int16_t>(packed & 0xFFFFu)},
        buttons);
    event.wheel = wheel;
    event.source = static_cast<ui::InputSource>((message.b >> SOURCE_SHIFT) & 0xFFu);
    event.pressure = static_cast<std::uint16_t>((message.b >> PRESSURE_SHIFT) & 0xFFFFu);
    return event;
}

aura::kernel::proc::Message MakeShellResponse(std::uint64_t sequence, aura::kernel::lib::StringView text,
                                        bool final, bool clear) {
    aura::kernel::proc::Message message;
    message.kind = aura::kernel::proc::MessageKind::Response;
    message.a = sequence;
    message.b = (final ? static_cast<std::uint64_t>(SHELL_FINAL) : 0) |
                (clear ? static_cast<std::uint64_t>(SHELL_CLEAR) : 0);
    // Copie exactement le morceau demande : `SetText` s'arreterait au premier
    // zero et ne connait pas la longueur d'un fragment issu d'un tampon.
    CopyText(message, text);
    return message;
}

aura::kernel::proc::Message MakeShellResponseWith(std::uint64_t sequence, aura::kernel::lib::StringView text,
                                            std::uint64_t flags) {
    aura::kernel::proc::Message message;
    message.kind = aura::kernel::proc::MessageKind::Response;
    message.a = sequence;
    message.b = flags;
    CopyText(message, text);
    return message;
}

std::size_t NextCommandChunk(aura::kernel::lib::StringView text, std::size_t offset) {
    if (offset >= text.Size()) return 0;
    std::size_t length = text.Size() - offset;
    if (length <= COMMAND_CHUNK) return length;
    length = COMMAND_CHUNK;
    // Ne coupe pas un caractere : recule tant que l'octet suivant est une
    // continuation UTF-8 (10xxxxxx).
    while (length > 1 && (static_cast<unsigned char>(text[offset + length]) & 0xC0u) == 0x80u) --length;
    return length;
}

aura::kernel::proc::Message MakeCommandPart(aura::kernel::lib::StringView text, bool interactive, bool last) {
    aura::kernel::proc::Message message;
    message.kind = aura::kernel::proc::MessageKind::Command;
    message.b = (interactive ? static_cast<std::uint64_t>(SHELL_INTERACTIVE) : 0) |
                (last ? 0 : static_cast<std::uint64_t>(SHELL_PARTIAL));
    CopyText(message, text);
    return message;
}

aura::kernel::proc::Message MakeCommandMessage(aura::kernel::lib::StringView line, bool interactive) {
    aura::kernel::proc::Message message;
    message.kind = aura::kernel::proc::MessageKind::Command;
    message.b = interactive ? static_cast<std::uint64_t>(SHELL_INTERACTIVE) : 0;
    CopyText(message, line);
    return message;
}

aura::kernel::proc::Message MakeSecretMessage(aura::kernel::lib::StringView secret, bool cancelled) {
    aura::kernel::proc::Message message;
    message.kind = aura::kernel::proc::MessageKind::Command;
    message.b = static_cast<std::uint64_t>(SHELL_SECRET) |
                (cancelled ? static_cast<std::uint64_t>(SHELL_CANCELLED) : 0);
    if (!cancelled) CopyText(message, secret);
    return message;
}

aura::kernel::proc::Message MakeSecretPrompt(aura::kernel::lib::StringView prompt) {
    aura::kernel::proc::Message message;
    message.kind = aura::kernel::proc::MessageKind::Response;
    message.b = static_cast<std::uint64_t>(SHELL_SECRET);
    CopyText(message, prompt);
    return message;
}

} /* namespace aura::service */
