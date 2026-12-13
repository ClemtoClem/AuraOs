#include "sched/thread.hpp"

#include "kernel/memory.hpp"
#include "lib/contract.hpp"
#include "memory/vmm/page_table.hpp"

namespace aura::kernel::sched {

const char* Describe(ThreadState state) {
    switch (state) {
    case ThreadState::Created:    return "construit";
    case ThreadState::Ready:      return "prêt";
    case ThreadState::Running:    return "en cours";
    case ThreadState::Blocked:    return "bloqué";
    case ThreadState::Sleeping:   return "endormi";
    case ThreadState::Terminated: return "terminé";
    }
    return "?";
}

const char* Describe(TaskClass task_class) {
    switch (task_class) {
    case TaskClass::Kernel:  return "noyau";
    case TaskClass::User:    return "utilisateur";
    case TaskClass::Service: return "service";
    case TaskClass::Driver:  return "pilote";
    case TaskClass::Worker:  return "worker";
    case TaskClass::Idle:    return "repos";
    case TaskClass::Other:   return "autre";
    }
    return "?";
}

bool Thread::IsTransitionAllowed(ThreadState from, ThreadState to) {
    if (from == to) {
        return true;   // réaffirmer un état est sans effet, donc sans danger
    }

    switch (from) {
    case ThreadState::Created:
        return to == ThreadState::Ready || to == ThreadState::Terminated;

    case ThreadState::Ready:
        return to == ThreadState::Running || to == ThreadState::Terminated;

    case ThreadState::Running:
        return to == ThreadState::Ready || to == ThreadState::Blocked ||
               to == ThreadState::Sleeping || to == ThreadState::Terminated;

    case ThreadState::Blocked:
    case ThreadState::Sleeping:
        return to == ThreadState::Ready || to == ThreadState::Terminated;

    case ThreadState::Terminated:
        // Un fil terminé a rendu sa pile : le réélire ferait s'exécuter du code
        // sur de la mémoire redistribuée.
        return false;
    }

    return false;
}

void Thread::SetState(ThreadState state) {
    KERNEL_REQUIRE(IsTransitionAllowed(m_state, state),
                   "Thread : transition d'état interdite");
    m_state = state;
}

bool Thread::Initialise(ThreadId id, Entry entry, void* argument, const char* name,
                        Priority priority, memory::PhysicalMemoryManager& frames,
                        std::size_t stack_size, TaskClass task_class) {
    const std::uint64_t pages =
        (stack_size + memory::Page::SIZE - 1) / memory::Page::SIZE;

    // La pile vient du gestionnaire physique et non du tas : elle doit être
    // contiguë, et sa taille — plusieurs pages — la ferait passer par le chemin
    // des grandes allocations de toute façon.
    const auto stack = frames.AllocatePages(pages);
    if (stack.IsError()) {
        return false;
    }

    void* base = memory::DirectPointer<void>(stack.Value().Address());
    memset(base, 0, pages * memory::Page::SIZE);

    if (!HAL::Thread::CreateContext(m_context, base,
                                    static_cast<std::size_t>(pages * memory::Page::SIZE),
                                    entry, argument)) {
        frames.FreePages(stack.Value(), pages);
        return false;
    }

    m_id          = id;
    m_name        = (name != nullptr) ? name : "";
    m_class       = task_class;
    m_priority    = priority;
    m_state       = ThreadState::Created;
    m_runs        = 0;
    m_frames      = &frames;
    m_stack       = stack.Value();
    m_stack_pages = pages;
    ResetQuantum();

    return true;
}

void Thread::Release() {
    if (m_frames == nullptr || m_stack_pages == 0) {
        return;
    }

    m_frames->FreePages(m_stack, m_stack_pages);
    m_frames      = nullptr;
    m_stack_pages = 0;
    m_state       = ThreadState::Terminated;
}

} /* namespace aura::kernel::sched */
