#pragma once

/**
 * @file raw.hpp
 * @brief Evenements d'entree bruts, tels que les pilotes les observent.
 *
 * ## Le noyau rapporte, le userland interprete
 * Un pilote d'entree ne fait que decoder son protocole materiel (octets PS/2,
 * evenements evdev de virtio-input...) vers quelques formes minimales :
 * - une touche physique (`Scancode`, numerotation USB HID) appuyee ou relachee ;
 * - un deplacement relatif du pointeur (souris), molette et boutons ;
 * - une position absolue normalisee (tablette, stylet, ecran ou pave
 *   tactile), avec pression et nombre de contacts ;
 * - un bouton ou un axe de manette.
 *
 * Chaque enregistrement porte sa **source** : le pilote identifie la nature du
 * peripherique a partir de ses capacites declarees (axes, boutons, proprietes),
 * comme le fait udev. Tout ce qui releve de la politique — modificateurs,
 * disposition, curseur borne a l'ecran, gestes, conversion d'une manette en
 * pointeur — appartient au gestionnaire d'entree du userland
 * (`userland/include/input/manager.hpp`).
 */

#include <cstdint>

#include "input/scancode.hpp"

namespace aura::kernel::input {

    /// Nature du peripherique qui a produit l'evenement.
    enum class InputSource : std::uint8_t {
        Unknown = 0,
        Keyboard,
        Mouse,        ///< Deplacements relatifs (souris, boule).
        Touchpad,     ///< Pave tactile : positions absolues d'un doigt, sans ecran.
        Touchscreen,  ///< Ecran tactile : le contact designe directement un point.
        Pen,          ///< Stylet de tablette graphique : position, pression, boutons.
        Tablet,       ///< Pointeur absolu sans stylet (tablette de QEMU, ecran distant).
        Gamepad,      ///< Manette : boutons et axes analogiques.
    };

    /// Nom lisible d'une source, pour le journal et les diagnostics.
    [[nodiscard]] const char* Describe(InputSource source);

    enum class RawKind : std::uint8_t {
        None = 0,
        Key,       ///< `scancode` + `pressed`
        Pointer,   ///< `dx`, `dy`, `wheel`, `buttons`
        Absolute,  ///< `x`, `y` (0..65535), `buttons`, `pressure`, `contacts`, `wheel`
        Gamepad,   ///< `control` + `pressed` (bouton) ou `value` (axe)
    };

    /// Boutons du pointeur (masque `RawEvent::buttons`).
    enum PointerButton : std::uint8_t {
        POINTER_LEFT   = 1u << 0,
        POINTER_RIGHT  = 1u << 1,
        POINTER_MIDDLE = 1u << 2,
    };

    /// Commandes de manette, independantes du modele (disposition Xbox).
    enum class GamepadControl : std::uint8_t {
        South = 0, East, West, North,
        LeftShoulder, RightShoulder, Back, Start, Guide, LeftStick, RightStick,
        DpadUp, DpadDown, DpadLeft, DpadRight,
        // Axes : valeur normalisee de -32768 a 32767 (gachettes : 0 a 32767).
        AxisLeftX = 32, AxisLeftY, AxisRightX, AxisRightY, AxisLeftTrigger, AxisRightTrigger,
    };

    [[nodiscard]] constexpr bool IsAxis(GamepadControl control) {
        return static_cast<std::uint8_t>(control) >= static_cast<std::uint8_t>(GamepadControl::AxisLeftX);
    }

    /// Echelle des coordonnees absolues : 0 a 65535 sur toute la surface.
    inline constexpr std::uint32_t ABSOLUTE_MAX = 65535;

    struct RawEvent {
        RawKind kind = RawKind::None;
        InputSource source = InputSource::Unknown;
        std::uint8_t device = 0;             ///< Numero du peripherique, stable pendant la session.
        bool pressed = false;                ///< Key / Gamepad : appui (sinon relachement).
        std::uint8_t buttons = 0;            ///< Pointer / Absolute : etat complet des boutons.
        std::uint8_t contacts = 0;           ///< Absolute tactile : doigts poses.
        GamepadControl control = GamepadControl::South;
        Scancode scancode = Scancode::Unknown;
        std::int16_t dx = 0;                 ///< Pointer : vers la droite.
        std::int16_t dy = 0;                 ///< Pointer : vers le bas (axe ecran).
        std::int16_t wheel = 0;              ///< Crans de molette, positif vers le haut.
        std::uint16_t x = 0;                 ///< Absolute : 0..ABSOLUTE_MAX.
        std::uint16_t y = 0;
        std::uint16_t pressure = 0;          ///< Absolute : 0..65535, 0 si inconnue.
        std::int32_t value = 0;              ///< Gamepad : valeur d'un axe.
        std::uint64_t timestamp_ms = 0;      ///< Renseigne par `Publish`.

        [[nodiscard]] static constexpr RawEvent Key(Scancode code, bool down,
                                                    std::uint8_t device = 0) {
            RawEvent event{};
            event.kind = RawKind::Key;
            event.source = InputSource::Keyboard;
            event.device = device;
            event.scancode = code;
            event.pressed = down;
            return event;
        }

        [[nodiscard]] static constexpr RawEvent Pointer(std::int16_t dx, std::int16_t dy,
                                                        std::int16_t wheel,
                                                        std::uint8_t buttons,
                                                        InputSource source = InputSource::Mouse,
                                                        std::uint8_t device = 0) {
            RawEvent event{};
            event.kind = RawKind::Pointer;
            event.source = source;
            event.device = device;
            event.dx = dx;
            event.dy = dy;
            event.wheel = wheel;
            event.buttons = buttons;
            return event;
        }

        [[nodiscard]] static constexpr RawEvent Absolute(InputSource source, std::uint16_t x,
                                                         std::uint16_t y, std::uint8_t buttons,
                                                         std::uint16_t pressure = 0,
                                                         std::uint8_t contacts = 0,
                                                         std::uint8_t device = 0) {
            RawEvent event{};
            event.kind = RawKind::Absolute;
            event.source = source;
            event.device = device;
            event.x = x;
            event.y = y;
            event.buttons = buttons;
            event.pressure = pressure;
            event.contacts = contacts;
            return event;
        }

        [[nodiscard]] static constexpr RawEvent GamepadButton(GamepadControl control, bool down,
                                                              std::uint8_t device = 0) {
            RawEvent event{};
            event.kind = RawKind::Gamepad;
            event.source = InputSource::Gamepad;
            event.device = device;
            event.control = control;
            event.pressed = down;
            return event;
        }

        [[nodiscard]] static constexpr RawEvent GamepadAxis(GamepadControl control,
                                                            std::int32_t value,
                                                            std::uint8_t device = 0) {
            RawEvent event{};
            event.kind = RawKind::Gamepad;
            event.source = InputSource::Gamepad;
            event.device = device;
            event.control = control;
            event.value = value;
            return event;
        }
    };

    /// Traduit un code PS/2 « set 1 » (prefixe E0 compris) en touche physique.
    /// Partage par le pilote PS/2 et par virtio-input, dont les codes evdev
    /// reprennent la meme numerotation pour le bloc principal.
    [[nodiscard]] Scancode FromSet1(std::uint8_t code, bool extended);

    /// Traduit un code de touche evdev (Linux `KEY_*`) en touche physique.
    [[nodiscard]] Scancode FromEvdev(std::uint16_t code);

} /* namespace aura::kernel::input */
