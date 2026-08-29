#include "kernel/string.hpp"

extern "C" {

std::size_t strlen(const char* text) {
    std::size_t length = 0;
    while (text[length] != '\0') {
        ++length;
    }
    return length;
}

int strcmp(const char* left, const char* right) {
    while (*left != '\0' && *left == *right) {
        ++left;
        ++right;
    }
    return static_cast<int>(static_cast<unsigned char>(*left)) -
           static_cast<int>(static_cast<unsigned char>(*right));
}

int strncmp(const char* left, const char* right, std::size_t count) {
    for (std::size_t index = 0; index < count; ++index) {
        if (left[index] != right[index] || left[index] == '\0') {
            return static_cast<int>(static_cast<unsigned char>(left[index])) -
                   static_cast<int>(static_cast<unsigned char>(right[index]));
        }
    }
    return 0;
}

char* strcpy(char* destination, const char* source) {
    char* cursor = destination;
    while ((*cursor++ = *source++) != '\0') {
    }
    return destination;
}

} /* extern "C" */
