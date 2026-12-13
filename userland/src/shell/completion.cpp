#include "shell/completion.hpp"

#include "shell/catalog.hpp"

namespace aura::shell {

namespace {

    using aura::kernel::lib::String;
    using aura::kernel::lib::StringView;

    [[nodiscard]] bool IsWordCharacter(char character) {
        return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
               (character >= '0' && character <= '9') || character == '_' || character == '-';
    }

    [[nodiscard]] bool StartsWith(StringView text, StringView prefix) {
        if (prefix.Size() > text.Size()) return false;
        for (std::size_t index = 0; index < prefix.Size(); ++index) {
            if (text[index] != prefix[index]) return false;
        }
        return true;
    }

    /// Debut de la chaine qui contient `cursor`, ou -1 hors chaine.
    [[nodiscard]] long OpenStringStart(StringView input, std::size_t cursor) {
        long start = -1;
        char quote = '\0';
        bool comment = false;
        for (std::size_t index = 0; index < cursor && index < input.Size(); ++index) {
            const char character = input[index];
            if (comment) {
                if (character == '\n') comment = false;
                continue;
            }
            if (quote != '\0') {
                if (character == '\\') {
                    ++index;
                } else if (character == quote || character == '\n') {
                    quote = '\0';
                    start = -1;
                }
                continue;
            }
            if (character == '#') {
                comment = true;
            } else if (character == '"' || character == '\'') {
                quote = character;
                start = static_cast<long>(index);
            }
        }
        return quote != '\0' ? start : -1;
    }

    class Collector {
    public:
        Collector(Completion& result, StringView prefix) : m_result(result), m_prefix(prefix) {}

        void Add(StringView name, StringView suffix) {
            if (m_result.candidates.GetSize() >= MAX_COMPLETIONS) return;
            if (!StartsWith(name, m_prefix)) return;
            for (std::size_t index = 0; index < m_result.candidates.GetSize(); ++index) {
                if (m_result.candidates[index].label.View() == name) return;
            }
            CompletionCandidate candidate;
            candidate.label = name;
            candidate.replacement = name;
            candidate.replacement.Append(suffix);
            m_result.candidates.PushBack(static_cast<CompletionCandidate&&>(candidate));
        }

    private:
        Completion& m_result;
        StringView m_prefix;
    };

    /// Suffixe d'un appel : `()` sans parametre, `(` sinon.
    [[nodiscard]] StringView CallSuffix(const CommandInfo& info) {
        return info.HasParameters() ? StringView{"("} : StringView{"()"};
    }

    void SortCandidates(Completion& result) {
        // Tri par insertion : quelques dizaines de candidats au plus.
        auto& items = result.candidates;
        for (std::size_t index = 1; index < items.GetSize(); ++index) {
            std::size_t position = index;
            while (position > 0) {
                const StringView left = items[position - 1].label.View();
                const StringView right = items[position].label.View();
                std::size_t common = 0;
                while (common < left.Size() && common < right.Size() && left[common] == right[common]) ++common;
                const bool greater = common < left.Size() &&
                                     (common == right.Size() ||
                                      static_cast<unsigned char>(left[common]) >
                                          static_cast<unsigned char>(right[common]));
                if (!greater) break;
                CompletionCandidate swap = static_cast<CompletionCandidate&&>(items[position - 1]);
                items[position - 1] = static_cast<CompletionCandidate&&>(items[position]);
                items[position] = static_cast<CompletionCandidate&&>(swap);
                --position;
            }
        }
    }

    void ComputeCommon(Completion& result) {
        result.common.Clear();
        if (result.candidates.GetSize() == 0) return;
        const StringView first = result.candidates[0].replacement.View();
        std::size_t length = first.Size();
        for (std::size_t index = 1; index < result.candidates.GetSize(); ++index) {
            const StringView other = result.candidates[index].replacement.View();
            std::size_t common = 0;
            while (common < length && common < other.Size() && first[common] == other[common]) ++common;
            length = common;
        }
        // Ne jamais couper un point de code UTF-8 en deux.
        while (length > 0 && length < first.Size() &&
               (static_cast<unsigned char>(first[length]) & 0xC0u) == 0x80u) {
            --length;
        }
        result.common = first.Sub(0, length);
    }

