/**
 * @file test_pointers.cpp
 * @brief Pointeurs RAII d'Aura Shell : own, share, weak, ref, move, drop.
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
        [[nodiscard]] bool ErrorHas(const char* needle) const {
            return Contains(error.View(), needle);
        }
        [[nodiscard]] bool OutputHas(const char* needle) const {
            return Contains(output.View(), needle);
        }
    };

    constexpr const char* RESOURCE =
        "let freed = 0\n"
        "class R {\n"
        "  let id = 0\n"
        "  fn init(i) { this.id = i }\n"
        "  fn drop() { freed = freed + 1 }\n"
        "}\n";

} /* namespace */

REGISTER_TEST(pointers, own_libere_en_fin_de_portee, aura::kernel::test::Phase::Userland, 10) {
    Session s;
    KTEST_ASSERT(s.vm != nullptr);
    KTEST_ASSERT(s.Run(RESOURCE));
    KTEST_ASSERT_EQ(s.Int("fn f() { let p = own new R(4); return p.id }\nf()"), 4);
    KTEST_ASSERT_EQ(s.Int("freed"), 1);
    KTEST_ASSERT_EQ(s.vm->LivePointers(), std::size_t{0});
}

REGISTER_TEST(pointers, ordre_inverse_des_destructeurs, aura::kernel::test::Phase::Userland, 20) {
    Session s;
    KTEST_ASSERT(s.vm != nullptr);
    const char* source =
        "let trace = \"\"\n"
        "class L { let name = \"\"; fn init(n) { this.name = n }; fn drop() { trace = trace + this.name } }\n"
        "fn f() { let a = own new L(\"a\"); let b = own new L(\"b\"); let c = own new L(\"c\") }\n"
        "f()\n"
        "trace\n";
    KTEST_ASSERT(s.Run(source));
    KTEST_ASSERT(s.vm->Arena().Text(s.vm->LastResult()) == aura::kernel::lib::StringView{"cba"});
}

REGISTER_TEST(pointers, move_et_utilisation_apres_deplacement, aura::kernel::test::Phase::Userland, 30) {
    Session s;
    KTEST_ASSERT(s.vm != nullptr);
    KTEST_ASSERT(s.Run(RESOURCE));
    KTEST_ASSERT(s.Run("let a = own new R(1)\nlet b = move a"));
    KTEST_ASSERT_FALSE(s.Run("a.id"));
    KTEST_ASSERT(s.ErrorHas("deplacement"));
    KTEST_ASSERT_EQ(s.Int("b.id"), 1);
    KTEST_ASSERT_EQ(s.Int("freed"), 0);
    KTEST_ASSERT_EQ(s.Int("drop b\nfreed"), 1);
    KTEST_ASSERT_FALSE(s.Run("drop b"));
    KTEST_ASSERT(s.ErrorHas("double liberation"));
}

REGISTER_TEST(pointers, return_transfere_la_propriete, aura::kernel::test::Phase::Userland, 40) {
    Session s;
    KTEST_ASSERT(s.vm != nullptr);
    KTEST_ASSERT(s.Run(RESOURCE));
    KTEST_ASSERT(s.Run("fn make(n) { let p = own new R(n); return p }\nlet q = make(7)"));
    KTEST_ASSERT_EQ(s.Int("freed"), 0);
    KTEST_ASSERT_EQ(s.Int("q.id"), 7);
    KTEST_ASSERT_EQ(s.vm->LivePointers(), std::size_t{1});
    KTEST_ASSERT(s.Run("q = nil"));
    KTEST_ASSERT_EQ(s.Int("freed"), 1);
}

REGISTER_TEST(pointers, ref_pendant_detecte, aura::kernel::test::Phase::Userland, 50) {
    Session s;
    KTEST_ASSERT(s.vm != nullptr);
    KTEST_ASSERT(s.Run(RESOURCE));
    KTEST_ASSERT(s.Run("let r = nil\nfn g() { let p = own new R(2); r = ref p; return r.id }\ng()"));
    KTEST_ASSERT_EQ(s.vm->LastResult().number, 2);
    KTEST_ASSERT_FALSE(s.Run("r.id"));
    KTEST_ASSERT(s.ErrorHas("pointeur pendant"));
    KTEST_ASSERT(s.Run("alive(r)"));
    KTEST_ASSERT_EQ(s.vm->LastResult().kind, ValueKind::Bool);
    KTEST_ASSERT_EQ(s.vm->LastResult().number, 0);
}

REGISTER_TEST(pointers, copie_de_own_est_un_emprunt, aura::kernel::test::Phase::Userland, 60) {
    Session s;
    KTEST_ASSERT(s.vm != nullptr);
    KTEST_ASSERT(s.Run(RESOURCE));
    KTEST_ASSERT(s.Run("let p = own new R(5)\nlet q = p\ntype(q)"));
    KTEST_ASSERT(s.vm->Arena().Text(s.vm->LastResult()) == aura::kernel::lib::StringView{"ref"});
    KTEST_ASSERT(s.Run("p = nil"));
    KTEST_ASSERT_FALSE(s.Run("q.id"));
    KTEST_ASSERT_EQ(s.Int("freed"), 1);
}

