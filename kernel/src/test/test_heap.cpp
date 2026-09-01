/**
 * @file test_heap.cpp
 * @brief Tests des classes de tailles, du slab et du tas du noyau.
 *
 * Les tests du tas verifient systematiquement que la memoire physique revient a
 * son compte initial : c'est la seule chose qui revele une fuite, et aucune
 * assertion fonctionnelle ne la verrait.
 */

#include "memory/heap/kernel_heap.hpp"
#include "memory/heap/size_classes.hpp"
#include "memory/heap/slab.hpp"
#include "test/framework.hpp"

using kernel::memory::MINIMUM_ALIGNMENT;
using kernel::memory::PhysicalPageSource;
using kernel::memory::SIZE_CLASS_COUNT;
using kernel::memory::SizeClassBytes;
using kernel::memory::SizeClassOf;
using kernel::memory::SlabHeader;
namespace Page = kernel::memory::Page;

namespace {

    using Cache = kernel::memory::SlabCache<PhysicalPageSource>;

    PhysicalPageSource& Source() {
        static PhysicalPageSource source;
        if (!source.IsReady()) {
            source.Bind(kernel::memory::PhysicalMemory());
        }
        return source;
    }

} /* namespace */

// ============================================================================
// CLASSES DE TAILLES
// ============================================================================

REGISTER_TEST(size_classes, correspondance, kernel::test::Phase::Heap, 0) {
    // Les classes doivent etre strictement croissantes : un palier egal ou
    // decroissant rendrait la recherche incoherente.
    for (std::size_t index = 1; index < SIZE_CLASS_COUNT; ++index) {
        KTEST_ASSERT_GT(SizeClassBytes(index), SizeClassBytes(index - 1));
    }

    // Toute demande doit tomber dans une classe au moins aussi grande.
    for (std::size_t size = 1; size <= kernel::memory::LARGEST_SIZE_CLASS; ++size) {
        const std::size_t index = SizeClassOf(size);
        KTEST_ASSERT_LT(index, SIZE_CLASS_COUNT);
        KTEST_ASSERT_GE(SizeClassBytes(index), size);

        // ...et dans la plus petite qui convienne, sinon la perte interne
        // dépasserait ce que le decoupage promet.
        if (index > 0) {
            KTEST_ASSERT_LT(SizeClassBytes(index - 1), size);
        }
    }

    // Au-dela, la demande doit court-circuiter les slabs.
    KTEST_EXPECT_EQ(SizeClassOf(kernel::memory::LARGEST_SIZE_CLASS + 1),
                    SIZE_CLASS_COUNT);
    KTEST_EXPECT_EQ(SizeClassOf(0), SIZE_CLASS_COUNT);
    KTEST_EXPECT_TRUE(kernel::memory::IsLargeRequest(4096, MINIMUM_ALIGNMENT));
    KTEST_EXPECT_TRUE(kernel::memory::IsLargeRequest(16, 4096));
}

// ============================================================================
// SLAB
// ============================================================================

REGISTER_TEST(slab, allocation, kernel::test::Phase::Heap, 10) {
    auto& frames = kernel::memory::PhysicalMemory();
    const std::uint64_t avant = frames.FreePageCount();

    {
        Cache cache;
        KTEST_ASSERT_TRUE(cache.Initialise(Source(), 64, "test").IsOk());
        KTEST_EXPECT_GT(cache.Capacity(), 32u);
        KTEST_EXPECT_EQ(cache.ObjectSize(), 64u);
        KTEST_EXPECT_EQ(cache.SlabCount(), 0u);

        void* premier = cache.Allocate();
        KTEST_ASSERT_NE(premier, static_cast<void*>(nullptr));
        KTEST_EXPECT_EQ(cache.SlabCount(), 1u);
        KTEST_EXPECT_EQ(cache.LiveObjects(), 1u);

        void* second = cache.Allocate();
        KTEST_ASSERT_NE(second, static_cast<void*>(nullptr));

        // Deux objets vivants ne doivent jamais se confondre ni se recouvrir.
        KTEST_EXPECT_NE(premier, second);
        const auto distance = reinterpret_cast<std::uint64_t>(second) -
                              reinterpret_cast<std::uint64_t>(premier);
        KTEST_EXPECT_GE(distance, 64u);

        // L'alignement minimal est garanti quelle que soit la taille demandee.
        KTEST_EXPECT_EQ(reinterpret_cast<std::uint64_t>(premier) % MINIMUM_ALIGNMENT, 0u);

        cache.Free(premier);
        cache.Free(second);
        KTEST_EXPECT_EQ(cache.LiveObjects(), 0u);

        cache.Trim();
    }

    KTEST_EXPECT_EQ(frames.FreePageCount(), avant);
}

