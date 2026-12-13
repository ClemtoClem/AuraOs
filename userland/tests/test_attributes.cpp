/**
 * @file test_attributes.cpp
 * @brief Attributs de declaration d'Aura Shell (`@text enum`).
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
        /// Execute et compare le texte du resultat (`str(...)`, `type(...)`).
        [[nodiscard]] bool Gives(const char* source, const char* expected) {
            if (!Run(source)) return false;
            const Value result = vm->LastResult();
            return result.kind == ValueKind::Text &&
                   vm->Arena().Text(result) == aura::kernel::lib::StringView{expected};
        }
        [[nodiscard]] bool True(const char* source) {
            return Run(source) && vm->LastResult().kind == ValueKind::Bool && vm->LastResult().number != 0;
        }
        [[nodiscard]] bool False(const char* source) {
            return Run(source) && vm->LastResult().kind == ValueKind::Bool && vm->LastResult().number == 0;
        }
        [[nodiscard]] bool ErrorHas(const char* needle) const { return Contains(error.View(), needle); }
    };

} /* namespace */

REGISTER_TEST(attributes, enum_text_nom_et_comparaison, aura::kernel::test::Phase::Userland, 10) {
    Session s;
    KTEST_ASSERT(s.vm != nullptr);
    KTEST_ASSERT(s.Run("@text enum Couleur { Rouge, Vert, Bleu = 7 }"));
    KTEST_ASSERT(s.Gives("str(Couleur.Vert)", "Vert"));
    KTEST_ASSERT(s.Gives("\"couleur : \" + Couleur.Rouge", "couleur : Rouge"));
    KTEST_ASSERT(s.True("Couleur.Rouge == \"Rouge\""));
    KTEST_ASSERT(s.True("\"Bleu\" == Couleur.Bleu"));
    KTEST_ASSERT(s.False("Couleur.Rouge == \"Vert\""));
    KTEST_ASSERT(s.True("Couleur.Rouge != \"rouge\""));
    KTEST_ASSERT(s.True("Couleur.Bleu.value == 7"));
    KTEST_ASSERT(s.Gives("let c = Couleur.Bleu\nvar r = \"non\"\nswitch c {\ncase \"Bleu\" { r = \"ok\" }\n}\nr", "ok"));
}

REGISTER_TEST(attributes, enum_text_from, aura::kernel::test::Phase::Userland, 20) {
    Session s;
    KTEST_ASSERT(s.vm != nullptr);
    KTEST_ASSERT(s.Run("@text\nenum Etat { Pret, Occupe }"));
    KTEST_ASSERT(s.True("Etat.from(\"Occupe\") == Etat.Occupe"));
    KTEST_ASSERT(s.True("Etat.from(\"inconnu\") == nil"));
    KTEST_ASSERT(s.True("Etat.from(str(Etat.Pret)).ordinal == 0"));
    // Sans @text : la valeur reste une table, ni nom ni comparaison au texte.
    KTEST_ASSERT(s.Run("enum Brut { A, B }"));
    KTEST_ASSERT(s.False("Brut.A == \"A\""));
    KTEST_ASSERT_FALSE(s.Run("Brut.from(\"A\")"));
    KTEST_ASSERT(s.ErrorHas("exige un enum declare avec @text"));
}

REGISTER_TEST(attributes, attributs_verifies, aura::kernel::test::Phase::Userland, 30) {
    Session s;
    KTEST_ASSERT(s.vm != nullptr);
    KTEST_ASSERT_FALSE(s.Run("@inconnu enum E { A }"));
    KTEST_ASSERT(s.ErrorHas("attribut inconnu : @inconnu"));
    KTEST_ASSERT_FALSE(s.Run("@text fn f() { }"));
    KTEST_ASSERT(s.ErrorHas("s'applique a une declaration enum"));
    KTEST_ASSERT_FALSE(s.Run("@text @text enum E { A }"));
    KTEST_ASSERT_FALSE(s.Run("@text(snake) enum E { A }"));
    KTEST_ASSERT_FALSE(s.Run("@ enum E { A }"));
}
