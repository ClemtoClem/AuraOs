#include "dev/drivers/virtio_input.hpp"

#include "input/input.hpp"
#include "kernel/console.hpp"
#include "kernel/memory.hpp"
#include "memory/sync/lock_guard.hpp"

namespace aura::kernel::dev {

namespace {

    // --- Espace de configuration (§5.8.4) ---
    constexpr std::uint32_t CFG_SELECT = 0;
    constexpr std::uint32_t CFG_SUBSEL = 1;
    constexpr std::uint32_t CFG_SIZE = 2;
    constexpr std::uint32_t CFG_DATA = 8;
    constexpr std::uint8_t SELECT_ID_NAME = 0x01;
    constexpr std::uint8_t SELECT_PROP_BITS = 0x10;
    constexpr std::uint8_t SELECT_EV_BITS = 0x11;
    constexpr std::uint8_t SELECT_ABS_INFO = 0x12;

    // --- Vocabulaire evdev ---
    constexpr std::uint16_t EV_SYN = 0x00;
    constexpr std::uint16_t EV_KEY = 0x01;
    constexpr std::uint16_t EV_REL = 0x02;
    constexpr std::uint16_t EV_ABS = 0x03;
    constexpr std::uint16_t SYN_REPORT = 0x00;

    constexpr std::uint16_t REL_X = 0x00;
    constexpr std::uint16_t REL_Y = 0x01;
    constexpr std::uint16_t REL_WHEEL = 0x08;

    constexpr std::uint16_t ABS_X = 0x00;
    constexpr std::uint16_t ABS_Y = 0x01;
    constexpr std::uint16_t ABS_Z = 0x02;
    constexpr std::uint16_t ABS_RX = 0x03;
    constexpr std::uint16_t ABS_RY = 0x04;
    constexpr std::uint16_t ABS_RZ = 0x05;
    constexpr std::uint16_t ABS_HAT0X = 0x10;
    constexpr std::uint16_t ABS_HAT0Y = 0x11;
    constexpr std::uint16_t ABS_PRESSURE = 0x18;
    constexpr std::uint16_t ABS_MT_SLOT = 0x2F;
    constexpr std::uint16_t ABS_MT_POSITION_X = 0x35;
    constexpr std::uint16_t ABS_MT_POSITION_Y = 0x36;
    constexpr std::uint16_t ABS_MT_TRACKING_ID = 0x39;
    constexpr std::uint16_t ABS_MT_PRESSURE = 0x3A;

    constexpr std::uint16_t KEY_ENTER = 28;
    constexpr std::uint16_t KEY_A = 30;
    constexpr std::uint16_t BTN_LEFT = 0x110;
    constexpr std::uint16_t BTN_RIGHT = 0x111;
    constexpr std::uint16_t BTN_MIDDLE = 0x112;
    constexpr std::uint16_t BTN_JOYSTICK = 0x120;
    constexpr std::uint16_t BTN_GAMEPAD = 0x130;
    constexpr std::uint16_t BTN_TOOL_PEN = 0x140;
    constexpr std::uint16_t BTN_TOOL_FINGER = 0x145;
    constexpr std::uint16_t BTN_TOUCH = 0x14A;
    constexpr std::uint16_t BTN_STYLUS = 0x14B;
    constexpr std::uint16_t BTN_STYLUS2 = 0x14C;
    constexpr std::uint16_t BTN_DPAD_UP = 0x220;

    constexpr std::uint16_t INPUT_PROP_DIRECT = 0x01;

    struct EvdevEvent {
        std::uint16_t type;
        std::uint16_t code;
        std::int32_t value;
    };
    static_assert(sizeof(EvdevEvent) == 8);

    [[nodiscard]] bool TestBit(const std::uint8_t* bits, std::size_t capacity, std::uint16_t code) {
        const std::size_t byte = code / 8u;
        return byte < capacity && (bits[byte] & (1u << (code % 8u))) != 0;
    }

    [[nodiscard]] std::int16_t Clamp16(std::int32_t value) {
        return static_cast<std::int16_t>(value < -32768 ? -32768 : (value > 32767 ? 32767 : value));
    }

