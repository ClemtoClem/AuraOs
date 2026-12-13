#pragma once

/**
 * @brief Framework de tests exécutés au démarrage du noyau.
 *
 * ## Pourquoi un enregistrement par section
 * Les scripts d'édition de liens du projet ne contiennent pas de `.init_array` :
 * aucun constructeur statique n'est exécuté. Un enregistrement classique par
 * objet global auto-inscrit est donc impossible.
 * À la place, chaque REGISTER_TEST dépose un descripteur constant dans une
 * section dédiée `ktests`. L'éditeur de liens concatène ces descripteurs et les
 * borne par __ktests_start / __ktests_end : le lanceur n'a plus qu'à parcourir
 * ce tableau. Rien n'est alloué, rien n'est construit avant kmain.
 *
 * ## Ordre d'exécution
 * Un test appartient à une Phase, qui correspond à un point précis de la
 * séquence de démarrage : un test du gestionnaire physique ne peut pas
 * s'exécuter avant que celui-ci n'existe. À l'intérieur d'une phase, le champ
 * `order` départage. Le lanceur trie sur (phase, order, suite, name) : l'ordre
 * est donc déterministe et indépendant de l'ordre d'édition de liens.
 *
 * ## Utilisation
 * @code
 * REGISTER_TEST(bitmap, allocation_simple, Phase::Pma, 10) {
 *     KTEST_ASSERT(bitmap.Initialise());
 *     KTEST_EXPECT_EQ(bitmap.FreeCount(), 128u);
 * }
 * @endcode
 */

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace aura::kernel::test {

    /**
     * @brief Point de la séquence de démarrage auquel un test peut s'exécuter.
     * L'ordre de l'énumération est l'ordre d'exécution.
     */
    enum class Phase : std::uint32_t {
        Core = 0,   ///< Types, arithmétique, bit twiddling — aucune dépendance.
        Sync,       ///< Atomiques, verrous. Exige les interruptions actives.
        Bootstrap,  ///< Allocateur d'amorçage.
        Pma,        ///< Gestionnaire de mémoire physique.
        Vmm,        ///< Espaces d'adressage et pagination.
        Heap,       ///< Tas du noyau.
        Gfx,        ///< Framebuffer et affichage.
        Pci,        ///< Énumération du bus PCI.
        Dma,        ///< DMA et MMIO.
        Iommu,      ///< IOMMU.
        Device,     ///< Modèle de périphériques, devfs.
        Smp,        ///< Caches per-CPU, contention.
        Process,    ///< Processus, IPC, boites aux lettres.
        Late,       ///< COW, allocation paresseuse, mmap.
        Userland,   ///< Langage, services, compositeur.
        Stress,     ///< Benchmarks et tests de charge, après tous les autres.
        Count       ///< Sentinelle : nombre de phases.
    };

    // Nom lisible d'une phase.
    const char* PhaseName(Phase phase);

    /**
     * @brief État d'un test en cours d'exécution.
     * Passe par référence à chaque test sous le nom `ctx` (voir REGISTER_TEST) ;
     * les macros KTEST_* s'en servent implicitement.
     */
    class Context {
    public:
        // Comptabilise une vérification. Appelée par les macros KTEST_*.
        void Count() { ++m_checks; }

        /**
         * @brief Signale l'échec du test courant et affiche le diagnostic.
         * 
         * Le libellé commence par « [FAILED] », que la cible `make test`
         * recherche : un test noyau en échec fait donc échouer la construction.
         */
        [[gnu::format(printf, 4, 5)]]
        void Fail(const char* file, int line, const char* format, ...);

        bool
          Failed() const { return m_failed; }
        std::uint32_t Checks() const { return m_checks; }

        // Réinitialise le contexte avant l'exécution d'un test.
        void Begin(const char* suite, const char* name);

    private:
        const char*   m_suite  = "";
        const char*   m_name   = "";
        bool m_failed = false;
        std::uint32_t m_checks = 0;
    };

    // Signature d'un test. Un test signale ses échecs par le contexte.
    using Function = void (*)(Context& ctx);

    /**
     * @brief Descripteur déposé en section `ktests` par REGISTER_TEST.
     *
     * La taille est un multiple de 8 : les descripteurs se suivent donc sans
     * remplissage, quelle que soit l'unité de compilation d'origine.
     */
    struct Case {
        const char*  suite;
        const char*  name;
        Phase phase;
        std::int32_t order;
        Function run;
    };

    static_assert(sizeof(Case) % 8 == 0,
                  "Les descripteurs doivent se suivre sans remplissage dans la section");
    static_assert(alignof(Case) == 8,
                  "L'alignement doit correspondre à celui imposé par REGISTER_TEST");

    namespace Runner {

        /**
         * @brief Exécuter tous les tests enregistrés pour cette phase.
         * @returns `true` si tous ont réussi (ou s'il n'y en a aucun).
         */
        bool RunPhase(Phase phase);

        // Nombre total de tests enregistrés, toutes phases confondues.
        std::size_t Registered();

        // Tests que le lanceur peut trier et exécuter. Au-delà, les derniers
        // seraient ignorés — ce qu'un test du cadre lui-même dénonce.
        [[nodiscard]] std::size_t Capacity(void);

        // Nombre de tests exécutés jusqu'ici, et nombre d'échecs.
        std::size_t Executed();
        std::size_t Failures();

        // Bilan global, à afficher en fin de séquence de démarrage.
        void PrintSummary();

    } /* namespace Runner */

    namespace detail {

        // Un type est affichable si sa valeur tient dans un entier 64 bits.
        template <typename T>
        inline constexpr bool Printable =
            std::is_integral_v<T> || std::is_pointer_v<T> || std::is_enum_v<T>;

        template <typename T>
        std::uint64_t ToUnsigned(const T& value) {
            if constexpr (std::is_pointer_v<T>) {
                return reinterpret_cast<std::uint64_t>(value);
            } else if constexpr (std::is_enum_v<T>) {
                return static_cast<std::uint64_t>(
                    static_cast<std::underlying_type_t<T>>(value));
            } else {
                return static_cast<std::uint64_t>(value);
            }
        }

        // Rapporte l'échec d'une comparaison, en affichant les valeurs si possible.
        template <typename A, typename B>
        void ReportComparison(Context& ctx, const char* file, int line,
                              const char* left_text, const char* comparison,
                              const char* right_text, const A& left, const B& right) {
            if constexpr (Printable<A> && Printable<B>) {
                ctx.Fail(file, line, "%s %s %s -- gauche = 0x%lx, droite = 0x%lx",
                         left_text, comparison, right_text,
                         static_cast<unsigned long>(ToUnsigned(left)),
                         static_cast<unsigned long>(ToUnsigned(right)));
            } else {
                ctx.Fail(file, line, "%s %s %s -- valeurs non affichables",
                         left_text, comparison, right_text);
            }
        }

    } /* namespace detail */

} /* namespace aura::kernel::test */

