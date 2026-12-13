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

#include "lib/text.hpp"
#include "proc/message.hpp"
#include "ui/event.hpp"

namespace aura::service {

    enum class Service : std::uint8_t {
        None,
        Display,
        Shell,
        Input,
        Device,
    };

    struct Registry {
        aura::kernel::proc::Pid display{};
        aura::kernel::proc::Pid shell{};
        aura::kernel::proc::Pid input{};
        aura::kernel::proc::Pid device{};
    };

    [[nodiscard]] Registry& Services();
    [[nodiscard]] aura::kernel::proc::Pid PidOf(Service service);
    void SetPid(Service service, aura::kernel::proc::Pid pid);
    [[nodiscard]] const char* NameOf(Service service);

    // --- Entree ---
    enum class InputKind : std::uint64_t {
        Key = 1,
        Mouse = 2,
        Text = 3,
    };

    enum InputFlag : std::uint64_t {
        INPUT_SHIFT   = 1u << 0,
        INPUT_CONTROL = 1u << 1,
        INPUT_ALT     = 1u << 2,
        INPUT_PRESSED = 1u << 3,
        INPUT_ALTGR   = 1u << 4,
    };

    /**
     * Trame d'entree : a = InputKind.
     * - Clavier : b = touche, c = drapeaux, d = point de code.
     * - Texte   : d = point de code.
     * - Souris  : b = boutons (octet 0) | type d'evenement (octet 1, optionnel)
     *             | source (octet 2) | pression (octets 3-4),
     *             c = x << 16 | y (16 bits signes chacun), d = molette signee.
     *
     * Le service d'entree n'indique pas le type d'un evenement souris : le
     * compositeur le deduit des transitions de boutons. Le compositeur, lui,
     * le precise en relayant vers une application, qui n'a donc rien a deviner.
     */
    [[nodiscard]] aura::kernel::proc::Message MakeKeyMessage(std::uint32_t key,
                                                       std::uint32_t codepoint,
                                                       bool pressed,
                                                       bool shift, bool control,
                                                       bool alt, bool altgr = false);
    [[nodiscard]] aura::kernel::proc::Message MakeTextMessage(std::uint32_t codepoint);
    [[nodiscard]] aura::kernel::proc::Message MakeMouseMessage(
        std::int16_t x, std::int16_t y, std::uint8_t buttons, std::int32_t wheel,
        ui::EventType type = ui::EventType::None,
        ui::InputSource source = ui::InputSource::Unknown, std::uint16_t pressure = 0);

    /// Encode un evenement d'interface (relais du compositeur vers une
    /// application). Les coordonnees souris doivent deja etre locales.
    [[nodiscard]] aura::kernel::proc::Message MakeInputMessage(const ui::Event& event);

    /// Decode une trame d'entree. Pour la souris sans type explicite, le type
    /// est deduit de `previous_buttons`, mis a jour au passage.
    [[nodiscard]] ui::Event DecodeInput(const aura::kernel::proc::Message& message,
                                        std::uint8_t& previous_buttons);

    // --- Shell ---
    /// a = sequence, b = flags (1 = dernier morceau, 2 = effacer l'ecran).
    [[nodiscard]] aura::kernel::proc::Message MakeShellResponse(std::uint64_t sequence,
                                                          aura::kernel::lib::StringView text,
                                                          bool final,
                                                          bool clear);
    enum ShellFlag : std::uint64_t {
        SHELL_FINAL = 1u << 0,
        SHELL_CLEAR = 1u << 1,
        /// Reponse : le shell attend une saisie masquee (mot de passe), le
        /// texte est l'invite. Commande : la saisie masquee elle-meme.
        SHELL_SECRET = 1u << 2,
        /// Commande tapee dans un terminal, qui peut repondre a une invite.
        SHELL_INTERACTIVE = 1u << 3,
        /// Saisie masquee abandonnee (Echap).
        SHELL_CANCELLED = 1u << 4,
        /// Commande : morceau d'une commande plus longue qu'un message ; le
        /// shell l'accumule jusqu'au morceau sans ce drapeau.
        SHELL_PARTIAL = 1u << 5,
        /// Reponse : ouvrir l'aide interactive, le texte est le sujet.
        SHELL_HELP = 1u << 6,
        /// Reponse : ce morceau est un diagnostic d'erreur.
        SHELL_ERROR = 1u << 7,
    };

    /// Reponse avec des drapeaux `ShellFlag` quelconques.
    [[nodiscard]] aura::kernel::proc::Message MakeShellResponseWith(std::uint64_t sequence,
                                                              aura::kernel::lib::StringView text,
                                                              std::uint64_t flags);
    /// Octets de commande transportes par message (`SHELL_PARTIAL`).
    inline constexpr std::size_t COMMAND_CHUNK = 240;
    /// Morceau `text` d'une commande ; `last` marque le dernier. Le decoupage
    /// respecte les caracteres UTF-8 : voir `NextCommandChunk`.
    [[nodiscard]] aura::kernel::proc::Message MakeCommandPart(aura::kernel::lib::StringView text,
                                                        bool interactive, bool last);
    /// Longueur du prochain morceau de `text` a partir de `offset` (au plus
    /// `COMMAND_CHUNK`, jamais au milieu d'un caractere UTF-8).
    [[nodiscard]] std::size_t NextCommandChunk(aura::kernel::lib::StringView text, std::size_t offset);

    /// `interactive` : la commande vient d'un terminal capable de repondre a
    /// une demande de mot de passe. Sinon une action protegee est refusee.
    [[nodiscard]] aura::kernel::proc::Message MakeCommandMessage(aura::kernel::lib::StringView line,
                                                           bool interactive = false);
    /// Reponse a une invite `SHELL_SECRET`. L'appelant efface sa copie.
    [[nodiscard]] aura::kernel::proc::Message MakeSecretMessage(aura::kernel::lib::StringView secret,
                                                          bool cancelled);
    /// Invite de saisie masquee, envoyee par le shell au terminal.
    [[nodiscard]] aura::kernel::proc::Message MakeSecretPrompt(aura::kernel::lib::StringView prompt);

    /// Demarre tous les services. @returns `false` si l'un n'a pas pu naitre.
    [[nodiscard]] bool StartAll();

} /* namespace aura::service */