REGISTER_TEST(pointers, share_compte_les_proprietaires, aura::kernel::test::Phase::Userland, 70) {
    Session s;
    KTEST_ASSERT(s.vm != nullptr);
    KTEST_ASSERT(s.Run(RESOURCE));
    KTEST_ASSERT_EQ(s.Int("let a = share new R(3)\nlet b = a\nrefs(a)"), 2);
    KTEST_ASSERT_EQ(s.Int("drop a\nfreed"), 0);
    KTEST_ASSERT_EQ(s.Int("refs(b)"), 1);
    KTEST_ASSERT_EQ(s.Int("b.id"), 3);
    KTEST_ASSERT_EQ(s.Int("drop b\nfreed"), 1);
}

REGISTER_TEST(pointers, weak_et_lock, aura::kernel::test::Phase::Userland, 80) {
    Session s;
    KTEST_ASSERT(s.vm != nullptr);
    KTEST_ASSERT(s.Run(RESOURCE));
    KTEST_ASSERT_EQ(s.Int("let a = share new R(4)\nlet w = weak a\nlet l = lock(w)\nrefs(a)"), 2);
    KTEST_ASSERT_EQ(s.Int("w.id"), 4);
    KTEST_ASSERT(s.Run("drop l\ndrop a"));
    KTEST_ASSERT_EQ(s.Int("freed"), 1);
    KTEST_ASSERT(s.Run("lock(w)"));
    KTEST_ASSERT_EQ(s.vm->LastResult().kind, ValueKind::Nil);
    KTEST_ASSERT_FALSE(s.Run("w.id"));
    KTEST_ASSERT(s.ErrorHas("expire"));
}

REGISTER_TEST(pointers, conteneurs_refusent_les_proprietaires, aura::kernel::test::Phase::Userland, 90) {
    Session s;
    KTEST_ASSERT(s.vm != nullptr);
    KTEST_ASSERT(s.Run(RESOURCE));
    KTEST_ASSERT(s.Run("let p = own new R(1)"));
    KTEST_ASSERT_FALSE(s.Run("let l = [p]"));
    KTEST_ASSERT(s.ErrorHas("liste ou une table"));
    KTEST_ASSERT_FALSE(s.Run("let t = {a: share new R(2)}"));
    KTEST_ASSERT_EQ(s.Int("let l = [ref p]\nl[0].id"), 1);
}

REGISTER_TEST(pointers, liberation_pendant_une_erreur, aura::kernel::test::Phase::Userland, 100) {
    Session s;
    KTEST_ASSERT(s.vm != nullptr);
    KTEST_ASSERT(s.Run(RESOURCE));
    KTEST_ASSERT_FALSE(s.Run("fn bad() { let p = own new R(1); inconnue() }\nbad()"));
    KTEST_ASSERT(s.ErrorHas("inconnue"));
    KTEST_ASSERT_EQ(s.Int("freed"), 1);
}

REGISTER_TEST(pointers, chaine_liberee_sans_recursion, aura::kernel::test::Phase::Userland, 110) {
    Session s;
    KTEST_ASSERT(s.vm != nullptr);
    const char* source =
        "let freed = 0\n"
        "class Node { let next = nil; fn drop() { freed = freed + 1 } }\n"
        "fn chain(n) {\n"
        "  let head = own new Node()\n"
        "  let i = 1\n"
        "  while i < n { let k = own new Node(); k.next = move head; head = move k; i = i + 1 }\n"
        "  return 0\n"
        "}\n"
        "chain(40)\n"
        "freed\n";
    KTEST_ASSERT_EQ(s.Int(source), 40);
    KTEST_ASSERT_EQ(s.vm->LivePointers(), std::size_t{0});
}

REGISTER_TEST(pointers, cycle_de_share_signale, aura::kernel::test::Phase::Userland, 120) {
    Session s;
    KTEST_ASSERT(s.vm != nullptr);
    const char* source =
        "let freed = 0\n"
        "class N { let other = nil; fn drop() { freed = freed + 1 } }\n"
        "fn cycle() { let a = share new N(); let b = share new N(); a.other = b; b.other = a }\n"
        "cycle()\n"
        "freed\n";
    KTEST_ASSERT_EQ(s.Int(source), 0);
    KTEST_ASSERT_EQ(s.vm->LivePointers(), std::size_t{2});
    // Le ramasse-miettes de la commande suivante trouve le cycle.
    KTEST_ASSERT_EQ(s.Int("freed"), 2);
    KTEST_ASSERT(s.OutputHas("fuite"));
    KTEST_ASSERT_EQ(s.vm->LivePointers(), std::size_t{0});
}

REGISTER_TEST(pointers, deref_explicite_et_valeurs, aura::kernel::test::Phase::Userland, 130) {
    Session s;
    KTEST_ASSERT(s.vm != nullptr);
    KTEST_ASSERT_EQ(s.Int("let p = own 10\n*p = *p + 5\n*p"), 15);
    KTEST_ASSERT_EQ(s.Int("let q = ref p\n*q = 1\n*p"), 1);
    KTEST_ASSERT(s.Run("type(p)"));
    KTEST_ASSERT(s.vm->Arena().Text(s.vm->LastResult()) == aura::kernel::lib::StringView{"own"});
    KTEST_ASSERT_FALSE(s.Run("own p"));
}
