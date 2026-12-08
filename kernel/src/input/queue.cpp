#include "input/queue.hpp"

#include "memory/sync/lock_guard.hpp"

namespace kernel::input {

bool EventQueue::Push(const Event& event) {
    const memory::LockGuard guard(m_lock);

    if (m_count == EVENT_CAPACITY) {
        ++m_dropped;
        return false;
    }

    m_events[m_head] = event;
    m_head = (m_head + 1) % EVENT_CAPACITY;
    ++m_count;
    return true;
}

bool EventQueue::Pop(Event& event) {
    const memory::LockGuard guard(m_lock);

    if (m_count == 0) {
        return false;
    }

    event = m_events[m_tail];
    m_tail = (m_tail + 1) % EVENT_CAPACITY;
    --m_count;
    return true;
}

std::size_t EventQueue::Count() const {
    const memory::LockGuard guard(m_lock);
    return m_count;
}

std::uint64_t EventQueue::Dropped() const {
    const memory::LockGuard guard(m_lock);
    return m_dropped;
}

constinit EventQueue g_events;

EventQueue& Events() {
    return g_events;
}

} /* namespace kernel::input */
