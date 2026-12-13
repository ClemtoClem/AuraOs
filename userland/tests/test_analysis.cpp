/**
 * @file test_analysis.cpp
 * @brief Analyse statique d'Aura Shell : erreurs bloquantes et avertissements.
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
        [[nodiscard]] bool OutputHas(const char* needle) const { return Contains(output.View(), needle); }
        [[nodiscard]] bool WarningHas(const char* needle) const { return Contains(vm->Warnings().View(), needle); }
    };

} /* namespace */

REGISTER_TEST(analysis, erreur_avant_execution, aura::kernel::test::Phase::Userland, 10) {
    Session s;
    KTEST_ASSERT(s.vm != nullptr);
    // Rien ne s'execute : l'echo de la premiere ligne n'a pas lieu.
    KTEST_ASSERT_FALSE(s.Run("echo \"avant\"\nlet a = 1 / 0"));
    KTEST_ASSERT(s.ErrorHas("ligne 2: division par zero"));
    KTEST_ASSERT_FALSE(s.OutputHas("avant"));
    KTEST_ASSERT_FALSE(s.Run("let n = 9223372036854775807 * 2"));
    KTEST_ASSERT(s.ErrorHas("depassement d'entier (int64)"));
    KTEST_ASSERT_FALSE(s.Run("1 < \"a\""));
    KTEST_ASSERT(s.ErrorHas("comparaison entre types incompatibles : int et text"));
    KTEST_ASSERT_FALSE(s.Run("fn g(a) { return a }\ng(1, 2)"));
    KTEST_ASSERT(s.ErrorHas("trop d'arguments pour g"));
}

REGISTER_TEST(analysis, lecture_avant_initialisation, aura::kernel::test::Phase::Userland, 20) {
    Session s;
    KTEST_ASSERT(s.vm != nullptr);
    KTEST_ASSERT_FALSE(s.Run("let x: int\nlet y = x + 1"));
    KTEST_ASSERT(s.ErrorHas("x est lue avant d'etre initialisee"));
    // Tester l'absence n'est pas lire.
    KTEST_ASSERT(s.Run("let z\nz == nil"));
    // Initialisee dans une seule branche : seulement possible.
    KTEST_ASSERT(s.Run("let w\nif answer { w = 1 }\nlet v = w"));
    KTEST_ASSERT(s.WarningHas("w peut etre lue avant d'etre initialisee"));
    KTEST_ASSERT(s.Run("let u\nif true { u = 1 } else { u = 2 }\nu"));
}

REGISTER_TEST(analysis, memoire, aura::kernel::test::Phase::Userland, 30) {
    Session s;
    KTEST_ASSERT(s.vm != nullptr);
    KTEST_ASSERT(s.Run("class Noeud { let v = 1 }"));
    KTEST_ASSERT_FALSE(s.Run("fn f() {\nlet p = own new Noeud()\nlet q = move p\nreturn p.v\n}"));
    KTEST_ASSERT(s.ErrorHas("p est utilisee apres son deplacement (ligne 3)"));
    KTEST_ASSERT_FALSE(s.Run("fn f() {\nlet p = own new Noeud()\ndrop p\ndrop p\n}"));
    KTEST_ASSERT(s.ErrorHas("double liberation de p (ligne 3)"));
    KTEST_ASSERT_FALSE(s.Run("fn f() {\nlet p = own new Noeud()\nreturn ref p\n}"));
    KTEST_ASSERT(s.ErrorHas("return d'un emprunt de p"));
    KTEST_ASSERT_FALSE(s.Run("let l = [own new Noeud()]"));
    KTEST_ASSERT(s.ErrorHas("ne peut pas etre range dans une liste"));
    KTEST_ASSERT_FALSE(s.Run("let r = ref (own new Noeud())"));
    KTEST_ASSERT(s.ErrorHas("ref d'une valeur temporaire"));
    // Deplacement dans une boucle : l'iteration suivante lit une valeur partie.
    KTEST_ASSERT_FALSE(s.Run("fn g(n) {\nlet p = own new Noeud()\nwhile n > 0 {\nlet q = move p\nn = n - 1\n}\n}"));
    KTEST_ASSERT(s.ErrorHas("p est utilisee apres son deplacement"));
    // Le transfert par return reste permis.
    KTEST_ASSERT(s.Run("fn fabrique() {\nlet p = own new Noeud()\nreturn p\n}\nlet garde = fabrique()\ngarde.v"));
    KTEST_ASSERT_EQ(s.vm->LastResult().number, 1);
}

