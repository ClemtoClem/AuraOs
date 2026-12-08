#pragma once

/**
 * @file protocol.hpp
 * @brief Contrat de messages entre les services du userland.
 *
 * Les types sont explicites et numerotes : un service peut etre recompile
 * independamment, et les tests peuvent injecter un message sans demarrer
 * l'emetteur. Le noyau ne lit jamais ces valeurs — il transporte des octets
 * opaques dans `Message`.
 */

#include <cstdint>

#include "core/text.hpp"
#include "proc/message.hpp"

namespace aura::service {

    enum class Service : std::uint8_t {
        None,
        Display,
        Shell,
        Input,
        Device,
    };

    struct Registry {
        kernel::proc::Pid display{};
        kernel::proc::Pid shell{};
        kernel::proc::Pid input{};
        kernel::proc::Pid device{};
    };

    [[nodiscard]] Registry& Services();
    [[nodiscard]] kernel::proc::Pid PidOf(Service service);
    void SetPid(Service service, kernel::proc::Pid pid);
    [[nodiscard]] const char* NameOf(Service service);

    // --- Entree ---
    enum class InputKind : std::uint64_t {
        Key = 1,
        Mouse = 2,
    };

    enum InputFlag : std::uint64_t {
        INPUT_SHIFT   = 1u << 0,
        INPUT_CONTROL = 1u << 1,
        INPUT_ALT     = 1u << 2,
        INPUT_PRESSED = 1u << 3,
    };

    struct PackedMouse {
        std::int16_t x;
        std::int16_t y;
    };

    /// Trame d'entree : a = InputKind, b = code/boutons, c = drapeaux ou x, d = y.
    [[nodiscard]] kernel::proc::Message MakeKeyMessage(std::uint16_t key,
                                                       std::uint32_t codepoint,
                                                       bool pressed,
                                                       bool shift, bool control,
                                                       bool alt);
    [[nodiscard]] kernel::proc::Message MakeMouseMessage(std::int16_t x,
                                                         std::int16_t y,
                                                         std::uint8_t buttons,
                                                         std::int8_t wheel);

    // --- Shell ---
    /// a = sequence, b = flags (1 = dernier morceau, 2 = effacer l'ecran).
    [[nodiscard]] kernel::proc::Message MakeShellResponse(std::uint64_t sequence,
                                                          core::StringView text,
                                                          bool final,
                                                          bool clear);
    enum ShellFlag : std::uint64_t {
        SHELL_FINAL = 1u << 0,
        SHELL_CLEAR = 1u << 1,
    };

    [[nodiscard]] kernel::proc::Message MakeCommandMessage(core::StringView line);

    /// Demarre tous les services. @returns `false` si l'un n'a pas pu naitre.
    [[nodiscard]] bool StartAll();

} /* namespace aura::service */
