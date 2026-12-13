#pragma once

/**
 * @file clipboard.hpp
 * @brief Presse-papiers commun aux applications du userland.
 *
 * Les applications partagent le meme espace d'adressage et le meme fil
 * d'execution cooperatif : un tampon statique unique suffit, sans service ni
 * allocation. Le texte est copie, jamais reference.
 */

#include <cstddef>

#include "lib/text.hpp"

namespace aura::runtime {

    class Clipboard {
    public:
        constexpr Clipboard() = default;
        static constexpr std::size_t CAPACITY = 8192;

        static Clipboard& Shared();

        void Set(aura::kernel::lib::StringView text);
        [[nodiscard]] aura::kernel::lib::StringView Get() const { return m_text.View(); }
        [[nodiscard]] bool Empty() const { return m_text.Empty(); }
        void Clear() { m_text.Clear(); }

    private:
        aura::kernel::lib::BasicText<CAPACITY> m_text{};
    };

} /* namespace aura::runtime */