// ============================================================================
// ENREGISTREMENT
// ============================================================================

#ifndef KERNEL_TESTS
#define KERNEL_TESTS 1
#endif

#if KERNEL_TESTS

/**
 * @brief Déclare un test et l'enregistre pour la phase indiquée.
 *
 * Le corps du test suit immédiatement la macro. Le contexte y est accessible
 * sous le nom `ctx`.
 *
 * @param suite_ Identifiant de la suite (sans guillemets).
 * @param name_  Identifiant du test (sans guillemets).
 * @param phase_ Valeur de aura::kernel::test::Phase.
 * @param order_ Rang au sein de la phase ; les plus petits passent en premier.
 */
#define REGISTER_TEST(suite_, name_, phase_, order_)  \
    static void ktest_fn_##suite_##_##name_(::aura::kernel::test::Context& ctx);  \
    [[gnu::used, gnu::section("ktests"), gnu::aligned(8)]]  \
    static const ::aura::kernel::test::Case ktest_case_##suite_##_##name_ = {  \
        #suite_, #name_, (phase_), (order_), &ktest_fn_##suite_##_##name_};  \
    static void ktest_fn_##suite_##_##name_([[maybe_unused]]  \
                                            ::aura::kernel::test::Context& ctx)

#else

// Tests désactivés : le corps reste compilé — donc vérifié par le compilateur —
// mais n'est ni enregistré ni exécuté.
#define REGISTER_TEST(suite_, name_, phase_, order_)  \
    [[maybe_unused]] static void ktest_fn_##suite_##_##name_(  \
        [[maybe_unused]] ::aura::kernel::test::Context& ctx)

