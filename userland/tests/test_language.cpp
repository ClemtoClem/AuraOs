/**
 * @file test_language.cpp
 * @brief Tests du lexer, du parseur et de l'interpreteur Aura Shell.
 */

#include "shell/lang/interpreter.hpp"

#include "test/framework.hpp"

namespace {

    using namespace aura::shell::lang;

    class FakeHost final : public ShellHost {
    public:
        bool Call(NativeNamespace ns, aura::kernel::lib::StringView method, const Value*,
                  std::size_t, ValueArena& arena, Value& result,
                  aura::kernel::lib::Text& error) override {
            if (ns == NativeNamespace::System && method == aura::kernel::lib::StringView{"name"}) {
                return arena.MakeText("aura-test", result);
            }
            error.Assign("methode factice inconnue");
            return false;
        }
    };

    [[nodiscard]] bool Run(Interpreter& vm, const char* source, FakeHost& host) {
        vm.SetHost(&host);
        aura::kernel::lib::String output;
        aura::kernel::lib::Text error;
        return vm.Execute(aura::kernel::lib::StringView{source}, output, error);
    }

    [[nodiscard]] bool TextEquals(const Interpreter& vm, aura::kernel::lib::StringView expected) {
        return vm.Arena().Text(vm.LastResult()) == expected;
    }

} /* namespace */

REGISTER_TEST(language, arithmetique, aura::kernel::test::Phase::Userland, 10) {
    FakeHost host;
    auto* vm = new Interpreter();
    KTEST_ASSERT(vm != nullptr);
    KTEST_ASSERT(Run(*vm, "let x = 2 + 3; x", host));
    KTEST_ASSERT_EQ(vm->LastResult().kind, ValueKind::Int);
    KTEST_ASSERT_EQ(vm->LastResult().number, 5);
    KTEST_ASSERT_EQ(vm->StepsUsed() > 0, true);
    delete vm;
}