REGISTER_TEST(analysis, boucles_infinies, aura::kernel::test::Phase::Userland, 40) {
    Session s;
    KTEST_ASSERT(s.vm != nullptr);
    KTEST_ASSERT_FALSE(s.Run("while true { echo 1 }"));
    KTEST_ASSERT(s.ErrorHas("boucle infinie"));
    KTEST_ASSERT_FALSE(s.Run("var i = 0\nwhile i < 3 { echo i }"));
    KTEST_ASSERT(s.ErrorHas("boucle infinie : i (condition) ne change jamais"));
    KTEST_ASSERT(s.Run("var j = 0\nwhile j < 3 { j += 1 }\nj"));
    KTEST_ASSERT_EQ(s.vm->LastResult().number, 3);
    KTEST_ASSERT(s.Run("var k = 0\nwhile true {\nk += 1\nif k > 4 { break }\n}\nk"));
    KTEST_ASSERT_EQ(s.vm->LastResult().number, 5);
}

REGISTER_TEST(analysis, avertissements, aura::kernel::test::Phase::Userland, 50) {
    Session s;
    KTEST_ASSERT(s.vm != nullptr);
    KTEST_ASSERT(s.Run("fn h(a) {\nlet inutile = 3\nvar fixe = 1\nreturn fixe\n}\nh(1)"));
    KTEST_ASSERT(s.WarningHas("ligne 1: avertissement: parametre a inutilise"));
    KTEST_ASSERT(s.WarningHas("ligne 2: avertissement: variable locale inutile inutilisee"));
    KTEST_ASSERT(s.WarningHas("fixe est declaree var mais n'est jamais modifiee"));
    // Le prefixe _ fait taire l'avertissement.
    KTEST_ASSERT(s.Run("fn h2(_a) {\nlet _b = 3\nreturn 1\n}\nh2(1)"));
    KTEST_ASSERT(s.vm->Warnings().View().Empty());
    KTEST_ASSERT(s.Run("fn k() {\nreturn 1\necho \"jamais\"\n}\nk()"));
    KTEST_ASSERT(s.WarningHas("ligne 3: avertissement: code inaccessible"));
    // Un avertissement n'empeche pas l'execution.
    KTEST_ASSERT_EQ(s.vm->LastResult().number, 1);
}

REGISTER_TEST(analysis, enum_et_templates, aura::kernel::test::Phase::Userland, 60) {
    Session s;
    KTEST_ASSERT(s.vm != nullptr);
    KTEST_ASSERT_FALSE(s.Run("enum Feu { Rouge, Vert }\nFeu.Rouge == \"Rouge\""));
    KTEST_ASSERT(s.ErrorHas("declarez @text enum Feu"));
    KTEST_ASSERT_FALSE(s.Run("enum Feu { Rouge }\nFeu.from(\"Rouge\")"));
    KTEST_ASSERT(s.ErrorHas("exige @text"));
    KTEST_ASSERT(s.Run("@text enum Feu2 { Rouge }\nFeu2.Rouge == \"Rouge\""));
    KTEST_ASSERT_FALSE(s.Run("fn petit<T: numeric>(a: T) -> T { return a }\npetit(\"x\")"));
    KTEST_ASSERT(s.ErrorHas("template : numeric attendu pour T, text obtenu"));
    KTEST_ASSERT_FALSE(s.Run("let o: uint8 = 300"));
    KTEST_ASSERT(s.ErrorHas("300 ne tient pas dans uint8"));
}
