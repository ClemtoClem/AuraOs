#pragma once

/**
 * @file flat_json.hpp
 * @brief Lecteur/ecrivain JSON plat pour la configuration systeme.
 *
 * Les fichiers `/etc/aura/xxxx.json` sont des objets plats :
 *
 * ```json
 * {
 *   "description": "Compositeur et fenetres",
 *   "exec": "display",
 *   "requires": ["input.service", "device.service"],
 *   "restart": "always",
 *   "enabled": true
 * }
 * ```
 *
 * Les tableaux sont conserves comme listes separees par des virgules dans
 * `text`. Ce sous-ensemble est volontaire : pas d'allocation, pas de valeurs
 * imbriquees arbitraires, et une lecture reproductible par le noyau comme par
 * le userland.
 */

#include <cstddef>
#include <cstdint>

#include "lib/text.hpp"

namespace aura::config {

    enum class ValueKind : std::uint8_t { String, Integer, Boolean, Null };

    struct Entry {
        char key[40]{};
        ValueKind kind = ValueKind::Null;
        std::int64_t number = 0;
        char text[192]{};
    };

    class FlatJson {
    public:
        static constexpr std::size_t MAX_ENTRIES = 32;

        bool Parse(aura::kernel::lib::StringView source);
        bool Save(aura::kernel::lib::BasicText<2048>& output) const;

        [[nodiscard]] const Entry* Find(aura::kernel::lib::StringView key) const;
        [[nodiscard]] aura::kernel::lib::StringView String(aura::kernel::lib::StringView key,
                                              aura::kernel::lib::StringView fallback = {}) const;
        [[nodiscard]] std::int64_t Integer(aura::kernel::lib::StringView key,
                                           std::int64_t fallback = 0) const;
        [[nodiscard]] bool Boolean(aura::kernel::lib::StringView key, bool fallback = false) const;
        [[nodiscard]] std::size_t Count() const { return m_count; }
        [[nodiscard]] const Entry& At(std::size_t index) const { return m_entries[index]; }

        bool SetString(aura::kernel::lib::StringView key, aura::kernel::lib::StringView value);
        bool SetInteger(aura::kernel::lib::StringView key, std::int64_t value);
        bool SetBoolean(aura::kernel::lib::StringView key, bool value);
        void Clear() { m_count = 0; }

        [[nodiscard]] const aura::kernel::lib::Text& Error() const { return m_error; }

    private:
        Entry* FindOrAdd(aura::kernel::lib::StringView key);
        void SetError(const char* message);

        Entry m_entries[MAX_ENTRIES]{};
        std::size_t m_count = 0;
        aura::kernel::lib::Text m_error{};
    };

    /// Compare deux listes separees par des virgules, sans allocation.
    [[nodiscard]] bool ListContains(aura::kernel::lib::StringView list, aura::kernel::lib::StringView item);

} /* namespace aura::config */
