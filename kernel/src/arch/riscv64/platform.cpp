#include "platform.hpp"

#include <cstddef>

namespace riscv64 {

namespace {

    std::uint64_t g_timebase_frequency = 0;
    bool          g_has_zbc            = false;

    /**
     * @brief La chaîne contient-elle cette extension, comme jeton entier ?
     *
     * Une recherche de sous-chaîne ne suffirait pas : « zbc » apparaît aussi au
     * milieu d'une hypothétique « zbcx », et une extension inventée ne doit pas
     * en faire croire une autre présente. Les extensions multi-lettres d'une
     * chaîne `riscv,isa` sont séparées par des tirets bas ; un jeton est donc
     * délimité par un `_` — ou par le début et la fin de la chaîne.
     */
    [[nodiscard]] bool HasExtension(const char* isa, const char* extension) {
        if (isa == nullptr) {
            return false;
        }

        for (std::size_t start = 0; isa[start] != '\0'; ++start) {
            // Un jeton ne commence qu'après un séparateur.
            if (start != 0 && isa[start - 1] != '_') {
                continue;
            }

            std::size_t offset = 0;
            while (extension[offset] != '\0' &&
                   isa[start + offset] == extension[offset]) {
                ++offset;
            }

            if (extension[offset] != '\0') {
                continue;
            }

            // Le jeton doit s'arrêter là, et non se prolonger.
            const char after = isa[start + offset];
            if (after == '\0' || after == '_') {
                return true;
            }
        }

        return false;
    }

} /* namespace */

bool HasZbc(void) {
    return g_has_zbc;
}

void SetIsaString(const char* isa) {
    g_has_zbc = HasExtension(isa, "zbc");
}

std::uint64_t TimebaseFrequency(void) {
    return g_timebase_frequency;
}

void SetTimebaseFrequency(std::uint64_t hertz) {
    g_timebase_frequency = hertz;
}

} /* namespace riscv64 */
