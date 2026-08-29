#pragma once
#include <cstddef>

namespace kernel::lib {

/**
 * @brief Dynamic array implementation for bare-metal environment.
 * 
 * Automatically resizes its internal storage when capacity is reached.
 * 
 * @tparam T Type of the elements stored in the vector.
 */
template <typename T>
class Vector {
private:
    T* m_data;          /**< Pointer to the dynamically allocated array */
    size_t m_size;      /**< Number of elements currently in the vector */
    size_t m_capacity;  /**< Maximum number of elements before reallocation is needed */

    /**
     * @brief Reallocates the internal buffer to a new capacity.
     * @param new_capacity The new capacity to allocate.
     */
    void reallocate(size_t new_capacity) {
        T* new_data = new T[new_capacity];
        
        for (size_t i = 0; i < m_size; i++) {
            new_data[i] = m_data[i]; // In a real kernel, prefer move semantics here
        }

        delete[] m_data;
        m_data = new_data;
        m_capacity = new_capacity;
    }

public:
    /**
     * @brief Constructs an empty vector.
     */
    Vector() : m_data(nullptr), m_size(0), m_capacity(0) {}

    /**
     * @brief Destroys the vector and frees the allocated memory.
     */
    ~Vector() {
        delete[] m_data;
    }

    /**
     * @brief Copy constructor.
     * @param other The vector to copy from.
     */
    Vector(const Vector& other) : m_size(other.m_size), m_capacity(other.m_capacity) {
        m_data = new T[m_capacity];
        for (size_t i = 0; i < m_size; i++) {
            m_data[i] = other.m_data[i];
        }
    }

    /**
     * @brief Appends an element to the end of the vector.
     * @param value The element to append.
     */
    void push_back(const T& value) {
        if (m_size >= m_capacity) {
            size_t new_capacity = (m_capacity == 0) ? 4 : m_capacity * 2;
            reallocate(new_capacity);
        }
        m_data[m_size] = value;
        m_size++;
    }

    /**
     * @brief Removes the last element of the vector.
     */
    void pop_back() {
        if (m_size > 0) {
            m_size--;
        }
    }

    /**
     * @brief Gets the number of elements in the vector.
     * @return size_t Current number of elements.
     */
    size_t size() const {
        return m_size;
    }

    /**
     * @brief Accesses an element at a specific index.
     * @param index The index to access.
     * @return T& Reference to the element.
     */
    T& operator[](size_t index) {
        return m_data[index];
    }
    
    const T& operator[](size_t index) const {
        return m_data[index];
    }
};

} /* namespace kernel::lib */