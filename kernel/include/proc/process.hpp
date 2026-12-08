#pragma once

/**
 * @file process.hpp
 * @brief Un service executable, son identite et sa boite aux lettres.
 *
 * ## Pourquoi « processus » et pas « fil »
 * Un fil est une ressource d'execution. Un processus ajoute ce qui fait un
 * service : un identifiant stable, un nom, une file de messages et un etat
 * observable. Le noyau d'aujourd'hui les execute dans le meme espace
 * d'adressage ; la frontiere Ring 3 viendra s'inserer sous cette API sans que
 * les services changent.
 *
 * ## Arret cooperatif
 * `RequestStop` leve seulement un drapeau. Tuer un fil en cours reviendrait a
 * liberer sa pile pendant qu'il s'y execute. Un service consulte le drapeau
 * dans sa boucle et rend la main proprement.
 */

#include <cstddef>
#include <cstdint>

#include "proc/message.hpp"
#include "sched/thread.hpp"

namespace kernel::proc {

    class Process;

    /// Point d'entree d'un processus.
    using Entry = void (*)(Process& process, void* argument);

    /// Corps commun d'un processus, expose pour que la classe puisse l'ami.
    void RunProcessTrampoline(void* argument);

    enum class ProcessState : std::uint8_t {
        Free,
        Starting,
        Running,
        Exited,
        Failed,
    };

    const char* Describe(ProcessState state);

    inline constexpr std::size_t PROCESS_NAME = 31;

    class Process {
    public:
        constexpr Process() = default;
        Process(const Process&) = delete;
        Process& operator=(const Process&) = delete;

        [[nodiscard]] Pid Id() const { return m_id; }
        [[nodiscard]] const char* Name() const { return m_name; }
        [[nodiscard]] ProcessState State() const { return m_state; }
        [[nodiscard]] bool IsRunning() const { return m_state == ProcessState::Running; }
        [[nodiscard]] bool StopRequested() const { return m_stop; }
        [[nodiscard]] std::int32_t ExitCode() const { return m_exit_code; }
        [[nodiscard]] Mailbox& Box() { return m_mailbox; }
        [[nodiscard]] const Mailbox& Box() const { return m_mailbox; }

        void RequestStop() { m_stop = true; }
        void ClearStop() { m_stop = false; }

        [[nodiscard]] sched::Thread* Thread() const { return m_thread; }

        /// Etat lisible par le shell, sans exposer les champs internes.
        struct Snapshot {
            Pid id{};
            char name[PROCESS_NAME + 1]{};
            ProcessState state = ProcessState::Free;
            std::int32_t exit_code = 0;
            std::size_t mailbox = 0;
        };

        void TakeSnapshot(Snapshot& snapshot) const;

    private:
        friend class ProcessManager;
        friend void RunProcessTrampoline(void*);

        Pid m_id{};
        char m_name[PROCESS_NAME + 1]{};
        ProcessState m_state = ProcessState::Free;
        bool m_stop = false;
        std::int32_t m_exit_code = 0;
        Entry m_entry = nullptr;
        void* m_argument = nullptr;
        sched::Thread* m_thread = nullptr;
        Mailbox m_mailbox{};
    };

    /**
     * @brief Table des processus et point d'entree unique.
     *
     * Instance unique protegee par son propre verrou. Le demarrage d'un
     * processus relache le verrou avant `Spawn` : l'ordonnanceur peut
     * commuter pendant l'appel, et tenir un verrou a travers une commutation
     * serait une source d'interblocage.
     */
    class ProcessManager {
    public:
        static constexpr std::size_t MAX_PROCESSES = 24;

        ProcessManager(const ProcessManager&) = delete;
        ProcessManager& operator=(const ProcessManager&) = delete;

        /**
         * @brief Demarre un processus sur le cœur courant.
         * @returns `nullptr` si la table est pleine ou si le fil n'a pas pu
         *          etre cree.
         */
        [[nodiscard]] Process* Start(const char* name, Entry entry, void* argument,
                                     sched::Priority priority = sched::PRIORITY_NORMAL);

        [[nodiscard]] Process* Find(Pid id);
        [[nodiscard]] const Process* Find(Pid id) const;
        [[nodiscard]] Process* Find(const char* name);
        [[nodiscard]] Process* Current();

        [[nodiscard]] bool Send(Pid destination, const Message& message);
        [[nodiscard]] bool Broadcast(const Message& message, Pid except = Pid{});

        /// Attend un message, en rendant la main entre deux verifications.
        [[nodiscard]] bool Receive(Pid id, Message& message, std::uint64_t timeout_ms = 0);

        /// Attend la fin d'un processus. @returns `true` s'il s'est termine.
        [[nodiscard]] bool WaitForExit(Pid id, std::uint64_t timeout_ms = 0);

        [[nodiscard]] std::size_t Count() const;
        [[nodiscard]] std::size_t Capacity() const { return MAX_PROCESSES; }
        [[nodiscard]] Process* At(std::size_t index);
        [[nodiscard]] const Process* At(std::size_t index) const;

        /// Marque comme libres les emplacements dont le fil est terminé.
        void Reap();

        constexpr ProcessManager() = default;

    private:
        friend ProcessManager& Processes();

        Process m_processes[MAX_PROCESSES]{};
        mutable memory::IrqSpinlock m_lock;
        Pid::ValueType m_next_pid = 1;
    };

    [[nodiscard]] ProcessManager& Processes();

    /// Met le gestionnaire en service. Idempotent.
    [[nodiscard]] bool InitialiseProcesses();

    /// Raccourci : le processus courant, ou nullptr sur le fil d'amorçage.
    [[nodiscard]] Process* CurrentProcess();

} /* namespace kernel::proc */
