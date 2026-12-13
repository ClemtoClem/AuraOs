/**
 * @file test_sync.cpp
 * @brief Tests des atomiques et des verrous.
 *
 * Ces tests s'exécutent sur un seul cœur : ils ne peuvent pas prouver
 * l'exclusion mutuelle entre processeurs, qui demandera un veritable demarrage
 * SMP. Ils verifient ce qui est verifiable ici, et qui n'est pas rien : la
 * semantique des operations, le comportement du verrou face a lui-meme, et
 * surtout la restauration exacte de l'etat des interruptions — la source
 * d'interblocage la plus courante d'un noyau monoprocesseur.
 */

#include "hal/cpu.hpp"
#include "memory/sync/atomic.hpp"
#include "memory/sync/lock_guard.hpp"
#include "memory/sync/spinlock.hpp"
#include "test/framework.hpp"

using aura::kernel::memory::Atomic;
using aura::kernel::memory::IrqSpinlock;
using aura::kernel::memory::LockGuard;
using aura::kernel::memory::MemoryOrder;
using aura::kernel::memory::NullLock;
using aura::kernel::memory::Spinlock;
using aura::kernel::memory::TryLockGuard;

REGISTER_TEST(atomic, acces, aura::kernel::test::Phase::Sync, 0) {
    Atomic<std::uint64_t> compteur{0};

    KTEST_EXPECT_EQ(compteur.Load(), 0u);

    compteur.Store(42);
    KTEST_EXPECT_EQ(compteur.Load(), 42u);

    // Exchange rend l'ancienne valeur, pas la nouvelle.
    KTEST_EXPECT_EQ(compteur.Exchange(7), 42u);
    KTEST_EXPECT_EQ(compteur.Load(), 7u);

    // Les differents ordres memoire doivent tous fonctionner ; leur effet ne se
    // voit pas sur un seul cœur, mais une valeur mal transmise au builtin
    // provoquerait une erreur de compilation ou un comportement aberrant.
    compteur.Store(1, MemoryOrder::Relaxed);
    KTEST_EXPECT_EQ(compteur.Load(MemoryOrder::Acquire), 1u);
    compteur.Store(2, MemoryOrder::Release);
    KTEST_EXPECT_EQ(compteur.Load(MemoryOrder::Relaxed), 2u);
}

REGISTER_TEST(atomic, arithmetique, aura::kernel::test::Phase::Sync, 1) {
    Atomic<std::uint32_t> valeur{10};

    // Toutes les operations Fetch* rendent la valeur *precedente* : c'est ce qui
    // permet à un compteur de references de savoir qui a pose la derniere.
    KTEST_EXPECT_EQ(valeur.FetchAdd(5), 10u);
    KTEST_EXPECT_EQ(valeur.Load(), 15u);

    KTEST_EXPECT_EQ(valeur.FetchSub(3), 15u);
    KTEST_EXPECT_EQ(valeur.Load(), 12u);

    KTEST_EXPECT_EQ(valeur.FetchAnd(0x0F), 12u);
    KTEST_EXPECT_EQ(valeur.Load(), 12u);

    KTEST_EXPECT_EQ(valeur.FetchOr(0xF0), 12u);
    KTEST_EXPECT_EQ(valeur.Load(), 0xFCu);

    KTEST_EXPECT_EQ(valeur.FetchXor(0xFF), 0xFCu);
    KTEST_EXPECT_EQ(valeur.Load(), 0x03u);

    // Les operateurs de confort rendent la valeur nouvelle, comme leurs
    // homologues non atomiques.
    valeur.Store(0);
    KTEST_EXPECT_EQ(++valeur, 1u);
    KTEST_EXPECT_EQ(valeur++, 1u);
    KTEST_EXPECT_EQ(valeur.Load(), 2u);
    KTEST_EXPECT_EQ(--valeur, 1u);
}

REGISTER_TEST(atomic, comparaison_echange, aura::kernel::test::Phase::Sync, 2) {
    Atomic<std::uint64_t> valeur{100};

    // Succes : la valeur attendue est la bonne.
    std::uint64_t attendu = 100;
    KTEST_EXPECT_TRUE(valeur.CompareExchangeStrong(attendu, 200));
    KTEST_EXPECT_EQ(valeur.Load(), 200u);

    // Echec : `attendu` doit etre mis a jour avec la valeur reelle, ce qui
    // permet de reboucler sans relire.
    attendu = 100;
    KTEST_EXPECT_FALSE(valeur.CompareExchangeStrong(attendu, 300));
    KTEST_EXPECT_EQ(attendu, 200u);
    KTEST_EXPECT_EQ(valeur.Load(), 200u);

    // La forme faible peut echouer spuriousement : la boucle est obligatoire.
    // Elle doit converger meme sans concurrence.
    std::uint64_t courant = valeur.Load();
    int tours = 0;
    while (!valeur.CompareExchangeWeak(courant, courant + 1) && tours < 100) {
        ++tours;
    }
    KTEST_EXPECT_LT(tours, 100);
    KTEST_EXPECT_EQ(valeur.Load(), 201u);
}

