#pragma once

/**
 * @file scancode.hpp
 * @brief Identité physique d'une touche, indépendante de la disposition.
 *
 * Un `Scancode` nomme la touche telle qu'elle est gravée sur le clavier — ou
 * plutôt telle que la norme USB/PS-2 la désigne. Il ne dit pas quel caractère
 * elle produit : la touche située à la place du `A` QWERTY s'appelle
 * `Scancode::A`, même lorsqu'une disposition AZERTY en fait un `q`.
 *
 * C'est la séparation que SDL3 opère entre `SDL_Scancode` et `SDL_Keycode` :
 * - le pilote matériel publie un `Scancode` (voir `input/raw.hpp`) ;
 * - le gestionnaire d'entrée du userland suit les modificateurs, applique la
 *   disposition et produit la touche logique et le texte.
 *
 * Les valeurs suivent la numérotation USB HID, ce qui les rend stables et
 * permet d'ajouter un pilote USB sans refaire la table.
 */

#include <cstdint>

namespace aura::kernel::input {

    enum class Scancode : std::uint16_t {
        Unknown = 0,

        // Lettres physiques QWERTY.
        A = 4, B = 5, C = 6, D = 7, E = 8, F = 9, G = 10, H = 11,
        I = 12, J = 13, K = 14, L = 15, M = 16, N = 17, O = 18, P = 19,
        Q = 20, R = 21, S = 22, T = 23, U = 24, V = 25, W = 26, X = 27,
        Y = 28, Z = 29,

        // Rangée des chiffres.
        Num1 = 30, Num2 = 31, Num3 = 32, Num4 = 33, Num5 = 34,
        Num6 = 35, Num7 = 36, Num8 = 37, Num9 = 38, Num0 = 39,

        Return = 40,
        Escape = 41,
        Backspace = 42,
        Tab = 43,
        Space = 44,

        Minus = 45,
        Equals = 46,
        LeftBracket = 47,
        RightBracket = 48,
        Backslash = 49,
        NonUsHash = 50,
        Semicolon = 51,
        Apostrophe = 52,
        Grave = 53,
        Comma = 54,
        Period = 55,
        Slash = 56,

        CapsLock = 57,

        F1 = 58, F2 = 59, F3 = 60, F4 = 61, F5 = 62, F6 = 63,
        F7 = 64, F8 = 65, F9 = 66, F10 = 67, F11 = 68, F12 = 69,

        PrintScreen = 70,
        ScrollLock = 71,
        Pause = 72,
        Insert = 73,
        Home = 74,
        PageUp = 75,
        Delete = 76,
        End = 77,
        PageDown = 78,
        Right = 79,
        Left = 80,
        Down = 81,
        Up = 82,

        NumLockClear = 83,
        KP_Divide = 84,
        KP_Multiply = 85,
        KP_Minus = 86,
        KP_Plus = 87,
        KP_Enter = 88,
        KP_1 = 89, KP_2 = 90, KP_3 = 91, KP_4 = 92, KP_5 = 93,
        KP_6 = 94, KP_7 = 95, KP_8 = 96, KP_9 = 97, KP_0 = 98,
        KP_Period = 99,

        NonUsBackslash = 100,
        Application = 101,
        KP_Equals = 102,

        F13 = 103, F14 = 104, F15 = 105, F16 = 106,
        F17 = 107, F18 = 108, F19 = 109, F20 = 110,
        F21 = 111, F22 = 112, F23 = 113, F24 = 114,

        Execute = 116,
        Help = 117,
        Menu = 118,
        Select = 119,
        Stop = 120,
        Again = 121,
        Undo = 122,
        Cut = 123,
        Copy = 124,
        Paste = 125,
        Find = 126,
        Mute = 127,
        VolumeUp = 128,
        VolumeDown = 129,

        KP_Comma = 133,
        KP_EqualsAS400 = 134,

        International1 = 135,
        International2 = 136,
        International3 = 137,
        International4 = 138,
        International5 = 139,
        International6 = 140,
        International7 = 141,
        International8 = 142,
        International9 = 143,
        Lang1 = 144,
        Lang2 = 145,
        Lang3 = 146,
        Lang4 = 147,
        Lang5 = 148,

        LeftCtrl = 224,
        LeftShift = 225,
        LeftAlt = 226,
        LeftGui = 227,
        RightCtrl = 228,
        RightShift = 229,
        RightAlt = 230,
        RightGui = 231,
        Mode = 257,

        // Alias lisibles pour les dispositions.
        SemicolonKey = Semicolon,
        QuoteKey     = Apostrophe,
        BacktickKey  = Grave,
        EnterKey     = Return,
    };

} // namespace aura::kernel::input
