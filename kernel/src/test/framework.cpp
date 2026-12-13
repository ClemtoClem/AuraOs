#include "test/framework.hpp"

#include "kernel/console.hpp"
#include "kernel/string.hpp"

/// Bornes de la section `ktests`, définies par les scripts d'édition de liens.
extern "C" const aura::kernel::test::Case __ktests_start[];
extern "C" const aura::kernel::test::Case __ktests_end[];

namespace aura::kernel::test {

const char* PhaseName(Phase phase) {
    switch (phase) {
    case Phase::Core:
      return "Core";
    case Phase::Sync:
      return "Sync";
    case Phase::Bootstrap: return "Bootstrap";
    case Phase::Pma:
       return "Pma";
    case Phase::Vmm:
       return "Vmm";
    case Phase::Heap:
      return "Heap";
    case Phase::Gfx:
      return "Gfx";
    case Phase::Dma:
       return "Dma";
    case Phase::Pci:
       return "Pci";
    case Phase::Iommu:
     return "Iommu";
    case Phase::Device: return "Device";
    case Phase::Smp:
       return "Smp";
    case Phase::Process:
      return "Process";
    case Phase::Late:
      return "Late";
    case Phase::Userland:
      return "Userland";
    case Phase::Stress:
      return "Stress";
    case Phase::Count:
     break;
    }
    return "?";
}

// ============================================================================
// CONTEXTE
// ============================================================================
void Context::Begin(const char * suite, const char* name) {
    m_suite  = suite;
    m_name   = name;
    m_failed = false;
    m_checks = 0;
}

void Context::Fail(const char* file, int line, const char* format, ...) {
    // Le premier échec interrompt la ligne « en cours » commencee par le
    // lanceur, pour que le diagnostic parte sur sa propre ligne.
    if (!m_failed) {
        Console::PrintLine("");
    }
    m_failed = true;

    Console::SetColor(Console::Color::LightRed, Console::Color::Black);
    Console::Printf("[FAILED] %s.%s : ", m_suite, m_name);
    Console::SetColor(Console::Color::LightGray, Console::Color::Black);

    va_list arguments;
    va_start(arguments, format);
    Console::VPrintf(format, arguments);
    va_end(arguments);

    // Seul le nom de fichier est affiche : le chemin complet noierait la ligne.
    const char* base = file;
    for (const char* cursor = file; *cursor != '\0'; ++cursor) {
        if (*cursor == '/') {
            base = cursor + 1;
        }
    }
    Console::Printf("  (%s:%d)\n", base, line);
}

// ============================================================================
// LANCEUR
// ============================================================================
namespace {

    /// Nombre maximal de tests que le lanceur sait ordonner.
    constexpr std::size_t MAX_CASES = 512;
    /// Table d'indirection triée. La section `ktests` étant en lecture seule,
/// le tri se fait sur ces pointeurs et non sur les descripteurs eux-memes.
    const Case* g_sorted[MAX_CASES];
    std::size_t g_sorted_count = 0;
    bool
        g_sorted_ready = false;

    std::size_t g_executed = 0;
    std::size_t g_failures = 0;

    std::size_t RegisteredCount() {
        const auto first = reinterpret_cast<std::uintptr_t>(__ktests_start);
        const auto last  = reinterpret_cast<std::uintptr_t>(__ktests_end);
        const std::size_t bytes = static_cast<std::size_t>(last - first);

        // Un reste non nul signifie que l'éditeur de liens a insere du bourrage
        // entre deux fragments : le tableau serait alors parcouru de travers et
        // le lanceur lirait des descripteurs inexistants. Mieux vaut le dire.
        if (bytes % sizeof(Case) != 0) {
            Console::SetColor(Console::Color::LightRed, Console::Color::Black);
            Console::Printf("[FAILED] section ktests mal alignée : %lu octets pour "
                            "des descripteurs de %lu\n",
                            static_cast<unsigned long>(bytes),
                            static_cast<unsigned long>(sizeof(Case)));
            Console::SetColor(Console::Color::LightGray, Console::Color::Black);
            return 0;
        }

        return bytes / sizeof(Case);
    }

    /// Ordre total : phase, puis rang, puis suite, puis nom. Le départ par les
/// noms garantit un ordre stable quel que soit l'ordre d'édition de liens.
    bool Precedes(const Case& left, const Case& right) {
        if (left.phase != right.phase) {
            return left.phase < right.phase;
        }
        if (left.order != right.order) {
            return left.order < right.order;
        }
        const int suites = strcmp(left.suite, right.suite);
        if (suites != 0) {
            return suites < 0;
        }
        return strcmp(left.name, right.name) < 0;
    }

