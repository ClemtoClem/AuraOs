#include "sched/policy.hpp"

namespace aura::kernel::sched {

void PriorityRoundRobin::Push(Queue& queue, Thread& thread) {
    thread.next = nullptr;

    if (queue.tail == nullptr) {
        queue.head = &thread;
    } else {
        queue.tail->next = &thread;
    }
    queue.tail = &thread;

    ++queue.count;
    ++m_count;
}

Thread* PriorityRoundRobin::Pop(Queue& queue) {
    Thread* thread = queue.head;
    if (thread == nullptr) {
        return nullptr;
    }

    queue.head = thread->next;
    if (queue.head == nullptr) {
        queue.tail = nullptr;
    }
    thread->next = nullptr;

    --queue.count;
    --m_count;
    return thread;
}

void PriorityRoundRobin::Enqueue(Thread& thread) {
    // Un fil qui entre en file est prêt, par définition. L'affirmer ici plutôt
    // que de le supposer évite qu'un fil terminé y revienne par mégarde : la
    // transition serait alors refusée par SetState.
    thread.SetState(ThreadState::Ready);
    thread.ResetQuantum();

    Push(m_levels[thread.GetPriority().Index()], thread);
}

lib::Option<lib::RefMut<Thread>> PriorityRoundRobin::Dequeue() {
    // Du plus urgent au moins urgent : le premier niveau non vide gagne.
    for (std::size_t level = 0; level < Priority::LEVELS; ++level) {
        if (Thread* thread = Pop(m_levels[level]); thread != nullptr) {
            return lib::Some{lib::RefMut<Thread>{*thread}};
        }
    }
    return lib::NONE;
}

void PriorityRoundRobin::Yield(Thread& thread) {
    // Le fil repart en **queue** de son niveau : c'est tout le tourniquet. Le
    // remettre en tête le ferait réélire immédiatement, et les autres fils du
    // même niveau ne s'exécuteraient jamais.
    Enqueue(thread);
}

RescheduleHint PriorityRoundRobin::OnTick(Thread& current) {
    // Un fil plus urgent qu'aucun quantum ne saurait faire attendre.
    for (std::size_t level = 0; level < current.GetPriority().Index(); ++level) {
        if (m_levels[level].count != 0) {
            return RescheduleHint::Yield;
        }
    }

    if (current.Quantum().Consume()) {
        return RescheduleHint::Yield;
    }

    return RescheduleHint::Keep;
}

std::size_t PriorityRoundRobin::ReadyCount(Priority priority) const {
    return m_levels[priority.Index()].count;
}

} /* namespace aura::kernel::sched */
