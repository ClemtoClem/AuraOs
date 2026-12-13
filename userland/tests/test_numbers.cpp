/**
 * @file test_numbers.cpp
 * @brief Nombres types d'Aura Shell : entiers 8 a 128 bits, decimaux IEEE.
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

REGISTER_TEST(numbers, litteraux_et_types, aura::kernel::test::Phase::Userland, 10) {
    Session s;
    KTEST_ASSERT(s.vm != nullptr);
    KTEST_ASSERT(s.Gives("type(1)", "int"));
    KTEST_ASSERT(s.Gives("type(1.5)", "float64"));
    KTEST_ASSERT(s.Gives("type(18446744073709551615)", "uint64"));
    KTEST_ASSERT(s.Gives("type(170141183460469231731687303715884105727)", "int128"));
    KTEST_ASSERT(s.Gives("str(340282366920938463463374607431768211455)", "340282366920938463463374607431768211455"));
    KTEST_ASSERT(s.Gives("str(-9223372036854775808)", "-9223372036854775808"));
    KTEST_ASSERT(s.Gives("type(-9223372036854775808)", "int"));
    KTEST_ASSERT(s.Gives("str(0xFF + 0b1010 + 1_000)", "1265"));
    KTEST_ASSERT(s.Gives("str(6.02e23)", "6.02e+23"));
    KTEST_ASSERT_FALSE(s.Run("12abc"));
}

REGISTER_TEST(numbers, depassement_est_une_erreur, aura::kernel::test::Phase::Userland, 20) {
    Session s;
    KTEST_ASSERT(s.vm != nullptr);
    KTEST_ASSERT_FALSE(s.Run("9223372036854775807 + 1"));
    KTEST_ASSERT(s.ErrorHas("depassement d'entier (int64)"));
    KTEST_ASSERT_FALSE(s.Run("let a: uint8 = 255\na + 1"));
    KTEST_ASSERT(s.ErrorHas("depassement d'entier (uint8)"));
    KTEST_ASSERT_FALSE(s.Run("a = 256"));
    KTEST_ASSERT(s.ErrorHas("ne tient pas dans uint8"));
    KTEST_ASSERT_FALSE(s.Run("-int8(-128)"));
    KTEST_ASSERT_FALSE(s.Run("uint32(0) - 1"));
    KTEST_ASSERT_FALSE(s.Run("int128(2) ^ 127"));
    KTEST_ASSERT(s.Gives("str(int128(2) ^ 126)", "85070591730234615865843651857942052864"));
    KTEST_ASSERT_FALSE(s.Run("7 / 0"));
    KTEST_ASSERT(s.ErrorHas("division par zero"));
}

REGISTER_TEST(numbers, promotion_sans_perte, aura::kernel::test::Phase::Userland, 30) {
    Session s;
    KTEST_ASSERT(s.vm != nullptr);
    KTEST_ASSERT(s.Gives("let a: uint8 = 200\nlet b: int32 = 1000\ntype(a + b)", "int32"));
    KTEST_ASSERT(s.Gives("type(a + 1)", "uint8"));
    KTEST_ASSERT(s.Gives("type(a * 1.5)", "float64"));
    KTEST_ASSERT(s.Gives("let h: float16 = 1.5\nlet f: float32 = 2.0\ntype(h * f)", "float32"));
    KTEST_ASSERT(s.Run("let d: int32 = 1\nlet e: uint32 = 2"));
    KTEST_ASSERT_FALSE(s.Run("d + e"));
    KTEST_ASSERT(s.ErrorHas("convertissez"));
    KTEST_ASSERT(s.Gives("str(int64(d) + int64(e))", "3"));
}

REGISTER_TEST(numbers, decimaux_ieee, aura::kernel::test::Phase::Userland, 40) {
    Session s;
    KTEST_ASSERT(s.vm != nullptr);
    KTEST_ASSERT(s.Gives("str(0.1 + 0.2)", "0.30000000000000004"));
    KTEST_ASSERT(s.Gives("let f: float32 = 0.1\nstr(f)", "0.1"));
    KTEST_ASSERT(s.Gives("str(f + 0.2)", "0.3"));
    KTEST_ASSERT(s.Gives("let q: float128 = 0.1\nstr(q)", "0.1"));
    KTEST_ASSERT(s.Gives("str(q + q)", "0.2"));
    KTEST_ASSERT(s.Gives("str(1.0 / 0.0)", "inf"));
    KTEST_ASSERT(s.False("let n = 0.0 / 0.0\nn == n"));
    KTEST_ASSERT(s.False("n < 1.0"));
    KTEST_ASSERT(s.True("1 == 1.0"));
    KTEST_ASSERT(s.True("float64(q) == 0.1"));
    KTEST_ASSERT(s.Gives("str(-2.5)", "-2.5"));
    KTEST_ASSERT(s.Gives("str(float8(0.1))", "0.09"));
}

REGISTER_TEST(numbers, conversions_verifiees, aura::kernel::test::Phase::Userland, 50) {
    Session s;
    KTEST_ASSERT(s.vm != nullptr);
    KTEST_ASSERT_FALSE(s.Run("int8(300)"));
    KTEST_ASSERT(s.ErrorHas("ne tient pas dans int8"));
    KTEST_ASSERT(s.Gives("str(int32(3.9))", "3"));
    KTEST_ASSERT(s.Gives("str(int32(-3.9))", "-3"));
    KTEST_ASSERT(s.Gives("str(int(2.7))", "2"));
    KTEST_ASSERT(s.Gives("str(u8(\"255\") + 0)", "255"));
    KTEST_ASSERT_FALSE(s.Run("uint8(\"256\")"));
    KTEST_ASSERT_FALSE(s.Run("let x: int = 2.5"));
    KTEST_ASSERT(s.ErrorHas("decimal vers entier"));
    KTEST_ASSERT(s.Gives("let y: float64 = 3\nstr(y)", "3.0"));
    KTEST_ASSERT_FALSE(s.Run("let z: float32 = 16777217"));
    KTEST_ASSERT(s.ErrorHas("avec perte"));
    KTEST_ASSERT(s.Gives("let w: uint16 = 3\nlet v: uint64 = w\ntype(v)", "uint64"));
    KTEST_ASSERT_FALSE(s.Run("let r: int8 = uint64(3)"));
    KTEST_ASSERT(s.ErrorHas("avec perte"));
}

REGISTER_TEST(numbers, index_comparaisons_et_concepts, aura::kernel::test::Phase::Userland, 60) {
    Session s;
    KTEST_ASSERT(s.vm != nullptr);
    KTEST_ASSERT(s.Gives("let i: uint8 = 1\nstr([10, 20, 30][i])", "20"));
    KTEST_ASSERT(s.True("uint8(3) < 4"));
    KTEST_ASSERT(s.True("int128(5) > uint64(4)"));
    KTEST_ASSERT(s.True("int8(-1) < uint128(1)"));
    KTEST_ASSERT(s.True("float16(0.5) <= 0.5"));
    KTEST_ASSERT(s.Gives("fn somme<T: numeric>(a: T, b: T) -> T { return a + b }\ntype(somme(uint8(1), uint8(2)))",
                         "uint8"));
    KTEST_ASSERT(s.Gives("type(somme(1.5, 2.0))", "float64"));
    KTEST_ASSERT_FALSE(s.Run("somme(\"a\", \"b\")"));
}
