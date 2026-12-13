#include "config/flat_json.hpp"

namespace aura::config {

namespace {

    [[nodiscard]] bool IsSpace(char character) {
        return character == ' ' || character == '\t' || character == '\r' ||
               character == '\n';
    }

    void SkipSpace(aura::kernel::lib::StringView source, std::size_t& index) {
        while (index < source.Size() && IsSpace(source[index])) ++index;
    }

    bool ParseString(aura::kernel::lib::StringView source, std::size_t& index,
                     aura::kernel::lib::BasicText<192>& output);

    bool ParseArray(aura::kernel::lib::StringView source, std::size_t& index,
                    aura::kernel::lib::BasicText<192>& output) {
        output.Clear();
        if (index >= source.Size() || source[index] != '[') return false;
        ++index;
        SkipSpace(source, index);
        bool first = true;
        while (index < source.Size() && source[index] != ']') {
            if (!first) output.Append(',');
            first = false;
            if (source[index] == '"') {
                aura::kernel::lib::BasicText<192> item;
                if (!ParseString(source, index, item)) return false;
                output.Append(item.View());
            } else {
                const std::size_t start = index;
                while (index < source.Size() && source[index] != ',' &&
                       source[index] != ']') {
                    ++index;
                }
                aura::kernel::lib::BasicText<32> item;
                item.Assign(source.Sub(start, index - start));
                item.Trim();
                output.Append(item.View());
            }
            SkipSpace(source, index);
            if (index < source.Size() && source[index] == ',') {
                ++index;
                SkipSpace(source, index);
            }
        }
        if (index >= source.Size() || source[index] != ']') return false;
        ++index;
        return true;
    }

    bool ParseString(aura::kernel::lib::StringView source, std::size_t& index,
                     aura::kernel::lib::BasicText<192>& output) {
        output.Clear();
        if (index >= source.Size() || source[index] != '"') return false;
        ++index;
        while (index < source.Size()) {
            const char character = source[index++];
            if (character == '"') return true;
            if (character != '\\') {
                output.Append(character);
                continue;
            }
            if (index >= source.Size()) return false;
            const char escaped = source[index++];
            switch (escaped) {
            case 'n': output.Append('\n'); break;
            case 't': output.Append('\t'); break;
            case 'r': output.Append('\r'); break;
            case '"': output.Append('"'); break;
            case '\\': output.Append('\\'); break;
            default: output.Append(escaped); break;
            }
        }
        return false;
    }

