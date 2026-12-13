#pragma once

/**
 * @file event.hpp
 * @brief Evenements d'interface, distincts de ceux du noyau.
 *
 * Le service d'entree traduit les codes materiels une seule fois. Les widgets
 * ne voient donc ni PS/2, ni port, ni disposition de clavier : seulement une
 * touche logique, un caractere et une position de souris.
 */

#include <cstdint>

#include "gfx/geometry.hpp"

namespace aura::ui {

    /// Touches non imprimables. Mêmes valeurs numériques que le noyau.
    enum class Key : std::uint32_t {
        Unknown              = 0x00000000u,
        Enter                = 0x0000000du, ///< '\r'
        Escape               = 0x0000001bu, ///< '\x1B'
        Backspace            = 0x00000008u, ///< '\b'
        Tab                  = 0x00000009u, ///< '\t'
        Space                = 0x00000020u, ///< ' '
        Exclaim              = 0x00000021u, ///< '!'
        DblApostrophe        = 0x00000022u, ///< '"'
        Hash                 = 0x00000023u, ///< '#'
        Dollar               = 0x00000024u, ///< '$'
        Percent              = 0x00000025u, ///< '%'
        Ampersand            = 0x00000026u, ///< '&'
        Apostrophe           = 0x00000027u, ///< '\''
        LeftParen            = 0x00000028u, ///< '('
        RightParen           = 0x00000029u, ///< ')'
        Asterisk             = 0x0000002au, ///< '*'
        Plus                 = 0x0000002bu, ///< '+'
        Comma                = 0x0000002cu, ///< ','
        Minus                = 0x0000002du, ///< '-'
        Period               = 0x0000002eu, ///< '.'
        Slash                = 0x0000002fu, ///< '/'
        Num0                 = 0x00000030u, ///< '0'
        Num1                 = 0x00000031u, ///< '1'
        Num2                 = 0x00000032u, ///< '2'
        Num3                 = 0x00000033u, ///< '3'
        Num4                 = 0x00000034u, ///< '4'
        Num5                 = 0x00000035u, ///< '5'
        Num6                 = 0x00000036u, ///< '6'
        Num7                 = 0x00000037u, ///< '7'
        Num8                 = 0x00000038u, ///< '8'
        Num9                 = 0x00000039u, ///< '9'
        Colon                = 0x0000003au, ///< ':'
        Semicolon            = 0x0000003bu, ///< ';'
        Less                 = 0x0000003cu, ///< '<'
        Equals               = 0x0000003du, ///< '='
        Greater              = 0x0000003eu, ///< '>'
        Question             = 0x0000003fu, ///< '?'
        At                   = 0x00000040u, ///< '@'
        LeftBracket          = 0x0000005bu, ///< '['
        Backslash            = 0x0000005cu, ///< '\\'
        RightBracket         = 0x0000005du, ///< ']'
        Caret                = 0x0000005eu, ///< '^'
        Underscore           = 0x0000005fu, ///< '_'
        Grave                = 0x00000060u, ///< '`'
        A                    = 0x00000061u, ///< 'a'
        B                    = 0x00000062u, ///< 'b'
        C                    = 0x00000063u, ///< 'c'
        D                    = 0x00000064u, ///< 'd'
        E                    = 0x00000065u, ///< 'e'
        F                    = 0x00000066u, ///< 'f'
        G                    = 0x00000067u, ///< 'g'
        H                    = 0x00000068u, ///< 'h'
        I                    = 0x00000069u, ///< 'i'
        J                    = 0x0000006au, ///< 'j'
        K                    = 0x0000006bu, ///< 'k'
        L                    = 0x0000006cu, ///< 'l'
        M                    = 0x0000006du, ///< 'm'
        N                    = 0x0000006eu, ///< 'n'
        O                    = 0x0000006fu, ///< 'o'
        P                    = 0x00000070u, ///< 'p'
        Q                    = 0x00000071u, ///< 'q'
        R                    = 0x00000072u, ///< 'r'
        S                    = 0x00000073u, ///< 's'
        T                    = 0x00000074u, ///< 't'
        U                    = 0x00000075u, ///< 'u'
        V                    = 0x00000076u, ///< 'v'
        W                    = 0x00000077u, ///< 'w'
        X                    = 0x00000078u, ///< 'x'
        Y                    = 0x00000079u, ///< 'y'
        Z                    = 0x0000007au, ///< 'z'
        LeftBrace            = 0x0000007bu, ///< '{'
        Pipe                 = 0x0000007cu, ///< '|'
        RightBrace           = 0x0000007du, ///< '}'
        Tilde                = 0x0000007eu, ///< '~'
        Delete               = 0x0000007fu, ///< '\x7F'
        PlusMinus            = 0x000000b1u, ///< '\xB1'
        CapsLock             = 0x40000039u,
        F1                   = 0x4000003au,
        F2                   = 0x4000003bu,
        F3                   = 0x4000003cu,
        F4                   = 0x4000003du,
        F5                   = 0x4000003eu,
        F6                   = 0x4000003fu,
        F7                   = 0x40000040u,
        F8                   = 0x40000041u,
        F9                   = 0x40000042u,
        F10                  = 0x40000043u,
        F11                  = 0x40000044u,
        F12                  = 0x40000045u,
        PrintScreen          = 0x40000046u,
        ScrollLock           = 0x40000047u,
        Pause                = 0x40000048u,
        Insert               = 0x40000049u,
        Home                 = 0x4000004au,
        PageUp               = 0x4000004bu,
        End                  = 0x4000004du,
        PageDown             = 0x4000004eu,
        Right                = 0x4000004fu,
        Left                 = 0x40000050u,
        Down                 = 0x40000051u,
        Up                   = 0x40000052u,
        NumLockClear         = 0x40000053u,
        KP_Divide            = 0x40000054u,
        KP_Multiply          = 0x40000055u,
        KP_Minus             = 0x40000056u,
        KP_Plus              = 0x40000057u,
        KP_Enter             = 0x40000058u,
        KP_1                 = 0x40000059u,
        KP_2                 = 0x4000005au,
        KP_3                 = 0x4000005bu,
        KP_4                 = 0x4000005cu,
        KP_5                 = 0x4000005du,
        KP_6                 = 0x4000005eu,
        KP_7                 = 0x4000005fu,
        KP_8                 = 0x40000060u,
        KP_9                 = 0x40000061u,
        KP_0                 = 0x40000062u,
        KP_Period            = 0x40000063u,
        Application          = 0x40000065u,
        Power                = 0x40000066u,
        KP_Equals            = 0x40000067u,
        F13                  = 0x40000068u,
        F14                  = 0x40000069u,
        F15                  = 0x4000006au,
        F16                  = 0x4000006bu,
        F17                  = 0x4000006cu,
        F18                  = 0x4000006du,
        F19                  = 0x4000006eu,
        F20                  = 0x4000006fu,
        F21                  = 0x40000070u,
        F22                  = 0x40000071u,
        F23                  = 0x40000072u,
        F24                  = 0x40000073u,
        Execute              = 0x40000074u,
        Help                 = 0x40000075u,
        Menu                 = 0x40000076u,
        Select               = 0x40000077u,
        Stop                 = 0x40000078u,
        Again                = 0x40000079u,
        Undo                 = 0x4000007au,
        Cut                  = 0x4000007bu,
        Copy                 = 0x4000007cu,
        Paste                = 0x4000007du,
        Find                 = 0x4000007eu,
        Mute                 = 0x4000007fu,
        VolumeUp             = 0x40000080u,
        VolumeDown           = 0x40000081u,
        KP_Comma             = 0x40000085u,
        KP_EqualsAS400       = 0x40000086u,
        AltErase             = 0x40000099u,
        SysReq               = 0x4000009au,
        Cancel               = 0x4000009bu,
        Clear                = 0x4000009cu,
        Prior                = 0x4000009du,
        Return2              = 0x4000009eu,
        Separator            = 0x4000009fu,
        Out                  = 0x400000a0u,
        Oper                 = 0x400000a1u,
        ClearAgain           = 0x400000a2u,
        CrSel                = 0x400000a3u,
        ExSel                = 0x400000a4u,
        Front                = 0x400000a5u,
        KP_00                = 0x400000b0u,
        KP_000               = 0x400000b1u,
        ThousandsSeparator   = 0x400000b2u,
        DecimalSeparator     = 0x400000b3u,
        CurrencyUnit         = 0x400000b4u,
        CurrencySubUnit      = 0x400000b5u,
        KP_LeftParen         = 0x400000b6u,
        KP_RightParen        = 0x400000b7u,
        KP_LeftBrace         = 0x400000b8u,
        KP_RightBrace        = 0x400000b9u,
        KP_Tab               = 0x400000bau,
        KP_Backspace         = 0x400000bbu,
        KP_A                 = 0x400000bcu,
        KP_B                 = 0x400000bdu,
        KP_C                 = 0x400000beu,
        KP_D                 = 0x400000bfu,
        KP_E                 = 0x400000c0u,
        KP_F                 = 0x400000c1u,
        KP_Xor               = 0x400000c2u,
        KP_Power             = 0x400000c3u,
        KP_Percent           = 0x400000c4u,
        KP_Less              = 0x400000c5u,
        KP_Greater           = 0x400000c6u,
        KP_Ampersand         = 0x400000c7u,
        KP_DblAmpersand      = 0x400000c8u,
        KP_VerticalBar       = 0x400000c9u,
        KP_DblVerticalBar    = 0x400000cau,
        KP_Colon             = 0x400000cbu,
        KP_Hash              = 0x400000ccu,
        KP_Space             = 0x400000cdu,
        KP_At                = 0x400000ceu,
        KP_Exclam            = 0x400000cfu,
        KP_MemStore          = 0x400000d0u,
        KP_MemRecall         = 0x400000d1u,
        KP_MemClear          = 0x400000d2u,
        KP_MemAdd            = 0x400000d3u,
        KP_MemSubtract       = 0x400000d4u,
        KP_MemMultiply       = 0x400000d5u,
        KP_MemDivide         = 0x400000d6u,
        KP_PlusMinus         = 0x400000d7u,
        KP_Clear             = 0x400000d8u,
        KP_ClearEntry        = 0x400000d9u,
        KP_Binary            = 0x400000dau,
        KP_Octal             = 0x400000dbu,
        KP_Decimal           = 0x400000dcu,
        KP_Hexadecimal       = 0x400000ddu,
        LeftCtrl                = 0x400000e0u,
        LeftShift               = 0x400000e1u,
        LeftAlt                 = 0x400000e2u,
        LeftGui                 = 0x400000e3u,
        RightCtrl                = 0x400000e4u,
        RightShift               = 0x400000e5u,
        RightAlt                 = 0x400000e6u,
        RightGui                 = 0x400000e7u,
        Mode                 = 0x40000101u,
        Sleep                = 0x40000102u,
        Wake                 = 0x40000103u,
        ChannelIncrement     = 0x40000104u,
        ChannelDecrement     = 0x40000105u,
        MediaPlay            = 0x40000106u,
        MediaPause           = 0x40000107u,
        MediaRecord          = 0x40000108u,
        MediaFastForward     = 0x40000109u,
        MediaRewind          = 0x4000010au,
        MediaNextTrack       = 0x4000010bu,
        MediaPreviousTrack   = 0x4000010cu,
        MediaStop            = 0x4000010du,
        MediaEject           = 0x4000010eu,
        MediaPlayPause       = 0x4000010fu,
        MediaSelect          = 0x40000110u,
        AC_New               = 0x40000111u,
        AC_Open              = 0x40000112u,
        AC_Close             = 0x40000113u,
        AC_Exit              = 0x40000114u,
        AC_Save              = 0x40000115u,
        AC_Print             = 0x40000116u,
        AC_Properties        = 0x40000117u,
        AC_Search            = 0x40000118u,
        AC_Home              = 0x40000119u,
        AC_Back              = 0x4000011au,
        AC_Forward           = 0x4000011bu,
        AC_Stop              = 0x4000011cu,
        AC_Refresh           = 0x4000011du,
        AC_Bookmarks         = 0x4000011eu,
        SoftLeft             = 0x4000011fu,
        SoftRight            = 0x40000120u,
        Call                 = 0x40000121u,
        EndCall              = 0x40000122u,

