#pragma once
#include <cstddef>

namespace aura::kernel::lib {

/**
 * @brief Fixed-size Circular Queue (Ring Buffer).
 * 
 * Safe for kernel usage (e.g., Interrupt Service Routines) as it performs
 * no dynamic heap allocations.
 * 
 * @tparam T Type of the elements stored.
 * @tparam CAPACITY Maximum number of elements the queue can hold.
 */
template <typename T, size_t CAPACITY>
class Queue {
private:
    T m_data[CAPACITY]; /**< Static array holding the data */
    size_t m_head;      /**< Index of the front element */
    size_t m_tail;      /**< Index where the next element will be inserted */
    size_t m_size;      /**< Current number of elements in the queue */

public:
    /**
     * @brief Constructs an empty queue.
     */
    Queue() : m_head(0), m_tail(0), m_size(0) {}

    /**
     * @brief Pushes an element to the back of the queue.
     * @param value The value to insert.
     * @return true if insertion succeeded, false if the queue is full.
     */
    bool push(const T& value) {
        if (m_size >= CAPACITY) {
            return false; // Buffer overflow
        }
        
        m_data[m_tail] = value;
        m_tail = (m_tail + 1) % CAPACITY;
        m_size++;
        return true;
    }

    /**
     * @brief Removes the element at the front of the queue.
     */
    void pop() {
        if (m_size > 0) {
            m_head = (m_head + 1) % CAPACITY;
            m_size--;
        }
    }

    /**
     * @brief Accesses the front element of the queue.
     * @return T& Reference to the front element.
     */
    T& front() {
        return m_data[m_head];
    }

    /**
     * @brief Checks if the queue is empty.
     * @return true if empty, false otherwise.
     */
    bool empty() const {
        return m_size == 0;
    }

    /**
     * @brief Gets the current number of elements in the queue.
     * @return size_t Current size.
     */
    size_t size() const {
        return m_size;
    }
};

} /* namespace aura::kernel::lib */