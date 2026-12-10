/**
 * @file test_language.cpp
 * @brief Tests du lexer, du parseur et de l'interpreteur Aura Shell.
 */

#include "shell/lang/interpreter.hpp"

#include "test/framework.hpp"

namespace core = aura::core;

namespace {

    using namespace aura::shell::lang;

    class FakeHost final : public ShellHost {
    public:
        bool Call(NativeNamespace ns, core::StringView method, const Value*,
                  std::size_t, ValueArena& arena, Value& result,
                  core::Text& error) override {
            if (ns == NativeNamespace::System && method == core::StringView{"name"}) {
                return arena.MakeText("aura-test", result);
            }
            error.Assign("methode factice inconnue");
            return false;
        }
    };

    [[nodiscard]] bool Run(Interpreter& vm, const char* source, FakeHost& host) {
        vm.SetHost(&host);
        core::Text output;
        core::Text error;
        return vm.Execute(core::StringView{source}, output, error);
    }

    [[nodiscard]] bool TextEquals(const Interpreter& vm, core::StringView expected) {
        return vm.Arena().Text(vm.LastResult()) == expected;
    }

} /* namespace */

REGISTER_TEST(language, arithmetique, kernel::test::Phase::Userland, 10) {
    FakeHost host;
    auto* vm = new Interpreter();
    KTEST_ASSERT(vm != nullptr);
    KTEST_ASSERT(Run(*vm, "let x = 2 + 3; x", host));
    KTEST_ASSERT_EQ(vm->LastResult().kind, ValueKind::Int);
    KTEST_ASSERT_EQ(vm->LastResult().number, 5);
    KTEST_ASSERT_EQ(vm->StepsUsed() > 0, true);
    delete vm;
}

REGISTER_TEST(language, fonctions_et_boucles, kernel::test::Phase::Userland, 20) {
    FakeHost host;
    auto* vm = new Interpreter();
    KTEST_ASSERT(vm != nullptr);
    const char* source =
        "fn double(n) { return n * 2 }\n"
        "let i = 0\n"
        "while i < 3 { i = i + 1 }\n"
        "double(21)\n";
    KTEST_ASSERT(Run(*vm, source, host));
    KTEST_ASSERT_EQ(vm->LastResult().number, 42);
    delete vm;
}

REGISTER_TEST(language, classes_et_methodes, kernel::test::Phase::Userland, 30) {
    FakeHost host;
    auto* vm = new Interpreter();
    KTEST_ASSERT(vm != nullptr);
    const char* source =
        "class Counter {\n"
        "  let value = 0\n"
        "  fn init(start) { this.value = start }\n"
        "  fn inc() { this.value = this.value + 1; return this.value }\n"
        "}\n"
        "let c = new Counter(4)\n"
        "c.inc()\n";
    KTEST_ASSERT(Run(*vm, source, host));
    KTEST_ASSERT_EQ(vm->LastResult().number, 5);
    delete vm;
}

REGISTER_TEST(language, heritage, kernel::test::Phase::Userland, 40) {
    FakeHost host;
    auto* vm = new Interpreter();
    KTEST_ASSERT(vm != nullptr);
    const char* source =
        "class Animal {\n"
        "  fn name() { return \"animal\" }\n"
        "}\n"
        "class Chat extends Animal {\n"
        "  fn init() { this.name = \"chat\" }\n"
        "}\n"
        "let c = new Chat()\n"
        "c.name()\n";
    KTEST_ASSERT(Run(*vm, source, host));
    KTEST_ASSERT(TextEquals(*vm, "animal"));
    delete vm;
}

REGISTER_TEST(language, listes_et_tubes, kernel::test::Phase::Userland, 50) {
    FakeHost host;
    auto* vm = new Interpreter();
    KTEST_ASSERT(vm != nullptr);
    KTEST_ASSERT(Run(*vm, "let items = [1,2,3]", host));
    KTEST_ASSERT(Run(*vm, "items | count()", host));
    KTEST_ASSERT_EQ(vm->LastResult().number, 3);
    KTEST_ASSERT(Run(*vm, "items.length()", host));
    KTEST_ASSERT_EQ(vm->LastResult().number, 3);
    delete vm;
}

REGISTER_TEST(language, const_immuable, kernel::test::Phase::Userland, 100) {
    FakeHost host;
    auto* vm = new Interpreter();
    KTEST_ASSERT(vm != nullptr);
    KTEST_ASSERT(Run(*vm, "const limite = 7; limite", host));
    KTEST_ASSERT_EQ(vm->LastResult().number, 7);
    KTEST_ASSERT_FALSE(Run(*vm, "limite = 8", host));
    delete vm;
}