        // --- Touches étendues (bit 0x20000000) ---
        LeftTab              = 0x20000001u,
        Level5Shift          = 0x20000002u,
        MultiKeyCompose      = 0x20000003u,
        LMeta                = 0x20000004u,
        RMeta                = 0x20000005u,
        LHyper               = 0x20000006u,
        RHyper               = 0x20000007u,
    };

    // Helpers optionnels
    constexpr std::uint32_t to_underlying(Key k) noexcept {
        return static_cast<std::uint32_t>(k);
    }

    enum class EventType : std::uint8_t {
        None,
        KeyDown,
        KeyUp,
        Text,
        MouseMove,
        MouseDown,
        MouseUp,
        Wheel,
        Quit,
    };

    /// Peripherique a l'origine d'un evenement de pointeur (meme ordre que
    /// `aura::kernel::input::InputSource`).
    enum class InputSource : std::uint8_t {
        Unknown, Keyboard, Mouse, Touchpad, Touchscreen, Pen, Tablet, Gamepad,
    };

    enum MouseButton : std::uint8_t {
        LEFT = 1u << 0,
        RIGHT = 1u << 1,
        MIDDLE = 1u << 2,
    };

    struct Event {
        EventType type = EventType::None;
        std::uint32_t key = 0;
        std::uint32_t codepoint = 0;
        bool shift = false;
        bool control = false;
        bool alt = false;
        bool altgr = false;
        bool gui = false;      ///< Touche Super tenue.
        bool repeat = false;   ///< Repetition automatique d'une touche tenue.
        gfx::Point<std::int32_t> position{};
        std::int32_t wheel = 0;
        std::uint8_t buttons = 0;
        InputSource source = InputSource::Unknown;
        std::uint16_t pressure = 0;  ///< Stylet / tactile : 0..65535.
    };

    [[nodiscard]] inline Event KeyEvent(Key key, bool down, std::uint32_t codepoint,
                                        bool shift = false, bool control = false,
                                        bool alt = false, bool altgr = false) {
        Event event{};
        event.type = down ? EventType::KeyDown : EventType::KeyUp;
        event.key = static_cast<std::uint32_t>(key);
        event.codepoint = codepoint;
        event.shift = shift;
        event.control = control;
        event.alt = alt;
        event.altgr = altgr;
        return event;
    }

    [[nodiscard]] inline Event TextEvent(std::uint32_t codepoint) {
        Event event{};
        event.type = EventType::Text;
        event.codepoint = codepoint;
        return event;
    }

    [[nodiscard]] inline Event MouseEvent(EventType type, gfx::Point<std::int32_t> position,
                                          std::uint8_t buttons) {
        Event event{};
        event.type = type;
        event.position = position;
        event.buttons = buttons;
        return event;
    }

} /* namespace aura::ui */
