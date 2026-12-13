/**
 * @file test_compiler.cpp
 * @brief Tests du compilateur Aura Shell : equivalence avec l'interpreteur
 *        d'arbre, unites, budget, builtins et fichiers .auc.
 */

#include "shell/lang/interpreter.hpp"

#include "test/framework.hpp"

namespace {

    using namespace aura::shell::lang;
    using aura::kernel::lib::String;
    using aura::kernel::lib::StringView;
    using aura::kernel::lib::Text;

    /// Hote avec quelques fichiers en memoire (scripts et .auc).
    class FileHost final : public ShellHost {
    public:
        static constexpr std::size_t MAX_FILES = 4;

        bool Call(NativeNamespace, StringView, const Value*, std::size_t, ValueArena&, Value&,
                  Text& error) override {
            error.Assign("methode factice inconnue");
            return false;
        }

        bool ReadScript(StringView path, String& source, Text& error) override {
            for (std::size_t index = 0; index < m_count; ++index) {
                if (m_names[index].View() == path) {
                    source = m_files[index];
                    return true;
                }
            }
            error.Assign("introuvable");
            return false;
        }

        bool WriteFile(StringView path, StringView bytes, Text& error) override {
            String* file = Find(path);
            if (file == nullptr) {
                if (m_count >= MAX_FILES) {
                    error.Assign("plein");
                    return false;
                }
                m_names[m_count].Assign(path);
                file = &m_files[m_count++];
            }
            *file = String{bytes};
            return true;
        }

        String* Find(StringView path) {
            for (std::size_t index = 0; index < m_count; ++index) {
                if (m_names[index].View() == path) return &m_files[index];
            }
            return nullptr;
        }

    private:
        aura::kernel::lib::BasicText<64> m_names[MAX_FILES]{};
        String m_files[MAX_FILES]{};
        std::size_t m_count = 0;
    };

    struct Outcome {
        bool ok = false;
        String output{};
        Text error{};
        aura::kernel::lib::BasicText<256> result{};
    };

    void Execute(Interpreter& vm, const char* source, Outcome& outcome) {
        outcome.ok = vm.Execute(StringView{source}, outcome.output, outcome.error);
        outcome.result.Clear();
        (void)Describe(vm.Arena(), vm.Names(), vm.LastResult(), outcome.result);
    }

    [[nodiscard]] bool Contains(StringView text, StringView part) {
        if (part.Size() > text.Size()) return false;
        for (std::size_t index = 0; index + part.Size() <= text.Size(); ++index) {
            if (text.Sub(index, part.Size()) == part) return true;
        }
        return false;
    }