    void SortOnce() {
        if (g_sorted_ready) {
            return;
        }
        g_sorted_ready = true;

        const std::size_t total = RegisteredCount();
        g_sorted_count = (total > MAX_CASES) ? MAX_CASES : total;

        for (std::size_t index = 0; index < g_sorted_count; ++index) {
            g_sorted[index] = &__ktests_start[index];
        }

        // Tri par insertion : sans allocation, stable, et parfaitement adapte
        // aux quelques dizaines de descripteurs en présence.
        for (std::size_t index = 1; index < g_sorted_count; ++index) {
            const Case* current = g_sorted[index];
            std::size_t position = index;
            while (position > 0 && Precedes(*current, *g_sorted[position - 1])) {
                g_sorted[position] = g_sorted[position - 1];
                --position;
            }
            g_sorted[position] = current;
        }

        if (total > MAX_CASES) {
            Console::SetColor(Console::Color::Yellow, Console::Color::Black);
            Console::Printf(
                "[TESTS] %lu tests enregistres pour %lu places : les derniers sont ignores.\n",
                static_cast<unsigned long>(total),
                static_cast<unsigned long>(MAX_CASES));
            Console::SetColor(Console::Color::LightGray, Console::Color::Black);
        }
    }

} /* namespace */

namespace Runner {

bool RunPhase(Phase phase) {
    SortOnce();

    // Rien a exécuter : on n'affiche meme pas d'en-tête, pour ne pas encombrer
    // la sortie de démarrage avec les phases encore vides.
    std::size_t planned = 0;
    for (std::size_t index = 0; index < g_sorted_count; ++index) {
        if (g_sorted[index]->phase == phase) {
            ++planned;
        }
    }
    if (planned == 0) {
        return true;
    }

    Console::SetColor(Console::Color::White, Console::Color::Black);
    Console::Printf("Tests -- phase %s (%lu) :\n", PhaseName(phase),
                    static_cast<unsigned long>(planned));
    Console::SetColor(Console::Color::LightGray, Console::Color::Black);

    Context
     context;
    std::size_t passed = 0;

    for (std::size_t index = 0; index < g_sorted_count; ++index) {
        const Case& test_case = *g_sorted[index];
        if (test_case.phase != phase) {
            continue;
        }

        context.Begin(test_case.suite, test_case.name);
        Console::Printf("  %s.%s ", test_case.suite, test_case.name);

        // Remplissage jusqu'à une colonne fixe, pour que les verdicts s'alignent.
        constexpr std::size_t COLUMN = 54;
        std::size_t written = 3 + strlen(test_case.suite) + strlen(test_case.name);
        while (written < COLUMN) {
            Console::Print(".");
            ++written;
        }

        test_case.run(context);
        ++g_executed;

        if (context.Failed()) {
            ++g_failures;
        } else {
            ++passed;
            Console::SetColor(Console::Color::LightGreen, Console::Color::Black);
            Console::Print(" OK");
            Console::SetColor(Console::Color::DarkGray, Console::Color::Black);
            Console::Printf("  (%lu vérifications)\n",
                            static_cast<unsigned long>(context.Checks()));
            Console::SetColor(Console::Color::LightGray, Console::Color::Black);
        }
    }

    const bool all_passed = (passed == planned);

    Console::SetColor(all_passed ? Console::Color::LightGreen : Console::Color::LightRed,
                      Console::Color::Black);
    Console::Printf("[TESTS] phase %s : %lu/%lu reussis\n", PhaseName(phase),
                    static_cast<unsigned long>(passed),
                    static_cast<unsigned long>(planned));
    Console::SetColor(Console::Color::LightGray, Console::Color::Black);

    return all_passed;
}

std::size_t Capacity() {
    return MAX_CASES;
}

std::size_t Registered() {
    return RegisteredCount();
}

std::size_t Executed() {
    return g_executed;
}

std::size_t Failures() {
    return g_failures;
}

void PrintSummary() {
    if (g_executed == 0) {
        return;
    }

    const bool all_passed = (g_failures == 0);
    Console::SetColor(all_passed ? Console::Color::LightGreen : Console::Color::LightRed,
                      Console::Color::Black);
    Console::Printf("[TESTS] bilan : %lu/%lu reussis sur %lu enregistres\n",
                    static_cast<unsigned long>(g_executed - g_failures),
                    static_cast<unsigned long>(g_executed),
                    static_cast<unsigned long>(RegisteredCount()));
    Console::SetColor(Console::Color::LightGray, Console::Color::Black);
}

} /* namespace Runner */

} /* namespace aura::kernel::test */