REGISTER_TEST(language, fonctions_et_boucles, aura::kernel::test::Phase::Userland, 20) {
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

REGISTER_TEST(language, classes_et_methodes, aura::kernel::test::Phase::Userland, 30) {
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

REGISTER_TEST(language, heritage, aura::kernel::test::Phase::Userland, 40) {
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

REGISTER_TEST(language, listes_et_tubes, aura::kernel::test::Phase::Userland, 50) {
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

REGISTER_TEST(language, const_immuable, aura::kernel::test::Phase::Userland, 100) {
    FakeHost host;
    auto* vm = new Interpreter();
    KTEST_ASSERT(vm != nullptr);
    KTEST_ASSERT(Run(*vm, "const limite = 7; limite", host));
    KTEST_ASSERT_EQ(vm->LastResult().number, 7);
    KTEST_ASSERT_FALSE(Run(*vm, "limite = 8", host));
    delete vm;
}

REGISTER_TEST(language, boucle_for_et_controle, aura::kernel::test::Phase::Userland, 110) {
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

REGISTER_TEST(language, boucle_do_while, aura::kernel::test::Phase::Userland, 120) {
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

REGISTER_TEST(language, puissance_et_xor, aura::kernel::test::Phase::Userland, 130) {
    FakeHost host;
    auto* vm = new Interpreter();
    KTEST_ASSERT(vm != nullptr);
    KTEST_ASSERT(Run(*vm, "2 ^ 10", host));
    KTEST_ASSERT_EQ(vm->LastResult().number, 1024);
    KTEST_ASSERT(Run(*vm, "5 xor 3", host));
    KTEST_ASSERT_EQ(vm->LastResult().number, 6);
    delete vm;
}

REGISTER_TEST(language, switch_case, aura::kernel::test::Phase::Userland, 140) {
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

REGISTER_TEST(language, tables_et_format, aura::kernel::test::Phase::Userland, 150) {
    FakeHost host;
    auto* vm = new Interpreter();
    KTEST_ASSERT(vm != nullptr);
    const char* source =
        "let m = {a: 1, \"b c\": 2}\n"
        "m.z = 26\n"
        "let joined = join(keys(m), \",\")\n"
        "joined\n";
    KTEST_ASSERT(Run(*vm, source, host));
    KTEST_ASSERT(TextEquals(*vm, "a,b c,z"));
    KTEST_ASSERT(Run(*vm, "m[\"b c\"] + m.z", host));
    KTEST_ASSERT_EQ(vm->LastResult().number, 28);
    KTEST_ASSERT(Run(*vm, "format(\"{} + {}\", 1, \"x\")", host));
    KTEST_ASSERT(TextEquals(*vm, "1 + x"));
    KTEST_ASSERT(Run(*vm, "\"Hello\".sub(1, 3).upper()", host));
    KTEST_ASSERT(TextEquals(*vm, "EL"));
    delete vm;
}

REGISTER_TEST(language, operateurs_du_langage, aura::kernel::test::Phase::Userland, 160) {
    FakeHost host;
    auto* vm = new Interpreter();
    KTEST_ASSERT(vm != nullptr);
    KTEST_ASSERT(Run(*vm, "\"a\" .. 1 .. true", host));
    KTEST_ASSERT(TextEquals(*vm, "a1true"));
    KTEST_ASSERT(Run(*vm, "let w = 0; w += 5; w *= 2; w", host));
    KTEST_ASSERT_EQ(vm->LastResult().number, 10);
    KTEST_ASSERT(Run(*vm, "nil == nil and not false", host));
    KTEST_ASSERT_EQ(vm->LastResult().number, 1);
    KTEST_ASSERT(Run(*vm, "// commentaire\n/* bloc */ 2 ^ 8", host));
    KTEST_ASSERT_EQ(vm->LastResult().number, 256);
    KTEST_ASSERT(Run(*vm, "let sum = 0; for (i in range(3)) { sum += i }; sum", host));
    KTEST_ASSERT_EQ(vm->LastResult().number, 3);
    KTEST_ASSERT(Run(*vm, "let absent; absent == nil", host));
    KTEST_ASSERT_EQ(vm->LastResult().number, 1);
    delete vm;
}

REGISTER_TEST(language, classes_super_et_static, aura::kernel::test::Phase::Userland, 170) {
    FakeHost host;
    auto* vm = new Interpreter();
    KTEST_ASSERT(vm != nullptr);
    const char* source =
        "class Animal {\n"
        "  let nom = \"?\"\n"
        "  let pattes = 4\n"
        "  fn init(nom) { this.nom = nom }\n"
        "  fn cri() { return \"...\" }\n"
        "  fn presenter() { return this.nom .. \" : \" .. this.cri() }\n"
        "}\n"
        "class Oiseau extends Animal {\n"
        "  let pattes = 2\n"
        "  fn init(nom, chant) { super.init(nom); this.chant = chant }\n"
        "  fn cri() { return this.chant }\n"
        "  fn presenter() { return \"oiseau \" .. super.presenter() }\n"
        "}\n"
        "class Point {\n"
        "  static let origin = [0, 0]\n"
        "  let x = 0\n"
        "  let y = 0\n"
        "  static fn unit() { return Point(1, 1) }\n"
        "  fn init(x, y) { this.x = x; this.y = y }\n"
        "}\n"
        "let o = Oiseau(\"Merle\", \"tuit\")\n";
    KTEST_ASSERT(Run(*vm, source, host));
    KTEST_ASSERT(Run(*vm, "o.presenter()", host));
    KTEST_ASSERT(TextEquals(*vm, "oiseau Merle : tuit"));
    KTEST_ASSERT(Run(*vm, "o.pattes", host));
    KTEST_ASSERT_EQ(vm->LastResult().number, 2);
    KTEST_ASSERT(Run(*vm, "Point.origin[0]", host));
    KTEST_ASSERT_EQ(vm->LastResult().number, 0);
    KTEST_ASSERT(Run(*vm, "Point.unit().x", host));
    KTEST_ASSERT_EQ(vm->LastResult().number, 1);
    KTEST_ASSERT(Run(*vm, "o.inconnu", host));
    KTEST_ASSERT(vm->LastResult().IsNil());
    delete vm;
}

REGISTER_TEST(language, heritage_et_is_as, aura::kernel::test::Phase::Userland, 180) {
    FakeHost host;
    auto* vm = new Interpreter();
    KTEST_ASSERT(vm != nullptr);
    KTEST_ASSERT(Run(*vm,
                     "class A {}\n"
                     "class B extends A {}\n"
                     "let b = B()\n"
                     "b is A\n",
                     host));
    KTEST_ASSERT_EQ(vm->LastResult().number, 1);
    KTEST_ASSERT(Run(*vm, "b is B", host));
    KTEST_ASSERT_EQ(vm->LastResult().number, 1);
    KTEST_ASSERT(Run(*vm, "A() is B", host));
    KTEST_ASSERT_EQ(vm->LastResult().number, 0);
    KTEST_ASSERT(Run(*vm, "b as A", host));
    delete vm;
}

REGISTER_TEST(language, classe_abstraite, aura::kernel::test::Phase::Userland, 190) {
    FakeHost host;
    auto* vm = new Interpreter();
    KTEST_ASSERT(vm != nullptr);
    KTEST_ASSERT(Run(*vm,
                     "abstract class Forme { fn aire() { return 0 } }\n"
                     "class Carre extends Forme { let c = 2; fn aire() { return this.c * this.c } }\n",
                     host));
    KTEST_ASSERT_FALSE(Run(*vm, "Forme()", host));
    KTEST_ASSERT(Run(*vm, "Carre().aire()", host));
    KTEST_ASSERT_EQ(vm->LastResult().number, 4);
    delete vm;
}

REGISTER_TEST(language, namespaces_enums_lambdas, aura::kernel::test::Phase::Userland, 200) {
    FakeHost host;
    auto* vm = new Interpreter();
    KTEST_ASSERT(vm != nullptr);
    const char* source =
        "namespace M { let a = 1; fn f() { return 2 } }\n"
        "namespace M { let b = 3 }\n"
        "enum Color { Red, Green = 5, Blue }\n"
        "let fib = fn(n) { if n < 2 { return n } else { return fib(n - 1) + fib(n - 2) } }\n"
        "M.a + M.b + M.f()\n";
    KTEST_ASSERT(Run(*vm, source, host));
    KTEST_ASSERT_EQ(vm->LastResult().number, 6);
    KTEST_ASSERT(Run(*vm, "Color.Red.ordinal", host));
    KTEST_ASSERT_EQ(vm->LastResult().number, 0);
    KTEST_ASSERT(Run(*vm, "Color.Green.value", host));
    KTEST_ASSERT_EQ(vm->LastResult().number, 5);
    KTEST_ASSERT(Run(*vm, "Color.Blue.value", host));
    KTEST_ASSERT_EQ(vm->LastResult().number, 6);
    KTEST_ASSERT(Run(*vm, "len(Color.values)", host));
    KTEST_ASSERT_EQ(vm->LastResult().number, 3);
    KTEST_ASSERT(Run(*vm, "fib(10)", host));
    KTEST_ASSERT_EQ(vm->LastResult().number, 55);
    delete vm;
}

REGISTER_TEST(language, methodes_texte, aura::kernel::test::Phase::Userland, 60) {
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

REGISTER_TEST(language, namespaces_natifs, aura::kernel::test::Phase::Userland, 70) {
    FakeHost host;
    auto* vm = new Interpreter();
    KTEST_ASSERT(vm != nullptr);
    KTEST_ASSERT(Run(*vm, "system.name()", host));
    KTEST_ASSERT(TextEquals(*vm, "aura-test"));
    delete vm;
}

REGISTER_TEST(language, erreurs_deterministes, aura::kernel::test::Phase::Userland, 80) {
    FakeHost host;
    auto* vm = new Interpreter();
    KTEST_ASSERT(vm != nullptr);

    aura::kernel::lib::String output;
    aura::kernel::lib::Text error;
    KTEST_ASSERT_FALSE(vm->Execute(aura::kernel::lib::StringView{"let x ="}, output, error));
    KTEST_ASSERT_FALSE(error.Empty());

    KTEST_ASSERT_FALSE(vm->Execute(aura::kernel::lib::StringView{"inconnue(1)"}, output, error));
    KTEST_ASSERT_FALSE(error.Empty());

    KTEST_ASSERT_FALSE(vm->Execute(aura::kernel::lib::StringView{"while true { }"}, output, error));
    KTEST_ASSERT_FALSE(error.Empty());
    delete vm;
}

REGISTER_TEST(language, echo_powershell, aura::kernel::test::Phase::Userland, 90) {
    FakeHost host;
    auto* vm = new Interpreter();
    KTEST_ASSERT(vm != nullptr);
    aura::kernel::lib::String output;
    aura::kernel::lib::Text error;
    KTEST_ASSERT(vm->Execute(aura::kernel::lib::StringView{"echo bonjour"}, output, error));
    const aura::kernel::lib::StringView expected{"bonjour\n"};
    KTEST_ASSERT(output.View() == expected);
    delete vm;
}

REGISTER_TEST(language, answer_dernier_resultat, aura::kernel::test::Phase::Userland, 95) {
    FakeHost host;
    auto* vm = new Interpreter();
    KTEST_ASSERT(vm != nullptr);
    // Aucun resultat encore : answer vaut nil.
    KTEST_ASSERT(Run(*vm, "answer", host));
    KTEST_ASSERT(vm->LastResult().IsNil());
    KTEST_ASSERT(Run(*vm, "6 * 7", host));
    KTEST_ASSERT(Run(*vm, "answer + 1", host));
    KTEST_ASSERT_EQ(vm->LastResult().number, 43);
    // Une affectation ne produit rien : answer est conserve.
    KTEST_ASSERT(Run(*vm, "let x = 1", host));
    KTEST_ASSERT(Run(*vm, "answer * 2", host));
    KTEST_ASSERT_EQ(vm->LastResult().number, 86);
    // Une erreur non plus.
    KTEST_ASSERT_FALSE(Run(*vm, "inconnue(1)", host));
    KTEST_ASSERT(Run(*vm, "answer", host));
    KTEST_ASSERT_EQ(vm->LastResult().number, 86);
    // Un texte survit a la recuperation memoire entre deux commandes.
    KTEST_ASSERT(Run(*vm, "\"aura\" .. \"os\"", host));
    KTEST_ASSERT(Run(*vm, "1", host));
    KTEST_ASSERT(Run(*vm, "answer", host));
    KTEST_ASSERT_EQ(vm->LastResult().number, 1);
    KTEST_ASSERT(Run(*vm, "\"aura\" .. \"os\"", host));
    KTEST_ASSERT(Run(*vm, "let y = 0", host));
    KTEST_ASSERT(Run(*vm, "answer .. \"!\"", host));
    KTEST_ASSERT(TextEquals(*vm, "auraos!"));
    delete vm;
}