    [[nodiscard]] std::uint32_t Crc32(const char* data, std::size_t size) {
        std::uint32_t crc = ~0u;
        for (std::size_t index = 0; index < size; ++index) {
            crc ^= static_cast<std::uint8_t>(data[index]);
            for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
        return ~crc;
    }

    /// Recalcule la somme d'un .auc modifie (pour tester la verification
    /// de structure, pas seulement la somme).
    void Reseal(String& file) {
        char* data = const_cast<char*>(file.View().Data());
        const std::uint32_t crc = Crc32(data + 16, file.GetLength() - 16);
        for (int byte = 0; byte < 4; ++byte) data[12 + byte] = static_cast<char>(crc >> (8 * byte));
    }

    /**
     * Programmes executes par l'arbre et par le moteur compile : sorties,
     * erreurs et resultats doivent etre identiques. Une entree = une
     * commande ; "" separe deux programmes (machines neuves).
     */
    constexpr const char* PROGRAMS[] = {
        // Arithmetique, textes, portee dynamique.
        "fn s(n) { let t = 0; let i = 0; while i < n { t = t + i * 2; i = i + 1 } return t }",
        "s(100)",
        "s(0) .. \"-\" .. s(3)",
        "fn lit() { return v }",
        "fn appel() { let v = 42; return lit() }",
        "appel()",
        "lit()",
        "",
        // Boucles, break, continue, for sur liste et texte, switch.
        "fn f(n) { let t = 0; for x in range(n) { if x % 2 == 0 { continue } t = t + x; if t > 50 { break } } return t }",
        "f(30)",
        "fn lettres(m) { let r = \"\"; for c in m { r = c .. r } return r }",
        "lettres(\"abc\")",
        "fn g(a) { switch a { case 1 { return \"un\" } case 2 { return \"deux\" } } return \"autre\" }",
        "g(1) .. g(2) .. g(3)",
        "fn h() { let k = 0; do { k = k + 1 } while k < 5; return k }",
        "h()",
        "fn b() { let i = 0; while true { i = i + 1; switch i { case 3 { break } } if i > 9 { break } } return i }",
        "b()",
        "",
        // Recursion, lambdas, appels imbriques.
        "fn fib(n) { if n < 2 { return n } return fib(n - 1) + fib(n - 2) }",
        "fib(12)",
        "let carre = fn(x) { return x * x }",
        "fn applique(f, v) { return f(f(v)) }",
        "applique(carre, 3)",
        "fn somme(a, b, c) { return a + b + c }",
        "somme(somme(1, 2, 3), carre(2), fib(5))",
        "",
        // Erreurs : lignes, debordement, inconnue, constante, division.
        "fn over(n) {\n  let x = n\n  return x * 9223372036854775807\n}",
        "over(2)",
        "fn inconnu() { return absente + 1 }",
        "inconnu()",
        "fn constante() { const c = 1; c = 2; return c }",
        "fn div(a) { return 10 / a }",
        "div(0)",
        "div(3)",
        "fn neg(a) { return -a }",
        "neg(-9223372036854775807 - 1)",
        "",
        // Types numeriques, decimaux, texte et listes.
        "fn mix(a) { let b: int8 = 3; return a + b }",
        "mix(int8(4))",
        "fn dec(a) { return a * 1.5 }",
        "dec(2.0)",
        "fn concat(l) { return l + [3] }",
        "concat([1, 2])",
        "fn compare(a, b) { return a < b }",
        "compare(\"abc\", \"abd\")",
        "compare(1, 2.5)",
        "let big: float128 = 1.5",
        "fn grand() { let y: float128 = 0.1; return y }",
        "grand()",
        "",
        // Classes, champs implicites, methodes.
        "class Compteur { let n = 0; fn plus(k) { n = n + k; return this.n } }",
        "let c = new Compteur()",
        "c.plus(2)",
        "c.plus(5)",
        "fn boucle() { let o = new Compteur(); for i in range(5) { o.plus(i) } return o.n }",
        "boucle()",
        "",
        // Pointeurs RAII dans des fonctions compilees.
        "class R { let id = 0; fn init(i) { this.id = i } }",
        "fn garde() { let p = own new R(3); return p.id }",
        "garde()",
        "fn libere() { let p = own new R(1); drop p; return p }",
        "libere()",
        "fn transfert() { let p = own new R(5); let q = move p; return q.id }",
        "transfert()",
        "fn fabrique(n) { let p = own new R(n); return p }",
        "let x = fabrique(8)",
        "x.id",
        "",
        // Enum @text, namespace, pipe et answer.
        "@text enum Couleur { Rouge, Vert }",
        "fn nom(c) { if c == \"Vert\" { return \"v\" } return \"?\" }",
        "nom(Couleur.Vert) .. nom(Couleur.Rouge)",
        "namespace M { let a = 1; fn f() { return 2 } }",
        "fn ns() { return M.a + M.f() }",
        "ns()",
        "fn pipe() { return [3, 1, 2] | count() }",
        "pipe()",
        "answer + 1",
    };

    [[nodiscard]] bool Same(const Outcome& left, const Outcome& right) {
        return left.ok == right.ok && left.output.View() == right.output.View() &&
               left.error.View() == right.error.View() && left.result.View() == right.result.View();
    }

} /* namespace */

namespace {