REGISTER_TEST(slab, reutilisation, kernel::test::Phase::Heap, 11) {
    auto& frames = kernel::memory::PhysicalMemory();
    const std::uint64_t avant = frames.FreePageCount();

    {
        Cache cache;
        KTEST_ASSERT_TRUE(cache.Initialise(Source(), 32, "test").IsOk());

        void* premier = cache.Allocate();
        KTEST_ASSERT_NE(premier, static_cast<void*>(nullptr));
        cache.Free(premier);

        // Un objet rendu doit repartir immediatement : c'est tout l'interet du
        // slab, et cela prouve que le chainage libre est correct.
        void* reprise = cache.Allocate();
        KTEST_EXPECT_EQ(reprise, premier);

        // Un seul slab doit avoir suffi.
        KTEST_EXPECT_EQ(cache.SlabCount(), 1u);
        cache.Free(reprise);
        cache.Trim();
    }

    KTEST_EXPECT_EQ(frames.FreePageCount(), avant);
}

REGISTER_TEST(slab, plusieurs_slabs, kernel::test::Phase::Heap, 12) {
    auto& frames = kernel::memory::PhysicalMemory();
    const std::uint64_t avant = frames.FreePageCount();

    {
        Cache cache;
        KTEST_ASSERT_TRUE(cache.Initialise(Source(), 256, "test").IsOk());

        const std::uint16_t capacite = cache.Capacity();
        KTEST_ASSERT_GT(capacite, 0u);

        // Remplir un slab entier puis en demander un de plus doit faire naitre
        // un second slab, sans que le premier ne perde ses objets.
        constexpr std::size_t MAX = 64;
        void* objets[MAX] = {};
        const std::size_t total =
            (static_cast<std::size_t>(capacite) + 1 < MAX)
                ? static_cast<std::size_t>(capacite) + 1
                : MAX;

        for (std::size_t index = 0; index < total; ++index) {
            objets[index] = cache.Allocate();
            KTEST_ASSERT_NE(objets[index], static_cast<void*>(nullptr));
        }

        if (total > static_cast<std::size_t>(capacite)) {
            KTEST_EXPECT_EQ(cache.SlabCount(), 2u);
        }
        KTEST_EXPECT_EQ(cache.LiveObjects(), total);

        // Aucun objet ne doit apparaitre deux fois.
        for (std::size_t left = 0; left < total; ++left) {
            for (std::size_t right = left + 1; right < total; ++right) {
                KTEST_ASSERT_NE(objets[left], objets[right]);
            }
        }

        for (std::size_t index = 0; index < total; ++index) {
            cache.Free(objets[index]);
        }
        KTEST_EXPECT_EQ(cache.LiveObjects(), 0u);
        cache.Trim();
    }

    KTEST_EXPECT_EQ(frames.FreePageCount(), avant);
}

REGISTER_TEST(slab, ecriture_sans_recouvrement, kernel::test::Phase::Heap, 13) {
    auto& frames = kernel::memory::PhysicalMemory();
    const std::uint64_t avant = frames.FreePageCount();

    {
        Cache cache;
        KTEST_ASSERT_TRUE(cache.Initialise(Source(), 64, "test").IsOk());

        constexpr std::size_t COUNT = 32;
        std::uint64_t* objets[COUNT] = {};

        // Ecrire une signature distincte dans chaque objet, puis la relire :
        // si deux objets se recouvraient, les signatures se detruiraient.
        for (std::size_t index = 0; index < COUNT; ++index) {
            objets[index] = static_cast<std::uint64_t*>(cache.Allocate());
            KTEST_ASSERT_NE(objets[index], static_cast<std::uint64_t*>(nullptr));
            for (std::size_t word = 0; word < 8; ++word) {
                objets[index][word] = 0xC0FFEE00ull + index;
            }
        }

        for (std::size_t index = 0; index < COUNT; ++index) {
            for (std::size_t word = 0; word < 8; ++word) {
                KTEST_ASSERT_EQ(objets[index][word], 0xC0FFEE00ull + index);
            }
        }

        for (std::size_t index = 0; index < COUNT; ++index) {
            cache.Free(objets[index]);
        }
        cache.Trim();
    }

    KTEST_EXPECT_EQ(frames.FreePageCount(), avant);
}

// ============================================================================
// TAS
// ============================================================================

REGISTER_TEST(heap, petites_allocations, kernel::test::Phase::Heap, 20) {
    auto& heap = kernel::memory::Heap();
    KTEST_ASSERT_TRUE(kernel::memory::IsHeapReady());

    // Une allocation de chaque classe : toutes doivent aboutir, etre alignees,
    // et se trouver dans une page marquee comme slab.
    for (std::size_t index = 0; index < SIZE_CLASS_COUNT; ++index) {
        const std::size_t size = SizeClassBytes(index);
        void* block = heap.Allocate(size);
        KTEST_ASSERT_NE(block, static_cast<void*>(nullptr));
        KTEST_ASSERT_EQ(reinterpret_cast<std::uint64_t>(block) % MINIMUM_ALIGNMENT, 0u);

        // Ecrire toute la zone demandee : un debordement d'une seule classe
        // corromprait l'objet voisin, et le test suivant le verrait.
        memset(block, 0xA5, size);

        heap.Deallocate(block);
    }

    // Une demande de taille nulle doit tout de meme rendre une adresse unique.
    void* vide = heap.Allocate(0);
    KTEST_EXPECT_NE(vide, static_cast<void*>(nullptr));
    heap.Deallocate(vide);

    // Liberer nullptr est sans effet, comme le veut la convention.
    heap.Deallocate(nullptr);
}

