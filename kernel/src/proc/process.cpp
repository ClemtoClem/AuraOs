#include "proc/process.hpp"

#include "hal/timer.hpp"
#include "kernel/string.hpp"
#include "memory/sync/lock_guard.hpp"
#include "sched/runtime.hpp"

namespace aura::kernel::proc {

constinit ProcessManager g_manager;

namespace {

    void CopyName(char* destination, const char* source) {
        if (source == nullptr) {
            destination[0] = '\0';
            return;
        }
        std::size_t index = 0;
        while (source[index] != '\0' && index < PROCESS_NAME) {
            destination[index] = source[index];
            ++index;
        }
        destination[index] = '\0';
    }

    void CopyText(char* destination, const char* source) {
        if (source == nullptr) {
            destination[0] = '\0';
            return;
        }
        std::size_t index = 0;
        while (source[index] != '\0' && index + 1 < MESSAGE_TEXT) {
            destination[index] = source[index];
            ++index;
        }
        destination[index] = '\0';
    }

} /* namespace */

/// Corps commun : marque le debut, appelle le service, marque la fin.
void RunProcessTrampoline(void* argument) {
    auto* process = static_cast<Process*>(argument);
    if (process == nullptr) {
        sched::Exit();
    }

    process->m_state = ProcessState::Running;

    if (process->m_entry != nullptr) {
        process->m_entry(*process, process->m_argument);
    }

    process->m_state = ProcessState::Exited;
    process->m_exit_code = 0;
    sched::Exit();
}

void Message::SetText(const char* source) {
    CopyText(text, source);
}

bool Mailbox::Send(const Message& message) {
    const memory::LockGuard guard(m_lock);

    if (m_count == MAILBOX_CAPACITY) {
        return false;
    }
    m_messages[m_head] = message;
    m_head = (m_head + 1) % MAILBOX_CAPACITY;
    ++m_count;
    return true;
}

bool Mailbox::TryReceive(Message& message) {
    const memory::LockGuard guard(m_lock);

    if (m_count == 0) {
        return false;
    }
    message = m_messages[m_tail];
    m_tail = (m_tail + 1) % MAILBOX_CAPACITY;
    --m_count;
    return true;
}

std::size_t Mailbox::Count() const {
    const memory::LockGuard guard(m_lock);
    return m_count;
}

void Mailbox::Clear() {
    const memory::LockGuard guard(m_lock);
    m_head = 0;
    m_tail = 0;
    m_count = 0;
}

const char* Describe(ProcessState state) {
    switch (state) {
    case ProcessState::Free:
        return "libre";
    case ProcessState::Starting:
        return "demarrage";
    case ProcessState::Running:
        return "en cours";
    case ProcessState::Exited:
        return "termine";
    case ProcessState::Failed:
        return "echec";
    }
    return "?";
}

memory::MemoryStatus Process::AttachShared(lib::StringView name,
                                           memory::SharedMemory& memory) {
    if (name.IsEmpty() || name.GetLength() > PROCESS_SHARED_NAME) {
        return lib::Err(memory::MemoryError::InvalidArgument);
    }

    const memory::LockGuard guard(m_shared_lock);
    for (std::size_t index = 0; index < m_shared_count; ++index) {
        if (lib::StringView{m_shared[index].name} == name) {
            return lib::Err(memory::MemoryError::AlreadyMapped);
        }
    }
    if (m_shared_count >= PROCESS_MAX_SHARED) {
        return lib::Err(memory::MemoryError::NoSpace);
    }

    SharedBinding& binding = m_shared[m_shared_count];
    for (std::size_t index = 0; index < name.GetLength(); ++index) {
        binding.name[index] = name[index];
    }
    binding.name[name.GetLength()] = '\0';
    binding.memory                 = &memory;
    ++m_shared_count;
    return {};
}

memory::SharedMemory* Process::FindShared(lib::StringView name) const {
    const memory::LockGuard guard(m_shared_lock);
    for (std::size_t index = 0; index < m_shared_count; ++index) {
        if (lib::StringView{m_shared[index].name} == name) {
            return m_shared[index].memory;
        }
    }
    return nullptr;
}

bool Process::DetachShared(lib::StringView name) {
    const memory::LockGuard guard(m_shared_lock);
    for (std::size_t index = 0; index < m_shared_count; ++index) {
        if (lib::StringView{m_shared[index].name} != name) {
            continue;
        }
        for (std::size_t next = index + 1; next < m_shared_count; ++next) {
            m_shared[next - 1] = m_shared[next];
        }
        --m_shared_count;
        m_shared[m_shared_count] = SharedBinding{};
        return true;
    }
    return false;
}

std::size_t Process::SharedCount() const {
    const memory::LockGuard guard(m_shared_lock);
    return m_shared_count;
}

lib::Option<SharedBinding> Process::SharedAt(std::size_t index) const {
    const memory::LockGuard guard(m_shared_lock);
    if (index >= m_shared_count) {
        return lib::NONE;
    }
    return lib::Some{m_shared[index]};
}

void Process::TakeSnapshot(Snapshot& snapshot) const {
    snapshot.id = m_id;
    CopyName(snapshot.name, m_name);
    snapshot.state = m_state;
    snapshot.exit_code = m_exit_code;
    snapshot.mailbox = m_mailbox.Count();
}

bool Process::IsReapable() const {
    if (m_state == ProcessState::Free) {
        return false;
    }
    // Un processus sans fil enregistré n'a pas encore été lancé : le
    // démarrage peut encore échouer et libérer l'emplacement lui-même.
    if (!m_thread_id.IsValid()) {
        return false;
    }
    return sched::IsThreadFinished(m_thread_id);
}

void Process::Reclaim() {
    m_id = Pid{};
    m_name[0] = '\0';
    m_state = ProcessState::Free;
    m_stop = false;
    m_exit_code = 0;
    m_entry = nullptr;
    m_argument = nullptr;
    m_thread_id = sched::ThreadId{};
    m_task_class = sched::TaskClass::Other;
    m_mailbox.Clear();
    // Un processus correct détache ses mémoires partagées avant de sortir.
    // On ne garde jamais une référence au-delà de son emplacement : la table
    // ne doit pas prolonger la vie d'un objet que son propriétaire a libéré.
    {
        const memory::LockGuard guard(m_shared_lock);
        m_shared_count = 0;
    }
}

Process* ProcessManager::Start(const char* name, Entry entry, void* argument,
                               sched::Priority priority) {
    Pid::ValueType pid = 0;
    Process* slot = nullptr;
    bool retried = false;

    for (;;) {
        {
            const memory::LockGuard guard(m_lock);

            for (Process& candidate : m_processes) {
                if (candidate.m_state == ProcessState::Free) {
                    slot = &candidate;
                    break;
                }
            }
            if (slot != nullptr) {
                pid = m_next_pid++;
                if (pid == 0) {
                    pid = m_next_pid++;
                }

                slot->m_id = Pid{pid};
                slot->m_state = ProcessState::Starting;
                slot->m_stop = false;
                slot->m_exit_code = 0;
                slot->m_entry = entry;
                slot->m_argument = argument;
                slot->m_thread_id = sched::ThreadId{};
                slot->m_task_class = sched::TaskClass::Service;
                slot->m_mailbox.Clear();
                {
                    const memory::LockGuard shared_guard(slot->m_shared_lock);
                    slot->m_shared_count = 0;
                }
                CopyName(slot->m_name, name);
                break;
            }
        }

        // Table pleine : les emplacements dont le fil est terminé peuvent
        // être rendus. On ne force jamais la reprise d'un processus vivant.
        if (retried) {
            return nullptr;
        }
        retried = true;
        (void)Reap();
    }

    const auto thread = sched::Spawn(&RunProcessTrampoline, slot, slot->m_name,
                                     priority, sched::TaskClass::Service);
    if (thread.IsNone()) {
        const memory::LockGuard guard(m_lock);
        slot->m_state = ProcessState::Free;
        slot->m_id = Pid{};
        slot->m_thread_id = sched::ThreadId{};
        slot->m_task_class = sched::TaskClass::Other;
        return nullptr;
    }

    {
        const memory::LockGuard guard(m_lock);
        slot->m_thread_id = thread.Unwrap()->Id();
    }
    return slot;
}

Process* ProcessManager::Find(Pid id) {
    const memory::LockGuard guard(m_lock);
    for (Process& candidate : m_processes) {
        if (candidate.m_state != ProcessState::Free && candidate.m_id == id) {
            return &candidate;
        }
    }
    return nullptr;
}

const Process* ProcessManager::Find(Pid id) const {
    const memory::LockGuard guard(m_lock);
    for (const Process& candidate : m_processes) {
        if (candidate.m_state != ProcessState::Free && candidate.m_id == id) {
            return &candidate;
        }
    }
    return nullptr;
}

Process* ProcessManager::Find(const char* name) {
    const memory::LockGuard guard(m_lock);
    for (Process& candidate : m_processes) {
        if (candidate.m_state != ProcessState::Free &&
            strcmp(candidate.m_name, name) == 0) {
            return &candidate;
        }
    }
    return nullptr;
}

Process* ProcessManager::Current() {
    sched::Thread* thread = sched::CurrentThread();
    if (thread == nullptr) {
        return nullptr;
    }
    const sched::ThreadId id = thread->Id();

    const memory::LockGuard guard(m_lock);
    for (Process& candidate : m_processes) {
        if (candidate.m_state != ProcessState::Free &&
            candidate.m_thread_id == id) {
            return &candidate;
        }
    }
    return nullptr;
}

bool ProcessManager::Send(Pid destination, const Message& message) {
    Process* process = Find(destination);
    if (process == nullptr) {
        return false;
    }
    Message stamped = message;
    if (!stamped.sender.IsValid()) {
        Process* sender = Current();
        if (sender != nullptr) {
            stamped.sender = sender->m_id;
        }
    }
    return process->m_mailbox.Send(stamped);
}

bool ProcessManager::Broadcast(const Message& message, Pid except) {
    bool delivered = false;
    const memory::LockGuard guard(m_lock);
    for (Process& process : m_processes) {
        if (process.m_state == ProcessState::Running && process.m_id != except) {
            Message stamped = message;
            stamped.sender = except;
            delivered = process.m_mailbox.Send(stamped) || delivered;
        }
    }
    return delivered;
}

bool ProcessManager::Receive(Pid id, Message& message, std::uint64_t timeout_ms) {
    const std::uint64_t start = HAL::Timer::UptimeMs();
    for (;;) {
        Process* process = Find(id);
        if (process == nullptr) {
            return false;
        }
        if (process->m_mailbox.TryReceive(message)) {
            return true;
        }
        if (timeout_ms != 0 && HAL::Timer::UptimeMs() - start >= timeout_ms) {
            return false;
        }
        (void)sched::Yield();
    }
}

bool ProcessManager::WaitForExit(Pid id, std::uint64_t timeout_ms) {
    const std::uint64_t start = HAL::Timer::UptimeMs();
    for (;;) {
        Process* process = Find(id);
        if (process == nullptr) {
            return true;
        }
        if (process->m_state == ProcessState::Exited ||
            process->m_state == ProcessState::Failed) {
            return true;
        }
        if (timeout_ms != 0 && HAL::Timer::UptimeMs() - start >= timeout_ms) {
            return false;
        }
        (void)sched::Yield();
    }
}

std::size_t ProcessManager::Count() const {
    const memory::LockGuard guard(m_lock);
    std::size_t count = 0;
    for (const Process& process : m_processes) {
        if (process.m_state != ProcessState::Free) {
            ++count;
        }
    }
    return count;
}

Process* ProcessManager::At(std::size_t index) {
    const memory::LockGuard guard(m_lock);
    for (Process& candidate : m_processes) {
        if (candidate.m_state == ProcessState::Free ||
            candidate.m_state == ProcessState::Exited ||
            candidate.m_state == ProcessState::Failed) {
            continue;
        }
        if (index == 0) {
            return &candidate;
        }
        --index;
    }
    return nullptr;
}

const Process* ProcessManager::At(std::size_t index) const {
    const memory::LockGuard guard(m_lock);
    for (const Process& candidate : m_processes) {
        if (candidate.m_state == ProcessState::Free ||
            candidate.m_state == ProcessState::Exited ||
            candidate.m_state == ProcessState::Failed) {
            continue;
        }
        if (index == 0) {
            return &candidate;
        }
        --index;
    }
    return nullptr;
}

std::size_t ProcessManager::Reap() {
    std::size_t reaped = 0;
    {
        const memory::LockGuard guard(m_lock);
        for (Process& process : m_processes) {
            if (!process.IsReapable()) {
                continue;
            }
            // L'emplacement est réutilisable : le fil s'est arrêté et ne
            // touchera plus ni sa pile, ni sa boîte aux lettres. Le statut
            // de sortie a déjà été observé par `init` au tour précédent.
            process.Reclaim();
            ++reaped;
        }
    }

    // Une fois la table des processus nettoyée, les piles des fils terminés
    // peuvent être rendues au gestionnaire physique. `sched::Reap` refuse de
    // toucher un fil qui n'est pas `Terminated`, donc le fil courant et les
    // services vivants ne risquent rien.
    if (reaped != 0) {
        (void)sched::Reap();
    }
    return reaped;
}

ProcessManager& Processes() {
    return g_manager;
}

bool InitialiseProcesses() {
    // Rien à allouer : la table est statique. L'appel existe pour rendre le
    // point d'initialisation explicite et idempotent.
    return true;
}

Process* CurrentProcess() {
    return Processes().Current();
}

} /* namespace aura::kernel::proc */
