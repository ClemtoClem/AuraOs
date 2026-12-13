/**
 * @file test_types.cpp
 * @brief Typage graduel, templates et diagnostics d'Aura Shell.
 */

#include "shell/lang/interpreter.hpp"

#include "test/framework.hpp"

namespace {

    using namespace aura::shell::lang;

    class NullHost final : public ShellHost {
    public:
        bool Call(NativeNamespace, aura::kernel::lib::StringView, const Value*, std::size_t, ValueArena&,
                  Value&, aura::kernel::lib::Text& error) override {
            error.Assign("pas d'hote");
            return false;
        }
    };

    [[nodiscard]] bool Contains(aura::kernel::lib::StringView text, const char* needle) {
        const aura::kernel::lib::StringView part{needle};
        if (part.Size() > text.Size()) return false;
        for (std::size_t start = 0; start + part.Size() <= text.Size(); ++start) {
            if (text.Sub(start, part.Size()) == part) return true;
        }
        return false;
    }

    struct Session {
        NullHost host;
        Interpreter* vm = new Interpreter();
        aura::kernel::lib::String output;
        aura::kernel::lib::Text error;

        Session() {
            if (vm != nullptr) vm->SetHost(&host);
        }
        ~Session() { delete vm; }
        Session(const Session&) = delete;
        Session& operator=(const Session&) = delete;

        [[nodiscard]] bool Run(const char* source) {
            return vm->Execute(aura::kernel::lib::StringView{source}, output, error);
        }
        [[nodiscard]] std::int64_t Int(const char* source) {
            if (!Run(source)) return -999;
            return vm->LastResult().number;
        }
        [[nodiscard]] bool TextIs(const char* expected) const {
            return vm->Arena().Text(vm->LastResult()) == aura::kernel::lib::StringView{expected};
        }
        [[nodiscard]] bool ErrorHas(const char* needle) const { return Contains(error.View(), needle); }
        [[nodiscard]] bool OutputHas(const char* needle) const { return Contains(output.View(), needle); }
    };

} /* namespace */

REGISTER_TEST(types, annotations_verifiees, aura::kernel::test::Phase::Userland, 10) {
    Session s;
    KTEST_ASSERT(s.vm != nullptr);
    KTEST_ASSERT_EQ(s.Int("let n: int = 3\nn = n + 1\nn"), 4);
    KTEST_ASSERT_FALSE(s.Run("n = \"quatre\""));
    KTEST_ASSERT(s.ErrorHas("n : int attendu, text obtenu"));
    // Une nouvelle declaration change le type.
    KTEST_ASSERT(s.Run("let n: text = \"x\"\nn"));
    KTEST_ASSERT(s.TextIs("x"));
    KTEST_ASSERT_FALSE(s.Run("let b: bool = 1"));
    KTEST_ASSERT_FALSE(s.Run("let t: inconnu = 1"));
    KTEST_ASSERT(s.ErrorHas("type inconnu"));
}

REGISTER_TEST(types, parametres_et_retour, aura::kernel::test::Phase::Userland, 20) {
    Session s;
    KTEST_ASSERT(s.vm != nullptr);
    KTEST_ASSERT_EQ(s.Int("fn carre(x: int) -> int { return x * x }\ncarre(7)"), 49);
    KTEST_ASSERT_FALSE(s.Run("carre(\"7\")"));
    KTEST_ASSERT(s.ErrorHas("x : int attendu"));
    KTEST_ASSERT_FALSE(s.Run("fn mauvais() -> text { return 1 }\nmauvais()"));
    KTEST_ASSERT(s.ErrorHas("valeur de retour : text attendu, int obtenu"));
}

REGISTER_TEST(types, templates_et_concepts, aura::kernel::test::Phase::Userland, 30) {
    Session s;
    KTEST_ASSERT(s.vm != nullptr);
    KTEST_ASSERT(s.Run("fn max<T: comparable>(a: T, b: T) -> T { if (a > b) { return a }\nreturn b }"));
    KTEST_ASSERT_EQ(s.Int("max(3, 7)"), 7);
    KTEST_ASSERT(s.Run("max(\"aura\", \"os\")"));
    KTEST_ASSERT(s.TextIs("os"));
    KTEST_ASSERT_FALSE(s.Run("max([1], [2])"));
    KTEST_ASSERT(s.ErrorHas("comparable attendu"));
    const char* boite =
        "class Box<T> {\n"
        "  let value: T\n"
        "  fn init(v: T) { this.value = v }\n"
        "  fn get() -> T { return this.value }\n"
        "}\n"
        "let b = new Box<int>(4)\n"
        "b.get()\n";
    KTEST_ASSERT_EQ(s.Int(boite), 4);
}

REGISTER_TEST(types, pointeurs_types, aura::kernel::test::Phase::Userland, 40) {
    Session s;
    KTEST_ASSERT(s.vm != nullptr);
    KTEST_ASSERT(s.Run("class R { let id: int = 0 }\nlet p: own R = own new R()"));
    KTEST_ASSERT_FALSE(s.Run("let q: own R = p"));
    KTEST_ASSERT(s.ErrorHas("utilisez move"));
    KTEST_ASSERT(s.Run("let q: own R = move p"));
    KTEST_ASSERT(s.Run("let r: ref R = q"));
    KTEST_ASSERT_FALSE(s.Run("q.id = \"un\""));
    KTEST_ASSERT(s.ErrorHas("id : int attendu"));
    KTEST_ASSERT_EQ(s.vm->LivePointers(), std::size_t{1});
}

REGISTER_TEST(types, declaration_sans_valeur, aura::kernel::test::Phase::Userland, 50) {
    Session s;
    KTEST_ASSERT(s.vm != nullptr);
    KTEST_ASSERT_EQ(s.Int("let x: int\nx = 5\nx"), 5);
    KTEST_ASSERT_FALSE(s.Run("const c: int"));
}