    void CompletePath(StringView input, std::size_t quote, std::size_t cursor,
                      const CompletionSources& sources, Completion& result) {
        result.start = quote + 1;
        result.end = cursor;
        if (sources.list_directory == nullptr) return;
        const StringView typed = input.Sub(result.start, cursor - result.start);
        std::size_t slash = typed.Size();
        while (slash > 0 && typed[slash - 1] != '/') --slash;
        const StringView directory_part = typed.Sub(0, slash);
        const StringView base = typed.Sub(slash, typed.Size() - slash);

        aura::kernel::lib::BasicText<512> directory;
        if (directory_part.Empty() || directory_part[0] != '/') {
            directory.Assign(sources.working_directory.Empty() ? StringView{"/"} : sources.working_directory);
            if (!directory_part.Empty()) {
                if (directory.Size() == 0 || directory.View()[directory.Size() - 1] != '/') directory.Append('/');
                directory.Append(directory_part);
            }
        } else {
            directory.Assign(directory_part);
        }
        // `/etc/` et `/etc` designent le meme repertoire pour le systeme.
        if (directory.Size() > 1 && directory.View()[directory.Size() - 1] == '/') {
            directory.Truncate(directory.Size() - 1);
        }

        for (std::size_t index = 0; result.candidates.GetSize() < MAX_COMPLETIONS; ++index) {
            String name;
            bool is_directory = false;
            if (!sources.list_directory(sources.context, directory.View(), index, name, is_directory)) break;
            if (name.View() == StringView{"."} || name.View() == StringView{".."}) continue;
            if (!StartsWith(name.View(), base)) continue;
            CompletionCandidate candidate;
            candidate.label = name.View();
            if (is_directory) candidate.label.PushBack('/');
            candidate.replacement = directory_part;
            candidate.replacement.Append(name.View());
            if (is_directory) candidate.replacement.PushBack('/');
            result.candidates.PushBack(static_cast<CompletionCandidate&&>(candidate));
        }
    }

    struct SymbolVisit {
        Collector* collector;
    };

} /* namespace */

void Complete(StringView input, std::size_t cursor, const CompletionSources& sources, Completion& result) {
    result.candidates.Clear();
    result.common.Clear();
    result.indent = false;
    if (cursor > input.Size()) cursor = input.Size();

    const long quote = OpenStringStart(input, cursor);
    if (quote >= 0) {
        CompletePath(input, static_cast<std::size_t>(quote), cursor, sources, result);
        SortCandidates(result);
        ComputeCommon(result);
        return;
    }

    std::size_t start = cursor;
    while (start > 0 && IsWordCharacter(input[start - 1])) --start;
    // Un mot ne commence pas par un chiffre ni par `-` (soustraction).
    while (start < cursor && !((input[start] >= 'a' && input[start] <= 'z') ||
                               (input[start] >= 'A' && input[start] <= 'Z') || input[start] == '_')) {
        ++start;
    }
    result.start = start;
    result.end = cursor;
    const StringView prefix = input.Sub(start, cursor - start);
    Collector collector(result, prefix);

    const bool member = start > 0 && input[start - 1] == '.';
    if (member) {
        std::size_t object_end = start - 1;
        std::size_t object_start = object_end;
        while (object_start > 0 && IsWordCharacter(input[object_start - 1])) --object_start;
        const StringView object = input.Sub(object_start, object_end - object_start);
        const bool is_namespace = (object_start == 0 || input[object_start - 1] != '.') &&
                                  IsNamespaceName(object);
        for (std::size_t index = 0; index < CommandCount(); ++index) {
            const CommandInfo& info = CommandAt(index);
            if (is_namespace) {
                if (info.kind == CommandKind::Native && info.Group() == object) {
                    collector.Add(info.Member(), CallSuffix(info));
                }
            } else if (info.kind == CommandKind::TextMethod || info.kind == CommandKind::ListMethod ||
                       info.kind == CommandKind::TableMethod) {
                collector.Add(info.Member(), CallSuffix(info));
            }
        }
        SortCandidates(result);
        ComputeCommon(result);
        return;
    }

    if (prefix.Empty()) {
        // Debut de ligne ou apres un blanc : Tab indente, comme dans un
        // editeur, plutot que de proposer tout le vocabulaire.
        result.indent = true;
        return;
    }

    for (std::size_t index = 0; index < CommandCount(); ++index) {
        const CommandInfo& info = CommandAt(index);
        if (info.kind == CommandKind::Builtin) collector.Add(StringView{info.name}, CallSuffix(info));
    }
    static constexpr const char* NAMESPACES[] = {
        "system", "memory", "file", "directory", "device", "driver", "disk", "task",
        "user", "shell", "mouse", "date", "service", "app", "display", "history",
    };
    for (const char* name : NAMESPACES) collector.Add(StringView{name}, StringView{"."});
    static constexpr const char* WORDS[] = {
        "let", "var", "const", "fn", "class", "extends", "if", "else", "while", "do", "for",
        "in", "break", "continue", "switch", "case", "return", "new", "this", "super",
        "static", "abstract", "enum", "namespace", "and", "or", "not", "xor", "is", "as",
        "true", "false", "nil", "answer",
    };
    for (const char* word : WORDS) collector.Add(StringView{word}, StringView{});

    if (sources.symbols != nullptr) {
        SymbolVisit visit{&collector};
        sources.symbols(
            sources.context,
            [](void* context, StringView name, int kind) {
                auto* state = static_cast<SymbolVisit*>(context);
                state->collector->Add(name, kind == 1 ? StringView{"("} : StringView{});
            },
            &visit);
    }

    SortCandidates(result);
    ComputeCommon(result);
}

} /* namespace aura::shell */