REGISTER_TEST(language, boucle_for_et_controle, kernel::test::Phase::Userland, 110) {
    FakeHost host;
    auto* vm = new Interpreter();
    KTEST_ASSERT(vm != nullptr);
    const char* source =
        "var total = 0\n"
        "for n in [1,2,3,4,5] {\n"
        "  if n == 3 { continue }\n"
        "  if n == 5 { break }\n"
        "  total = total + n\n"
        "}\n"
        "total\n";
    KTEST_ASSERT(Run(*vm, source, host));
    KTEST_ASSERT_EQ(vm->LastResult().number, 7);
    delete vm;
}

REGISTER_TEST(language, boucle_do_while, kernel::test::Phase::Userland, 120) {
    FakeHost host;
    auto* vm = new Interpreter();
    KTEST_ASSERT(vm != nullptr);
    const char* source =
        "let i = 0\n"
        "do { i = i + 1 } while i < 3\n"
        "i\n";
    KTEST_ASSERT(Run(*vm, source, host));
    KTEST_ASSERT_EQ(vm->LastResult().number, 3);
    delete vm;
}

REGISTER_TEST(language, ou_exclusif, kernel::test::Phase::Userland, 130) {
    FakeHost host;
    auto* vm = new Interpreter();
    KTEST_ASSERT(vm != nullptr);
    KTEST_ASSERT(Run(*vm, "5 ^ 3", host));
    KTEST_ASSERT_EQ(vm->LastResult().number, 6);
    delete vm;
}

REGISTER_TEST(language, switch_case, kernel::test::Phase::Userland, 140) {
    FakeHost host;
    auto* vm = new Interpreter();
    KTEST_ASSERT(vm != nullptr);
    const char* source =
        "let valeur = 0\n"
        "switch 2 {\n"
        "  case 1 { valeur = 10 }\n"
        "  case 2 { valeur = 20 }\n"
        "}\n"
        "valeur\n";
    KTEST_ASSERT(Run(*vm, source, host));
    KTEST_ASSERT_EQ(vm->LastResult().number, 20);
    delete vm;
}

REGISTER_TEST(language, methodes_texte, kernel::test::Phase::Userland, 60) {
    FakeHost host;
    auto* vm = new Interpreter();
    KTEST_ASSERT(vm != nullptr);
    KTEST_ASSERT(Run(*vm, "\"bonjour\".upper()", host));
    KTEST_ASSERT(TextEquals(*vm, "BONJOUR"));
    KTEST_ASSERT(Run(*vm, "\"a,b,c\".split(\",\").length()", host));
    KTEST_ASSERT_EQ(vm->LastResult().number, 3);
    KTEST_ASSERT(Run(*vm, "[\"a\",\"b\"].join(\"-\")", host));
    KTEST_ASSERT(TextEquals(*vm, "a-b"));
    delete vm;
}

REGISTER_TEST(language, namespaces_natifs, kernel::test::Phase::Userland, 70) {
    FakeHost host;
    auto* vm = new Interpreter();
    KTEST_ASSERT(vm != nullptr);
    KTEST_ASSERT(Run(*vm, "system.name()", host));
    KTEST_ASSERT(TextEquals(*vm, "aura-test"));
    delete vm;
}

REGISTER_TEST(language, erreurs_deterministes, kernel::test::Phase::Userland, 80) {
    FakeHost host;
    auto* vm = new Interpreter();
    KTEST_ASSERT(vm != nullptr);

    core::Text output;
    core::Text error;
    KTEST_ASSERT_FALSE(vm->Execute(core::StringView{"let x ="}, output, error));
    KTEST_ASSERT_FALSE(error.Empty());

    KTEST_ASSERT_FALSE(vm->Execute(core::StringView{"inconnue(1)"}, output, error));
    KTEST_ASSERT_FALSE(error.Empty());

    KTEST_ASSERT_FALSE(vm->Execute(core::StringView{"while true { }"}, output, error));
    KTEST_ASSERT_FALSE(error.Empty());
    delete vm;
}

REGISTER_TEST(language, echo_powershell, kernel::test::Phase::Userland, 90) {
    FakeHost host;
    auto* vm = new Interpreter();
    KTEST_ASSERT(vm != nullptr);
    core::Text output;
    core::Text error;
    KTEST_ASSERT(vm->Execute(core::StringView{"echo bonjour"}, output, error));
    const core::StringView expected{"bonjour\n"};
    KTEST_ASSERT(output.View() == expected);
    delete vm;
}
