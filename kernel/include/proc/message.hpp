#pragma once

/**
 * @file message.hpp
 * @brief Messages echanges par les services du userland.
 *
 * ## Un format fixe, volontairement pauvre
 * Un message transporte quatre scalaires et un texte court. C'est assez pour
 * une commande de terminal, une annonce de peripherique ou une reponse de
 * service, et c'est surtout assez petit pour tenir dans une file statique :
 * aucune allocation ne peut echouer au milieu d'un echange.
 *
 * Le texte est copie, jamais reference : l'emetteur peut reutiliser son tampon
 * des que `Send` a rendu la main.
 */

#include <cstddef>
#include <cstdint>

#include "memory/sync/spinlock.hpp"

namespace aura::kernel::proc {

    inline constexpr std::size_t MESSAGE_TEXT = 256;
    inline constexpr std::size_t MAILBOX_CAPACITY = 32;

    /// Types communs. Le userland peut en definir d'autres : le noyau ne les
    /// interprete jamais, il les transporte.
    enum class MessageKind : std::uint32_t {
        None = 0,
        Ping,
        Pong,
        Log,
        Input,
        Command,
        Response,
        DeviceEvent,
        AppOpen,
        AppDamage,
        AppClose,
        AppEvent,
        SettingsChanged,
        Quit,
    };

    /// Identifiant de processus. Zero designe « aucun ».
    class Pid {
    public:
        using ValueType = std::uint32_t;
        constexpr Pid() = default;
        constexpr explicit Pid(ValueType value) : m_value(value) {}
        [[nodiscard]] constexpr ValueType Value() const { return m_value; }
        [[nodiscard]] constexpr bool IsValid() const { return m_value != 0; }
        friend constexpr bool operator==(Pid a, Pid b) { return a.m_value == b.m_value; }
        friend constexpr bool operator!=(Pid a, Pid b) { return a.m_value != b.m_value; }
    private:
        ValueType m_value = 0;
    };

    struct Message {
        MessageKind kind = MessageKind::None;
        Pid sender{};
        std::uint64_t a = 0;
        std::uint64_t b = 0;
        std::uint64_t c = 0;
        std::uint64_t d = 0;
        char text[MESSAGE_TEXT]{};

        /// Copie une chaine dans le champ texte, en tronquant proprement.
        void SetText(const char* source);
    };

    class Mailbox {
    public:
        constexpr Mailbox() = default;
        Mailbox(const Mailbox&) = delete;
        Mailbox& operator=(const Mailbox&) = delete;

        [[nodiscard]] bool Send(const Message& message);
        [[nodiscard]] bool TryReceive(Message& message);
        [[nodiscard]] std::size_t Count() const;
        void Clear();

    private:
        mutable memory::IrqSpinlock m_lock;
        Message m_messages[MAILBOX_CAPACITY]{};
        std::size_t m_head = 0;
        std::size_t m_tail = 0;
        std::size_t m_count = 0;
    };

} /* namespace aura::kernel::proc */