    /// Rejoue PROGRAMS avec le moteur `engine` et compare a l'arbre.
    void CheckEquivalence(aura::kernel::test::Context& ctx, ExecutionEngine engine, const char* name) {
        FileHost host;
        Interpreter* tree = nullptr;
        Interpreter* compiled = nullptr;
        std::size_t commands = 0;
        constexpr std::size_t COUNT = sizeof(PROGRAMS) / sizeof(PROGRAMS[0]);
        for (std::size_t index = 0; index <= COUNT; ++index) {
            const bool end = index == COUNT;
            if (end || PROGRAMS[index][0] == '\0' || tree == nullptr) {
                if (compiled != nullptr) KTEST_EXPECT(compiled->CompiledRuns() > 0);
                delete tree;
                delete compiled;
                tree = nullptr;
                compiled = nullptr;
                if (end) break;
                tree = new Interpreter();
                compiled = new Interpreter();
                KTEST_ASSERT(tree != nullptr && compiled != nullptr);
                tree->SetHost(&host);
                compiled->SetHost(&host);
                KTEST_ASSERT(tree->SetEngine(ExecutionEngine::Tree));
                KTEST_ASSERT(compiled->SetEngine(engine));
                if (PROGRAMS[index][0] == '\0') continue;
            }
            Outcome expected;
            Outcome actual;
            Execute(*tree, PROGRAMS[index], expected);
            Execute(*compiled, PROGRAMS[index], actual);
            ++commands;
            if (!Same(expected, actual)) {
                KTEST_FAIL("%s, commande %u divergente : %s\n  arbre : %d <%s> <%s> <%s>\n  %s : %d <%s> <%s> <%s>", name,
                           static_cast<unsigned>(index), PROGRAMS[index], expected.ok ? 1 : 0, expected.error.CStr(),
                           expected.result.CStr(), expected.output.ToCStr(), name, actual.ok ? 1 : 0,
                           actual.error.CStr(), actual.result.CStr(), actual.output.ToCStr());
            }
            KTEST_EXPECT_EQ(compiled->LivePointers(), tree->LivePointers());
        }
        KTEST_EXPECT(commands > 50);
    }

} /* namespace */

REGISTER_TEST(compiler, equivalence_bytecode, aura::kernel::test::Phase::Userland, 10) {
    CheckEquivalence(ctx, ExecutionEngine::Bytecode, "bytecode");
}

REGISTER_TEST(compiler, equivalence_natif, aura::kernel::test::Phase::Userland, 11) {
    // Moteur par defaut des architectures prises en charge.
    auto* probe = new Interpreter();
    KTEST_ASSERT(probe != nullptr);
    const bool native = probe->CurrentEngine() == ExecutionEngine::Native;
    delete probe;
    KTEST_ASSERT(native);
    CheckEquivalence(ctx, ExecutionEngine::Native, "natif");
}

REGISTER_TEST(compiler, unites_et_desassemblage, aura::kernel::test::Phase::Userland, 20) {
    FileHost host;
    auto* vm = new Interpreter();
    KTEST_ASSERT(vm != nullptr);
    vm->SetHost(&host);
    Outcome outcome;
    Execute(*vm, "fn carre(n: int) -> int { return n * n }", outcome);
    KTEST_ASSERT(outcome.ok);
    KTEST_EXPECT(vm->UnitCount() >= 1);
    const std::uint32_t runs = vm->CompiledRuns();
    Execute(*vm, "carre(7)", outcome);
    KTEST_ASSERT(outcome.ok);
    KTEST_EXPECT(outcome.result.View() == StringView{"49"});
    KTEST_EXPECT(vm->CompiledRuns() > runs);
    Execute(*vm, "disasm(carre)", outcome);
    KTEST_ASSERT(outcome.ok);
    KTEST_EXPECT(Contains(outcome.output.View(), "MulInt"));
    KTEST_EXPECT(Contains(outcome.output.View(), "unite carre("));
    // Moteur natif par defaut : l'unite executee porte du code machine.
    KTEST_EXPECT(Contains(outcome.output.View(), ", natif "));
    // Boucle : saut conditionnel entier fusionne et increment immediat.
    Execute(*vm, "fn t(n) { let i = 0; while i < n { i = i + 1 } return i }", outcome);
    Execute(*vm, "disasm(t)", outcome);
    KTEST_EXPECT(Contains(outcome.output.View(), "BranchInt"));
    KTEST_EXPECT(Contains(outcome.output.View(), "AddIntImm"));
    Execute(*vm, "t(1000)", outcome);
    KTEST_EXPECT(outcome.result.View() == StringView{"1000"});
    delete vm;
}

REGISTER_TEST(compiler, moteurs_et_budget, aura::kernel::test::Phase::Userland, 30) {
    FileHost host;
    auto* vm = new Interpreter();
    KTEST_ASSERT(vm != nullptr);
    vm->SetHost(&host);
    Outcome outcome;
    Execute(*vm, "engine()", outcome);
    KTEST_EXPECT(outcome.result.View() == StringView{"natif"});
    Execute(*vm, "engine(\"turbo\")", outcome);
    KTEST_EXPECT_FALSE(outcome.ok);
    // Une boucle sans fin dans du code compile reste bornee par le budget.
    Execute(*vm, "fn sans_fin(n) { let i = 0; while i < n { i = i + 0 } return i }", outcome);
    KTEST_ASSERT(outcome.ok);
    Execute(*vm, "sans_fin(1)", outcome);
    KTEST_EXPECT_FALSE(outcome.ok);
    KTEST_EXPECT(Contains(outcome.error.View(), "budget"));
    Execute(*vm, "engine(\"arbre\")", outcome);
    KTEST_EXPECT(outcome.result.View() == StringView{"arbre"});
    KTEST_EXPECT_EQ(vm->CurrentEngine(), ExecutionEngine::Tree);
    const std::uint32_t runs = vm->CompiledRuns();
    Execute(*vm, "fn un() { return 1 }\nun()", outcome);
    KTEST_EXPECT(outcome.ok);
    KTEST_EXPECT_EQ(vm->CompiledRuns(), runs);
    Execute(*vm, "engine(\"bytecode\")", outcome);
    KTEST_EXPECT(outcome.ok);
    Execute(*vm, "sans_fin(1)", outcome);
    KTEST_EXPECT(Contains(outcome.error.View(), "budget"));
    Execute(*vm, "engine(\"natif\")", outcome);
    KTEST_EXPECT(outcome.ok);
    delete vm;
}

REGISTER_TEST(compiler, fichiers_auc, aura::kernel::test::Phase::Userland, 40) {
    FileHost host;
    const char* script =
        "fn carre(n: int) -> int { return n * n }\n"
        "fn somme(n) {\n"
        "    let t = 0\n"
        "    for x in range(n) { t = t + carre(x) }\n"
        "    return t\n"
        "}\n"
        "echo(\"total : \" .. somme(10))\n";
    Text ignored;
    KTEST_ASSERT(host.WriteFile("p.aura", script, ignored));
    KTEST_ASSERT(host.WriteFile("faux.aura", "fn f() { return 1 + \"a\" * 2 }\nlet x: int = \"t\"\n", ignored));

    auto* vm = new Interpreter();
    KTEST_ASSERT(vm != nullptr);
    vm->SetHost(&host);
    Outcome outcome;
    // Rapport : resume et desassemblage, sans rien executer.
    Execute(*vm, "compile(\"p.aura\")", outcome);
    KTEST_ASSERT(outcome.ok);
    KTEST_EXPECT(outcome.result.View() == StringView{"true"});
    KTEST_EXPECT(Contains(outcome.output.View(), "p.aura : 3 unites"));
    KTEST_EXPECT(Contains(outcome.output.View(), "programme :"));
    KTEST_EXPECT_FALSE(Contains(outcome.output.View(), "total : 285"));  // rien n'est execute
    // Compilation stricte refusee : diagnostics avec fichier et ligne.
    Execute(*vm, "compile(\"faux.aura\", \"faux.auc\")", outcome);
    KTEST_ASSERT(outcome.ok);
    KTEST_EXPECT(outcome.result.View() == StringView{"false"});
    KTEST_EXPECT(Contains(outcome.output.View(), "faux.aura:2: erreur:"));
    KTEST_EXPECT(host.Find("faux.auc") == nullptr);

    Execute(*vm, "compile(\"p.aura\", \"p.auc\")", outcome);
    KTEST_ASSERT(outcome.ok);
    KTEST_EXPECT(outcome.result.View() == StringView{"true"});
    String* file = host.Find("p.auc");
    KTEST_ASSERT(file != nullptr);
    KTEST_EXPECT(file->View().StartsWith("AUC1"));
    const String original = *file;
    delete vm;

    // Une autre machine charge le fichier sans analyse ni compilation.
    vm = new Interpreter();
    KTEST_ASSERT(vm != nullptr);
    vm->SetHost(&host);
    Execute(*vm, "run(\"p.auc\")", outcome);
    KTEST_EXPECT(outcome.ok);
    KTEST_EXPECT(Contains(outcome.output.View(), "total : 285"));
    KTEST_EXPECT(vm->UnitCount() >= 2);
    Execute(*vm, "somme(4)", outcome);
    KTEST_EXPECT(outcome.result.View() == StringView{"14"});

    // Octet altere : somme CRC32 fausse.
    char* data = const_cast<char*>(file->View().Data());
    data[file->GetLength() - 3] = static_cast<char>(data[file->GetLength() - 3] ^ 0x5A);
    Execute(*vm, "run(\"p.auc\")", outcome);
    KTEST_EXPECT_FALSE(outcome.ok);
    KTEST_EXPECT(Contains(outcome.error.View(), "corrompu"));
    // Meme alteration, somme recalculee : la structure est verifiee.
    Reseal(*file);
    Execute(*vm, "run(\"p.auc\")", outcome);
    KTEST_EXPECT_FALSE(outcome.ok);
    KTEST_EXPECT(Contains(outcome.error.View(), ".auc"));
    // Fichier tronque.
    *file = String{original.View().Sub(0, original.GetLength() - 10)};
    Execute(*vm, "run(\"p.auc\")", outcome);
    KTEST_EXPECT_FALSE(outcome.ok);
    // Source modifie (meme taille) : l'empreinte de l'arbre ne correspond plus.
    *file = original;
    data = const_cast<char*>(file->View().Data());
    for (std::size_t index = 16; index + 5 < file->GetLength(); ++index) {
        if (StringView{data + index, 5} == StringView{"n * n"}) {
            data[index + 2] = '+';
            break;
        }
    }
    Reseal(*file);
    Execute(*vm, "run(\"p.auc\")", outcome);
    KTEST_EXPECT_FALSE(outcome.ok);
    KTEST_EXPECT(Contains(outcome.error.View(), "recompilez"));
    // Le fichier intact se charge toujours.
    *file = original;
    Execute(*vm, "run(\"p.auc\")", outcome);
    KTEST_EXPECT(outcome.ok);
    delete vm;
}