#endif /* KERNEL_TESTS */

// ============================================================================
// ASSERTIONS
// ============================================================================

// KTEST_EXPECT_* signale l'échec et poursuit le test : utile pour récolter
// plusieurs erreurs d'un coup.
// KTEST_ASSERT_* signale l'échec et interrompt le test : à employer dès que la
// suite du test n'aurait plus de sens.

#define KTEST_CHECK_(condition_, text_, abort_)  \
    do {  \
        ctx.Count();  \
        if (!(condition_)) {  \
            ctx.Fail(__FILE__, __LINE__, "%s est faux", text_);  \
            abort_;  \
        }  \
    } while (false)

#define KTEST_COMPARE_(left_, comparison_, right_, abort_)  \
    do {  \
        ctx.Count();  \
        const auto ktest_left_  = (left_);  \
        const auto ktest_right_ = (right_);  \
        if (!(ktest_left_ comparison_ ktest_right_)) {  \
            ::aura::kernel::test::detail::ReportComparison(  \
                ctx, __FILE__, __LINE__, #left_, #comparison_, #right_,  \
                ktest_left_, ktest_right_);  \
            abort_;  \
        }  \
    } while (false)

#define KTEST_EXPECT(condition_) KTEST_CHECK_(condition_, #condition_, (void)0)
#define KTEST_ASSERT(condition_) KTEST_CHECK_(condition_, #condition_, return)

#define KTEST_EXPECT_TRUE(value_) KTEST_EXPECT((value_))
#define KTEST_EXPECT_FALSE(value_) KTEST_EXPECT(!(value_))
#define KTEST_ASSERT_TRUE(value_) KTEST_ASSERT((value_))
#define KTEST_ASSERT_FALSE(value_) KTEST_ASSERT(!(value_))

#define KTEST_EXPECT_EQ(left_, right_) KTEST_COMPARE_(left_, ==, right_, (void)0)
#define KTEST_EXPECT_NE(left_, right_) KTEST_COMPARE_(left_, !=, right_, (void)0)
#define KTEST_EXPECT_LT(left_, right_) KTEST_COMPARE_(left_, <,  right_, (void)0)
#define KTEST_EXPECT_LE(left_, right_) KTEST_COMPARE_(left_, <=, right_, (void)0)
#define KTEST_EXPECT_GT(left_, right_) KTEST_COMPARE_(left_, >,  right_, (void)0)
#define KTEST_EXPECT_GE(left_, right_) KTEST_COMPARE_(left_, >=, right_, (void)0)

#define KTEST_ASSERT_EQ(left_, right_) KTEST_COMPARE_(left_, ==, right_, return)
#define KTEST_ASSERT_NE(left_, right_) KTEST_COMPARE_(left_, !=, right_, return)
#define KTEST_ASSERT_LT(left_, right_) KTEST_COMPARE_(left_, <,  right_, return)
#define KTEST_ASSERT_LE(left_, right_) KTEST_COMPARE_(left_, <=, right_, return)
#define KTEST_ASSERT_GT(left_, right_) KTEST_COMPARE_(left_, >,  right_, return)
#define KTEST_ASSERT_GE(left_, right_) KTEST_COMPARE_(left_, >=, right_, return)

// Échec inconditionnel, avec un message libre.
#define KTEST_FAIL(...)  \
    do {  \
        ctx.Count();  \
        ctx.Fail(__FILE__, __LINE__, __VA_ARGS__);  \
    } while (false)
