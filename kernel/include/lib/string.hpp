#pragma once
#include <cstddef>

namespace kernel::lib {

/**
 * @brief A non-owning, lightweight reference to a string.
 * 
 * Ideal for passing strings to functions without copying or allocating memory.
 */
class StringView {
private:
    const char* m_data; /**< Pointer to the character array */
    size_t m_length;    /**< Length of the string */

    /**
     * @brief Internal helper to calculate string length.
     */
    static size_t internal_strlen(const char* str) {
        size_t len = 0;
        while (str && str[len] != '\0') len++;
        return len;
    }

public:
    /**
     * @brief Constructs an empty StringView.
     */
    StringView() : m_data(nullptr), m_length(0) {}

    /**
     * @brief Constructs a StringView from a C-style string.
     * @param str Null-terminated string.
     */
    StringView(const char* str) : m_data(str), m_length(internal_strlen(str)) {}

    /**
     * @brief Constructs a StringView with an explicit length.
     * @param str Character array.
     * @param len Number of characters.
     */
    StringView(const char* str, size_t len) : m_data(str), m_length(len) {}

    /**
     * @brief Gets the length of the string view.
     * @return size_t Length of the string.
     */
    size_t length() const { return m_length; }

    /**
     * @brief Gets the raw character pointer.
     * @return const char* Pointer to the string.
     */
    const char* data() const { return m_data; }
};


/**
 * @brief Dynamically allocated string for the kernel.
 * 
 * Manages its own memory and guarantees null-termination for C-compatibility.
 */
class String {
private:
    char* m_data;       /**< Dynamically allocated null-terminated string */
    size_t m_length;    /**< Length of the string (excluding null terminator) */
    size_t m_capacity;  /**< Size of the allocated buffer */

    /**
     * @brief Reallocates the internal buffer.
     * @param new_capacity The new capacity to allocate.
     */
    void reallocate(size_t new_capacity) {
        char* new_data = new char[new_capacity];
        
        for (size_t i = 0; i < m_length; i++) {
            new_data[i] = m_data[i]; // In a real kernel, prefer move semantics here
        }

        delete[] m_data;
        m_data = new_data;
        m_capacity = new_capacity;
    }

    /**
     * @brief Internal helper to calculate string length.
     */
    static size_t internal_strlen(const char* str) {
        size_t len = 0;
        while (str && str[len] != '\0') len++;
        return len;
    }

public:
    /**
     * @brief Constructs an empty String.
     */
    String() : m_data(new char[1]), m_length(0), m_capacity(1) {
        m_data[0] = '\0';
    }

    /**
     * @brief Constructs a String from a C-style string.
     * @param str Null-terminated string to copy.
     */
    String(const char* str) {
        m_length = internal_strlen(str);
        m_capacity = m_length + 1;
        m_data = new char[m_capacity];
        
        for (size_t i = 0; i < m_length; i++) {
            m_data[i] = str[i];
        }
        m_data[m_length] = '\0';
    }

    /**
     * @brief Destroys the String and frees memory.
     */
    ~String() {
        delete[] m_data;
    }

    /**
     * @brief Copy constructor.
     * @param other The String to copy from.
     */
    String(const String& other) : m_length(other.m_length), m_capacity(other.m_capacity) {
        m_data = new char[m_capacity];
        for (size_t i = 0; i <= m_length; i++) { // Include null terminator
            m_data[i] = other.m_data[i];
        }
    }

    /**
     * @brief Accesses the C-style null-terminated string.
     * @return const char* Pointer to the string.
     */
    const char* c_str() const {
        return m_data;
    }

    /**
     * @brief Gets the length of the string.
     * @return size_t Length excluding the null terminator.
     */
    size_t length() const {
        return m_length;
    }
};

} /* namespace kernel::lib */