    /// Bouton de manette evdev -> commande abstraite. `false` si inconnu.
    [[nodiscard]] bool GamepadButton(std::uint16_t code, input::GamepadControl& control) {
        using input::GamepadControl;
        switch (code) {
        case 0x130: control = GamepadControl::South; return true;         // BTN_A
        case 0x131: control = GamepadControl::East; return true;          // BTN_B
        case 0x133: control = GamepadControl::North; return true;         // BTN_X
        case 0x134: control = GamepadControl::West; return true;          // BTN_Y
        case 0x136: control = GamepadControl::LeftShoulder; return true;  // BTN_TL
        case 0x137: control = GamepadControl::RightShoulder; return true; // BTN_TR
        case 0x13A: control = GamepadControl::Back; return true;          // BTN_SELECT
        case 0x13B: control = GamepadControl::Start; return true;         // BTN_START
        case 0x13C: control = GamepadControl::Guide; return true;         // BTN_MODE
        case 0x13D: control = GamepadControl::LeftStick; return true;     // BTN_THUMBL
        case 0x13E: control = GamepadControl::RightStick; return true;    // BTN_THUMBR
        case 0x220: control = GamepadControl::DpadUp; return true;
        case 0x221: control = GamepadControl::DpadDown; return true;
        case 0x222: control = GamepadControl::DpadLeft; return true;
        case 0x223: control = GamepadControl::DpadRight; return true;
        default: return false;
        }
    }

} /* namespace */

DeviceResult<lib::Box<VirtioInput>> VirtioInput::Create(Device& device) {
    virtio::Transport* transport = virtio::TransportOf(device);
    if (transport == nullptr) {
        return lib::Err(DeviceError::NotSupported);
    }
    if (!memory::Dma().IsReady()) {
        return lib::Err(DeviceError::ProbeDeferred);
    }

    auto instance = lib::Box<VirtioInput>::TryMake(*transport);
    if (instance.IsNone()) {
        return lib::Err(DeviceError::NoMemory);
    }
    VirtioInput& self = *instance.Value();

    auto dma = virtio::DmaAccess::Enable(*transport);
    if (dma.IsError()) {
        return lib::Err(dma.Error());
    }
    self.m_dma = std::move(dma.Value());

    auto activation = virtio::Activation::Begin(*transport, 0);
    if (activation.IsError()) {
        return lib::Err(activation.Error());
    }
    self.m_activation = std::move(activation.Value());

    // La configuration se lit avant DRIVER_OK : elle est stable des la
    // negociation, et l'identification decide de la suite.
    self.Identify();

    auto queue = virtio::Virtqueue::Create(*transport, 0);
    if (queue.IsError()) {
        return lib::Err(queue.Error());
    }
    self.m_queue = std::move(queue.Value());

    memory::DmaConstraints constraints{};
    constraints.direction = memory::DmaDirection::FromDevice;
    auto buffer = memory::Dma().Allocate(memory::Page::SIZE, constraints);
    if (buffer.IsError()) {
        return lib::Err(DeviceError::NoMemory);
    }
    self.m_events = std::move(buffer.Value());
    memset(self.m_events.Data(), 0, self.m_events.Bytes());

    // Un tampon de 8 octets par descripteur : tous armes d'avance.
    const std::uint16_t slots = self.m_queue->Size();
    for (std::uint16_t slot = 0; slot < slots; ++slot) {
        const virtio::Segment segment{self.m_events.Device() + slot * sizeof(EvdevEvent),
                                      static_cast<std::uint32_t>(sizeof(EvdevEvent)), true};
        const auto armed = self.m_queue->Arm(slot, segment);
        if (armed.IsError()) {
            return lib::Err(armed.Error());
        }
    }

    const auto started = self.m_activation.Complete();
    if (started.IsError()) {
        return lib::Err(started.Error());
    }
    self.m_queue->Kick();

    self.m_number = input::NextDeviceNumber();
    if (!input::RegisterPoller(&VirtioInput::PollThunk, &self)) {
        return lib::Err(DeviceError::Busy);
    }
    Console::Printf("[input] %s : %s (entree %u)\n", self.m_name, input::Describe(self.m_source),
                    static_cast<unsigned>(self.m_number));
    return lib::Ok(std::move(instance.Value()));
}

VirtioInput::~VirtioInput() {
    input::UnregisterPoller(this);
}

void VirtioInput::ReadBits(std::uint8_t select, std::uint8_t subsel, std::uint8_t* bits,
                           std::size_t capacity) {
    m_transport->WriteConfig8(CFG_SELECT, select);
    m_transport->WriteConfig8(CFG_SUBSEL, subsel);
    const std::size_t size = m_transport->ReadConfig8(CFG_SIZE);
    for (std::size_t index = 0; index < capacity; ++index) {
        bits[index] = index < size
                          ? m_transport->ReadConfig8(CFG_DATA + static_cast<std::uint32_t>(index))
                          : 0;
    }
}

void VirtioInput::Identify() {
    ReadBits(SELECT_ID_NAME, 0, reinterpret_cast<std::uint8_t*>(m_name), sizeof(m_name) - 1);
    m_name[sizeof(m_name) - 1] = '\0';
    if (m_name[0] == '\0') {
        const char fallback[] = "virtio-input";
        memcpy(m_name, fallback, sizeof(fallback));
    }
    ReadBits(SELECT_PROP_BITS, 0, m_prop_bits, sizeof(m_prop_bits));
    ReadBits(SELECT_EV_BITS, static_cast<std::uint8_t>(EV_KEY), m_key_bits, sizeof(m_key_bits));
    ReadBits(SELECT_EV_BITS, static_cast<std::uint8_t>(EV_REL), m_rel_bits, sizeof(m_rel_bits));
    ReadBits(SELECT_EV_BITS, static_cast<std::uint8_t>(EV_ABS), m_abs_bits, sizeof(m_abs_bits));
    for (std::uint16_t axis = 0; axis < ABS_COUNT; ++axis) {
        if (!HasAbs(axis)) continue;
        m_transport->WriteConfig8(CFG_SELECT, SELECT_ABS_INFO);
        m_transport->WriteConfig8(CFG_SUBSEL, static_cast<std::uint8_t>(axis));
        m_axes[axis].minimum = static_cast<std::int32_t>(m_transport->ReadConfig32(CFG_DATA));
        m_axes[axis].maximum = static_cast<std::int32_t>(m_transport->ReadConfig32(CFG_DATA + 4));
    }
    m_transport->WriteConfig8(CFG_SELECT, 0);

    const bool absolute = HasAbs(ABS_X) && HasAbs(ABS_Y);
    m_multitouch = HasAbs(ABS_MT_POSITION_X) && HasAbs(ABS_MT_POSITION_Y);
    const bool contact = HasKey(BTN_TOUCH) || m_multitouch;
    using input::InputSource;
    if (HasKey(BTN_GAMEPAD) || HasKey(BTN_JOYSTICK)) {
        m_source = InputSource::Gamepad;
    } else if ((HasKey(BTN_TOOL_PEN) || HasKey(BTN_STYLUS)) && absolute) {
        m_source = InputSource::Pen;
    } else if (absolute && HasKey(BTN_LEFT) && !m_multitouch && !HasProp(INPUT_PROP_DIRECT)) {
        // Boutons de souris sur des axes absolus (tablette de QEMU, ecran
        // distant) : un pointeur absolu, meme s'il declare BTN_TOUCH.
        m_source = InputSource::Tablet;
    } else if (contact && (absolute || m_multitouch)) {
        m_source = (HasProp(INPUT_PROP_DIRECT) || !HasKey(BTN_TOOL_FINGER))
                       ? InputSource::Touchscreen
                       : InputSource::Touchpad;
    } else if (HasKey(BTN_TOOL_FINGER) && absolute) {
        m_source = InputSource::Touchpad;
    } else if (HasRel(REL_X) && HasRel(REL_Y)) {
        m_source = InputSource::Mouse;
    } else if (absolute) {
        m_source = InputSource::Tablet;
    } else if (HasKey(KEY_A) || HasKey(KEY_ENTER)) {
        m_source = InputSource::Keyboard;
    }
    for (std::int32_t& tracking : m_tracking) tracking = -1;
}

bool VirtioInput::HasKey(std::uint16_t code) const {
    return TestBit(m_key_bits, sizeof(m_key_bits), code);
}
bool VirtioInput::HasRel(std::uint16_t code) const {
    return TestBit(m_rel_bits, sizeof(m_rel_bits), code);
}
bool VirtioInput::HasAbs(std::uint16_t code) const {
    return TestBit(m_abs_bits, sizeof(m_abs_bits), code);
}
bool VirtioInput::HasProp(std::uint16_t code) const {
    return TestBit(m_prop_bits, sizeof(m_prop_bits), code);
}

std::uint16_t VirtioInput::Normalize(std::uint16_t axis, std::int32_t value) const {
    const AxisRange range = axis < ABS_COUNT ? m_axes[axis] : AxisRange{};
    const std::int64_t span = static_cast<std::int64_t>(range.maximum) - range.minimum;
    if (span <= 0) return 0;
    std::int64_t scaled = ((static_cast<std::int64_t>(value) - range.minimum) * input::ABSOLUTE_MAX) / span;
    if (scaled < 0) scaled = 0;
    if (scaled > input::ABSOLUTE_MAX) scaled = input::ABSOLUTE_MAX;
    return static_cast<std::uint16_t>(scaled);
}

void VirtioInput::HandleGamepadAxis(std::uint16_t code, std::int32_t value) {
    using input::GamepadControl;
    if (code == ABS_HAT0X || code == ABS_HAT0Y) {
        // La croix analogique d'evdev devient quatre boutons.
        std::int32_t& previous = code == ABS_HAT0X ? m_hat_x : m_hat_y;
        const GamepadControl negative = code == ABS_HAT0X ? GamepadControl::DpadLeft : GamepadControl::DpadUp;
        const GamepadControl positive = code == ABS_HAT0X ? GamepadControl::DpadRight : GamepadControl::DpadDown;
        if (previous < 0 && value >= 0) (void)input::Publish(input::RawEvent::GamepadButton(negative, false, m_number));
        if (previous > 0 && value <= 0) (void)input::Publish(input::RawEvent::GamepadButton(positive, false, m_number));
        if (value < 0 && previous >= 0) (void)input::Publish(input::RawEvent::GamepadButton(negative, true, m_number));
        if (value > 0 && previous <= 0) (void)input::Publish(input::RawEvent::GamepadButton(positive, true, m_number));
        previous = value;
        return;
    }
    GamepadControl control{};
    bool trigger = false;
    switch (code) {
    case ABS_X: control = GamepadControl::AxisLeftX; break;
    case ABS_Y: control = GamepadControl::AxisLeftY; break;
    case ABS_RX: control = GamepadControl::AxisRightX; break;
    case ABS_RY: control = GamepadControl::AxisRightY; break;
    case ABS_Z: control = GamepadControl::AxisLeftTrigger; trigger = true; break;
    case ABS_RZ: control = GamepadControl::AxisRightTrigger; trigger = true; break;
    default: return;
    }
    const std::int32_t normalized = Normalize(code, value);
    const std::int32_t output = trigger ? normalized / 2 : normalized - 32768;
    (void)input::Publish(input::RawEvent::GamepadAxis(control, output, m_number));
}

void VirtioInput::Handle(std::uint16_t type, std::uint16_t code, std::int32_t value) {
    switch (type) {
    case EV_SYN:
        if (code == SYN_REPORT) Flush();
        return;
    case EV_KEY: {
        const bool down = value != 0;
        input::GamepadControl control{};
        if (code == BTN_LEFT || code == BTN_RIGHT || code == BTN_MIDDLE || code == BTN_STYLUS ||
            code == BTN_STYLUS2) {
            const std::uint8_t mask = code == BTN_LEFT                          ? input::POINTER_LEFT
                                      : (code == BTN_RIGHT || code == BTN_STYLUS) ? input::POINTER_RIGHT
                                                                                  : input::POINTER_MIDDLE;
            m_buttons = static_cast<std::uint8_t>(down ? (m_buttons | mask) : (m_buttons & ~mask));
            m_dirty = true;
        } else if (code == BTN_TOUCH) {
            m_touch = down;
            m_dirty = true;
        } else if ((code >= BTN_GAMEPAD && code < BTN_TOOL_PEN) ||
                   (code >= BTN_DPAD_UP && code <= BTN_DPAD_UP + 3)) {
            if (GamepadButton(code, control)) {
                (void)input::Publish(input::RawEvent::GamepadButton(control, down, m_number));
            }
        } else if (code < 0x100) {
            // Clavier : la valeur 2 (repetition) reste un appui ; c'est le
            // userland qui reconnait la repetition.
            const input::Scancode scancode = input::FromEvdev(code);
            if (scancode != input::Scancode::Unknown) {
                (void)input::Publish(input::RawEvent::Key(scancode, down, m_number));
            }
        }
        return;
    }
    case EV_REL:
        if (code == REL_X) m_dx += value;
        if (code == REL_Y) m_dy += value;
        if (code == REL_WHEEL) m_wheel += value;
        m_dirty = true;
        return;
    case EV_ABS:
        if (m_source == input::InputSource::Gamepad) {
            HandleGamepadAxis(code, value);
            return;
        }
        switch (code) {
        case ABS_X:
            if (!m_multitouch) m_x = value;
            break;
        case ABS_Y:
            if (!m_multitouch) m_y = value;
            break;
        case ABS_PRESSURE:
        case ABS_MT_PRESSURE:
            m_pressure = Normalize(code, value);
            break;
        case ABS_MT_SLOT:
            m_slot = static_cast<std::uint8_t>(
                value < 0 ? 0 : (value >= static_cast<std::int32_t>(MAX_SLOTS)
                                     ? static_cast<std::int32_t>(MAX_SLOTS) - 1
                                     : value));
            break;
        case ABS_MT_TRACKING_ID:
            m_tracking[m_slot] = value;
            break;
        case ABS_MT_POSITION_X:
            if (m_slot == 0) m_x = value;
            break;
        case ABS_MT_POSITION_Y:
            if (m_slot == 0) m_y = value;
            break;
        default:
            return;
        }
        m_dirty = true;
        return;
    default:
        return;
    }
}

void VirtioInput::Flush() {
    if (!m_dirty) return;
    m_dirty = false;
    using input::InputSource;
    if (m_source == InputSource::Mouse || m_source == InputSource::Unknown) {
        (void)input::Publish(input::RawEvent::Pointer(Clamp16(m_dx), Clamp16(m_dy), Clamp16(m_wheel),
                                                      m_buttons, InputSource::Mouse, m_number));
        m_dx = m_dy = m_wheel = 0;
        return;
    }
    if (m_source == InputSource::Gamepad || m_source == InputSource::Keyboard) {
        return;
    }
    std::uint8_t contacts = 0;
    if (m_multitouch) {
        for (const std::int32_t tracking : m_tracking) {
            if (tracking >= 0) ++contacts;
        }
    } else {
        contacts = m_touch ? 1 : 0;
    }
    std::uint8_t buttons = m_buttons;
    // Le contact d'un stylet ou d'un doigt sur l'ecran vaut un clic gauche ;
    // sur un pave tactile, c'est au userland de decider (geste, tape).
    if ((m_source == InputSource::Pen || m_source == InputSource::Touchscreen) && contacts != 0) {
        buttons = static_cast<std::uint8_t>(buttons | input::POINTER_LEFT);
    }
    const std::uint16_t axis_x = m_multitouch ? ABS_MT_POSITION_X : ABS_X;
    const std::uint16_t axis_y = m_multitouch ? ABS_MT_POSITION_Y : ABS_Y;
    input::RawEvent event = input::RawEvent::Absolute(
        m_source, Normalize(axis_x, m_x), Normalize(axis_y, m_y), buttons,
        static_cast<std::uint16_t>(m_pressure), contacts, m_number);
    event.wheel = Clamp16(m_wheel);
    m_wheel = 0;
    (void)input::Publish(event);
}

void VirtioInput::Poll() {
    const memory::LockGuard guard(m_lock);
    if (m_queue.Get() == nullptr) return;
    bool any = false;
    std::uint16_t slot = 0;
    std::uint32_t written = 0;
    while (m_queue->Reap(slot, written)) {
        any = true;
        if (written >= sizeof(EvdevEvent) && slot < m_queue->Size()) {
            m_events.CompleteFromDevice();
            EvdevEvent event{};
            memcpy(&event, static_cast<const std::uint8_t*>(m_events.Data()) + slot * sizeof(EvdevEvent),
                   sizeof(event));
            Handle(event.type, event.code, event.value);
        }
        m_queue->Rearm(slot);
    }
    if (any) m_queue->Kick();
}

void VirtioInput::PollThunk(void* context) {
    static_cast<VirtioInput*>(context)->Poll();
}

} // namespace aura::kernel::dev