    void AppendEscaped(aura::kernel::lib::BasicText<2048>& output, aura::kernel::lib::StringView text) {
        output.Append('"');
        for (std::size_t index = 0; index < text.Size(); ++index) {
            const char character = text[index];
            if (character == '"' || character == '\\') output.Append('\\');
            output.Append(character);
        }
        output.Append('"');
    }

} /* namespace */

void FlatJson::SetError(const char* message) {
    m_error.Clear();
    m_error.Append(message);
}

Entry* FlatJson::FindOrAdd(aura::kernel::lib::StringView key) {
    for (std::size_t index = 0; index < m_count; ++index) {
        if (aura::kernel::lib::StringView{m_entries[index].key} == key) {
            return &m_entries[index];
        }
    }
    if (m_count >= MAX_ENTRIES) return nullptr;
    Entry& entry = m_entries[m_count++];
    entry = Entry{};
    const std::size_t length = key.Size() < sizeof(entry.key) - 1
                                   ? key.Size()
                                   : sizeof(entry.key) - 1;
    for (std::size_t index = 0; index < length; ++index) entry.key[index] = key[index];
    entry.key[length] = '\0';
    return &entry;
}

bool FlatJson::Parse(aura::kernel::lib::StringView source) {
    Clear();
    m_error.Clear();
    std::size_t index = 0;
    SkipSpace(source, index);
    if (index >= source.Size() || source[index] != '{') {
        SetError("objet JSON attendu");
        return false;
    }
    ++index;
    SkipSpace(source, index);
    while (index < source.Size() && source[index] != '}') {
        aura::kernel::lib::BasicText<192> key;
        if (!ParseString(source, index, key)) {
            SetError("cle JSON invalide");
            return false;
        }
        SkipSpace(source, index);
        if (index >= source.Size() || source[index] != ':') {
            SetError("':' attendu");
            return false;
        }
        ++index;
        SkipSpace(source, index);
        Entry* entry = FindOrAdd(key.View());
        if (entry == nullptr) {
            SetError("trop de cles JSON");
            return false;
        }
        if (index < source.Size() && source[index] == '"') {
            aura::kernel::lib::BasicText<192> value;
            if (!ParseString(source, index, value)) {
                SetError("chaine JSON invalide");
                return false;
            }
            entry->kind = ValueKind::String;
            for (std::size_t i = 0; i < value.Size(); ++i) entry->text[i] = value[i];
            entry->text[value.Size()] = '\0';
        } else if (index < source.Size() && source[index] == '[') {
            aura::kernel::lib::BasicText<192> value;
            if (!ParseArray(source, index, value)) {
                SetError("tableau JSON invalide");
                return false;
            }
            entry->kind = ValueKind::String;
            for (std::size_t i = 0; i < value.Size(); ++i) entry->text[i] = value[i];
            entry->text[value.Size()] = '\0';
        } else if (index < source.Size() &&
                   (source[index] == '-' || (source[index] >= '0' && source[index] <= '9'))) {
            std::int64_t value = 0;
            bool negative = false;
            if (source[index] == '-') { negative = true; ++index; }
            while (index < source.Size() && source[index] >= '0' &&
                   source[index] <= '9') {
                value = value * 10 + (source[index] - '0');
                ++index;
            }
            entry->kind = ValueKind::Integer;
            entry->number = negative ? -value : value;
        } else if (index + 4 <= source.Size() &&
                   source.Sub(index, 4) == aura::kernel::lib::StringView{"true"}) {
            entry->kind = ValueKind::Boolean;
            entry->number = 1;
            index += 4;
        } else if (index + 5 <= source.Size() &&
                   source.Sub(index, 5) == aura::kernel::lib::StringView{"false"}) {
            entry->kind = ValueKind::Boolean;
            entry->number = 0;
            index += 5;
        } else if (index + 4 <= source.Size() &&
                   source.Sub(index, 4) == aura::kernel::lib::StringView{"null"}) {
            entry->kind = ValueKind::Null;
            index += 4;
        } else {
            SetError("valeur JSON non prise en charge");
            return false;
        }
        SkipSpace(source, index);
        if (index < source.Size() && source[index] == ',') {
            ++index;
            SkipSpace(source, index);
        }
    }
    if (index >= source.Size() || source[index] != '}') {
        SetError("fin d'objet JSON attendue");
        return false;
    }
    return true;
}

const Entry* FlatJson::Find(aura::kernel::lib::StringView key) const {
    for (std::size_t index = 0; index < m_count; ++index) {
        if (aura::kernel::lib::StringView{m_entries[index].key} == key) return &m_entries[index];
    }
    return nullptr;
}

aura::kernel::lib::StringView FlatJson::String(aura::kernel::lib::StringView key, aura::kernel::lib::StringView fallback) const {
    const Entry* entry = Find(key);
    if (entry == nullptr || entry->kind != ValueKind::String) return fallback;
    return aura::kernel::lib::StringView{entry->text};
}

std::int64_t FlatJson::Integer(aura::kernel::lib::StringView key, std::int64_t fallback) const {
    const Entry* entry = Find(key);
    if (entry == nullptr) return fallback;
    if (entry->kind == ValueKind::Integer) return entry->number;
    if (entry->kind == ValueKind::Boolean) return entry->number;
    return fallback;
}

bool FlatJson::Boolean(aura::kernel::lib::StringView key, bool fallback) const {
    const Entry* entry = Find(key);
    if (entry == nullptr) return fallback;
    if (entry->kind == ValueKind::Boolean) return entry->number != 0;
    return fallback;
}

bool FlatJson::SetString(aura::kernel::lib::StringView key, aura::kernel::lib::StringView value) {
    Entry* entry = FindOrAdd(key);
    if (entry == nullptr) return false;
    entry->kind = ValueKind::String;
    const std::size_t length = value.Size() < sizeof(entry->text) - 1
                                   ? value.Size()
                                   : sizeof(entry->text) - 1;
    for (std::size_t index = 0; index < length; ++index) entry->text[index] = value[index];
    entry->text[length] = '\0';
    return true;
}

bool FlatJson::SetInteger(aura::kernel::lib::StringView key, std::int64_t value) {
    Entry* entry = FindOrAdd(key);
    if (entry == nullptr) return false;
    entry->kind = ValueKind::Integer;
    entry->number = value;
    return true;
}

bool FlatJson::SetBoolean(aura::kernel::lib::StringView key, bool value) {
    Entry* entry = FindOrAdd(key);
    if (entry == nullptr) return false;
    entry->kind = ValueKind::Boolean;
    entry->number = value ? 1 : 0;
    return true;
}

bool FlatJson::Save(aura::kernel::lib::BasicText<2048>& output) const {
    output.Clear();
    output.Append("{\n");
    for (std::size_t index = 0; index < m_count; ++index) {
        const Entry& entry = m_entries[index];
        output.Append("  ");
        AppendEscaped(output, aura::kernel::lib::StringView{entry.key});
        output.Append(": ");
        switch (entry.kind) {
        case ValueKind::String:
            AppendEscaped(output, aura::kernel::lib::StringView{entry.text});
            break;
        case ValueKind::Integer:
            output.AppendSigned(entry.number);
            break;
        case ValueKind::Boolean:
            output.Append(entry.number != 0 ? "true" : "false");
            break;
        case ValueKind::Null:
            output.Append("null");
            break;
        }
        if (index + 1 != m_count) output.Append(',');
        output.Append('\n');
    }
    output.Append("}\n");
    return true;
}

bool ListContains(aura::kernel::lib::StringView list, aura::kernel::lib::StringView item) {
    std::size_t start = 0;
    while (start <= list.Size()) {
        std::size_t end = start;
        while (end < list.Size() && list[end] != ',') ++end;
        aura::kernel::lib::BasicText<96> part;
        part.Assign(list.Sub(start, end - start));
        part.Trim();
        if (part.View() == item) return true;
        start = end + 1;
    }
    return false;
}

} /* namespace aura::config */
