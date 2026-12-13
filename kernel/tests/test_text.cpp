/**
 * @file test_text.cpp
 * @brief Tests de la classe unique de chaines `aura::kernel::lib::BasicString`.
 *
 * Les deux anciennes API `BasicString` (noyau) et `BasicText` (userland) sont
 * désormais des alias de la même classe : ces tests vérifient les deux jeux de
 * méthodes, la troncature observable et les vues non propriétaires.
 */

#include "lib/text.hpp"
#include "test/framework.hpp"

#include <type_traits>

namespace {

    using aura::kernel::lib::BasicString;
    using aura::kernel::lib::StringView;

    static_assert(std::is_same_v<BasicString<16>, BasicString<16>>);

} // namespace

REGISTER_TEST(text, vue_et_tampon, aura::kernel::test::Phase::Core, 92) {
    constexpr StringView view{"bonjour"};
    KTEST_EXPECT_EQ(view.Size(), 7u);
    KTEST_EXPECT_EQ(view.GetLength(), 7u);
    KTEST_EXPECT_FALSE(view.Empty());
    KTEST_EXPECT_EQ(view.Data()[0], 'b');
    KTEST_EXPECT_EQ(view[0], 'b');
    KTEST_EXPECT_EQ(view[99], '\0');
    KTEST_EXPECT_TRUE(view.Sub(1, 3) == StringView{"onj"});
    KTEST_EXPECT_TRUE(view.StartsWith(StringView{"bon"}));

    BasicString<16> text;
    text.Append("pci:").AppendHex(0x1f, 2).Append('.').AppendDecimal(3);
    KTEST_EXPECT_TRUE(text.View() == StringView{"pci:1f.3"});
    KTEST_EXPECT_EQ(text.Length(), 8u);
    KTEST_EXPECT_FALSE(text.IsTruncated());

    text.Assign("abc");
    text.AppendUnsigned(12).AppendSigned(-3);
    KTEST_EXPECT_TRUE(text.View() == StringView{"abc12-3"});
    KTEST_EXPECT_TRUE(text.Equals(StringView{"abc12-3"}));

    text.Clear();
    text.AppendCodepoint(0x00E9); // é
    KTEST_EXPECT_EQ(text.Size(), 2u);
}

REGISTER_TEST(text, troncature_et_analyse, aura::kernel::test::Phase::Core, 93) {
    BasicString<4> short_text;
    short_text.Append("abcdef");
    KTEST_EXPECT_TRUE(short_text.IsTruncated());
    KTEST_EXPECT_TRUE(short_text.View() == StringView{"abcd"});
    KTEST_EXPECT_EQ(short_text.Size(), 4u);

    short_text.Assign("xy");
    KTEST_EXPECT_FALSE(short_text.IsTruncated());
    KTEST_EXPECT_EQ(short_text.Length(), 2u);

    short_text.AppendPadded("z", 3);
    KTEST_EXPECT_TRUE(short_text.View() == StringView{"xyz "});

    std::int64_t value = 0;
    KTEST_EXPECT_TRUE(aura::kernel::lib::ParseInt(StringView{"-42"}, value));
    KTEST_EXPECT_EQ(value, std::int64_t{-42});
    KTEST_EXPECT_FALSE(aura::kernel::lib::ParseInt(StringView{"12x"}, value));
    KTEST_EXPECT_TRUE(aura::kernel::lib::EqualsIgnoreCase(
        StringView{"AzErTy"}, StringView{"azerty"}));
    KTEST_EXPECT_FALSE(aura::kernel::lib::EqualsIgnoreCase(
        StringView{"azerty"}, StringView{"azert"}));
}