REGISTER_TEST(heap, grandes_allocations, kernel::test::Phase::Heap, 21) {
    auto& heap   = kernel::memory::Heap();
    auto& frames = kernel::memory::PhysicalMemory();

    const std::uint64_t avant = frames.FreePageCount();

    // Au-dela de la derniere classe, la demande court-circuite les slabs.
    void* grand = heap.Allocate(16 * 1024);
    KTEST_ASSERT_NE(grand, static_cast<void*>(nullptr));
    KTEST_EXPECT_EQ(reinterpret_cast<std::uint64_t>(grand) % Page::SIZE, 0u);
    KTEST_EXPECT_LT(frames.FreePageCount(), avant);

    memset(grand, 0x5A, 16 * 1024);
    heap.Deallocate(grand);

    // Toutes les trames doivent revenir : le tas retrouve l'ordre reel dans les
    // metadonnees plutot que de le recalculer depuis la taille demandee.
    KTEST_EXPECT_EQ(frames.FreePageCount(), avant);

    // Un alignement severe passe aussi par ce chemin.
    void* aligne = heap.Allocate(64, 4096);
    KTEST_ASSERT_NE(aligne, static_cast<void*>(nullptr));
    KTEST_EXPECT_EQ(reinterpret_cast<std::uint64_t>(aligne) % 4096, 0u);
    heap.Deallocate(aligne);
    KTEST_EXPECT_EQ(frames.FreePageCount(), avant);
}

REGISTER_TEST(heap, deux_chemins_melanges, kernel::test::Phase::Heap, 22) {
    auto& heap   = kernel::memory::Heap();
    auto& frames = kernel::memory::PhysicalMemory();

    // Le releve doit suivre un nettoyage. Chaque cache retient un slab vide en
    // reserve — c'est ce qui evite de relacher et reprendre une page à chaque
    // oscillation autour d'un seuil — et ces slabs, herites des tests
    // precedents, seraient rendus par le Trim final au lieu de rester stables.
    heap.Trim();
    const std::uint64_t avant = frames.FreePageCount();

    // Alterner petites et grandes allocations : le tas doit reconnaitre la
    // provenance de chaque bloc a la liberation, sans que l'appelant ne la lui
    // rappelle.
    constexpr std::size_t COUNT = 24;
    void* blocs[COUNT] = {};

    for (std::size_t index = 0; index < COUNT; ++index) {
        const std::size_t size =
            (index % 3 == 0) ? std::size_t{8192} : (std::size_t{16} << (index % 5));
        blocs[index] = heap.Allocate(size);
        KTEST_ASSERT_NE(blocs[index], static_cast<void*>(nullptr));
        memset(blocs[index], static_cast<int>(index), size);
    }

    // Liberer dans le desordre : rien ne doit dependre de l'ordre.
    for (std::size_t index = 0; index < COUNT; index += 2) {
        heap.Deallocate(blocs[index]);
    }
    for (std::size_t index = 1; index < COUNT; index += 2) {
        heap.Deallocate(blocs[index]);
    }

    heap.Trim();
    KTEST_EXPECT_EQ(frames.FreePageCount(), avant);
}

REGISTER_TEST(heap, operateurs_cpp, kernel::test::Phase::Heap, 23) {
    auto& frames = kernel::memory::PhysicalMemory();

    kernel::memory::Heap().Trim();
    const std::uint64_t avant = frames.FreePageCount();

    // Le compilateur passe par ces operateurs : c'est le seul test qui verifie
    // que new et delete sont réellement branches sur le tas.
    struct Objet {
        std::uint64_t valeurs[4];
        explicit Objet(std::uint64_t seed) {
            for (std::size_t index = 0; index < 4; ++index) {
                valeurs[index] = seed + index;
            }
        }
    };

    auto* objet = new Objet{42};
    KTEST_ASSERT_NE(objet, static_cast<Objet*>(nullptr));
    KTEST_EXPECT_EQ(objet->valeurs[0], 42u);
    KTEST_EXPECT_EQ(objet->valeurs[3], 45u);
    delete objet;

    auto* tableau = new std::uint64_t[16];
    KTEST_ASSERT_NE(tableau, static_cast<std::uint64_t*>(nullptr));
    for (std::size_t index = 0; index < 16; ++index) {
        tableau[index] = index;
    }
    KTEST_EXPECT_EQ(tableau[15], 15u);
    delete[] tableau;

    // Un type sur-aligne emprunte les surcharges alignees.
    struct alignas(64) Aligne {
        std::uint64_t valeur;
    };

    auto* sur_aligne = new Aligne{7};
    KTEST_ASSERT_NE(sur_aligne, static_cast<Aligne*>(nullptr));
    KTEST_EXPECT_EQ(reinterpret_cast<std::uint64_t>(sur_aligne) % 64, 0u);
    KTEST_EXPECT_EQ(sur_aligne->valeur, 7u);
    delete sur_aligne;

    kernel::memory::Heap().Trim();
    KTEST_EXPECT_EQ(frames.FreePageCount(), avant);
}