REGISTER_TEST(spinlock, prise_et_relachement, aura::kernel::test::Phase::Sync, 10) {
    Spinlock verrou;

    KTEST_EXPECT_FALSE(verrou.IsHeld());

    verrou.Lock();
    KTEST_EXPECT_TRUE(verrou.IsHeld());

    // Un verrou deja tenu doit refuser TryLock — c'est la seule facon de le
    // constater sans se bloquer soi-meme sur un unique cœur.
    KTEST_EXPECT_FALSE(verrou.TryLock());

    verrou.Unlock();
    KTEST_EXPECT_FALSE(verrou.IsHeld());

    KTEST_EXPECT_TRUE(verrou.TryLock());
    KTEST_EXPECT_TRUE(verrou.IsHeld());
    verrou.Unlock();
}

REGISTER_TEST(spinlock, gardes, aura::kernel::test::Phase::Sync, 11) {
    Spinlock verrou;

    {
        const LockGuard garde(verrou);
        KTEST_EXPECT_TRUE(verrou.IsHeld());
    }
    // Le verrou doit etre rendu à la sortie de la portee, sans Unlock explicite.
    KTEST_EXPECT_FALSE(verrou.IsHeld());

    {
        const TryLockGuard garde(verrou);
        KTEST_EXPECT_TRUE(garde.Owns());
        KTEST_EXPECT_TRUE(verrou.IsHeld());

        // Un second garde sur le meme verrou ne doit rien prendre, et surtout
        // rien relacher a sa destruction.
        const TryLockGuard second(verrou);
        KTEST_EXPECT_FALSE(second.Owns());
        KTEST_EXPECT_FALSE(static_cast<bool>(second));
    }
    KTEST_EXPECT_FALSE(verrou.IsHeld());

    // La politique inerte doit se comporter comme un verrou toujours libre.
    NullLock inerte;
    {
        const LockGuard garde(inerte);
        KTEST_EXPECT_FALSE(inerte.IsHeld());
    }
    KTEST_EXPECT_TRUE(inerte.TryLock());
}

REGISTER_TEST(spinlock, interruptions, aura::kernel::test::Phase::Sync, 12) {
    IrqSpinlock verrou;

    // Cette phase s'execute interruptions actives : c'est la precondition du test.
    KTEST_ASSERT_TRUE(HAL::CPU::AreInterruptsEnabled());

    verrou.Lock();
    // Le verrou doit avoir masque les interruptions : sans cela, un gestionnaire
    // qui reclamerait le meme verrou figerait le cœur pour de bon.
    KTEST_EXPECT_FALSE(HAL::CPU::AreInterruptsEnabled());
    KTEST_EXPECT_TRUE(verrou.IsHeld());

    verrou.Unlock();
    // Et les avoir restaurees telles qu'il les avait trouvees.
    KTEST_EXPECT_TRUE(HAL::CPU::AreInterruptsEnabled());
    KTEST_EXPECT_FALSE(verrou.IsHeld());
}

REGISTER_TEST(spinlock, interruptions_imbriquees, aura::kernel::test::Phase::Sync, 13) {
    IrqSpinlock exterieur;
    IrqSpinlock interieur;

    KTEST_ASSERT_TRUE(HAL::CPU::AreInterruptsEnabled());

    exterieur.Lock();
    KTEST_EXPECT_FALSE(HAL::CPU::AreInterruptsEnabled());

    // Le verrou imbrique trouve les interruptions deja masquees. Il doit s'en
    // souvenir : les demasquer a son relachement rouvrirait la section critique
    // exterieure, ce qui est precisement l'erreur que la sauvegarde evite.
    interieur.Lock();
    KTEST_EXPECT_FALSE(HAL::CPU::AreInterruptsEnabled());

    interieur.Unlock();
    KTEST_EXPECT_FALSE(HAL::CPU::AreInterruptsEnabled());

    exterieur.Unlock();
    KTEST_EXPECT_TRUE(HAL::CPU::AreInterruptsEnabled());
}

REGISTER_TEST(spinlock, tentative_avec_interruptions, aura::kernel::test::Phase::Sync, 14) {
    IrqSpinlock verrou;

    KTEST_ASSERT_TRUE(HAL::CPU::AreInterruptsEnabled());

    KTEST_ASSERT_TRUE(verrou.TryLock());
    KTEST_EXPECT_FALSE(HAL::CPU::AreInterruptsEnabled());

    // Une tentative qui echoue ne doit pas laisser les interruptions masquees :
    // l'appelant repartirait sinon en section critique sans le savoir.
    KTEST_EXPECT_FALSE(verrou.TryLock());
    KTEST_EXPECT_FALSE(HAL::CPU::AreInterruptsEnabled());

    verrou.Unlock();
    KTEST_EXPECT_TRUE(HAL::CPU::AreInterruptsEnabled());

    // Sur un verrou libre, un echec de TryLock est impossible ; on verifie tout
    // de meme que l'etat d'origine est preserve depuis un contexte deja masque.
    HAL::CPU::DisableInterrupts();
    KTEST_ASSERT_TRUE(verrou.TryLock());
    verrou.Unlock();
    KTEST_EXPECT_FALSE(HAL::CPU::AreInterruptsEnabled());
    HAL::CPU::EnableInterrupts();
}
