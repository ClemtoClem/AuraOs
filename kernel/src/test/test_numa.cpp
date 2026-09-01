/**
 * @brief Tests de la topologie de proximite et du placement des allocations.
 *
 * Ils s'executent sur une machine a un seul noeud comme sur une machine a
 * plusieurs, et c'est voulu : la moitie des proprietes verifiees ici — densite
 * de la numerotation, coherence de NodeOf, absence de fuite — doivent tenir
 * dans les deux cas. Les tests qui exigent reellement plusieurs noeuds le disent
 * et se retirent proprement quand la machine n'en a qu'un.
 *
 * `make NODES=2 test` fournit la seconde configuration.
 */

#include "memory/pma/numa.hpp"
#include "memory/pma/zone.hpp"
#include "test/framework.hpp"

namespace {

using kernel::memory::MemoryPolicy;
using kernel::memory::NodeId;
using kernel::memory::NumaConstraints;
using kernel::memory::PhysicalAddress;
using kernel::memory::PhysicalAllocationConstraints;

namespace Page = kernel::memory::Page;

NodeId Node(std::size_t index) {
    return NodeId{static_cast<NodeId::ValueType>(index)};
}

} /* namespace */

REGISTER_TEST(numa, topologie_initialisee, kernel::test::Phase::Pma, 60) {
    const auto& numa = kernel::memory::Numa();

    KTEST_ASSERT_TRUE(numa.IsInitialised());

    // Une machine sans NUMA declare un noeud unique : ce n'est pas un repli,
    // c'est sa description exacte. La table n'est donc jamais vide.
    KTEST_EXPECT_GE(numa.Count(), std::size_t{1});
    KTEST_EXPECT_LE(numa.Count(), kernel::memory::MAX_NODES);
    KTEST_EXPECT_GE(numa.RangeCount(), std::size_t{1});
    KTEST_EXPECT_EQ(numa.IsDistributed(), numa.Count() > 1);
}

REGISTER_TEST(numa, plages_coherentes, kernel::test::Phase::Pma, 61) {
    const auto& numa = kernel::memory::Numa();

    for (std::size_t index = 0; index < numa.RangeCount(); ++index) {
        const auto& described = numa.RangeAt(index);

        KTEST_ASSERT_FALSE(described.range.IsEmpty());
        KTEST_ASSERT_TRUE(described.node.IsValid());
        KTEST_EXPECT_LT(described.node.Index(), numa.Count());

        // Chaque adresse de la plage doit se retrouver dans son propre noeud :
        // c'est la seule chose que le gestionnaire physique demande a cette
        // table, et il la demande a chaque liberation.
        const auto debut = numa.NodeOf(described.range.Start());
        KTEST_ASSERT_TRUE(debut.IsSome());
        KTEST_EXPECT_EQ(debut.Unwrap().Value(), described.node.Value());

        const auto fin = numa.NodeOf(described.range.End() - 1);
        KTEST_ASSERT_TRUE(fin.IsSome());
        KTEST_EXPECT_EQ(fin.Unwrap().Value(), described.node.Value());

        // Aucune plage ne doit en recouvrir une autre : une adresse
        // appartiendrait alors a deux noeuds, et le compte des trames libres
        // par noeud deviendrait faux sans que rien ne le signale.
        for (std::size_t other = index + 1; other < numa.RangeCount(); ++other) {
            KTEST_EXPECT_FALSE(described.range.Overlaps(numa.RangeAt(other).range));
        }
    }

    // Une adresse hors de toute plage ne doit designer aucun noeud, plutot que
    // le premier par defaut.
    KTEST_EXPECT_TRUE(numa.NodeOf(PhysicalAddress{0xFFFF'FF00'0000'0000ull}).IsNone());
}

REGISTER_TEST(numa, distances_plausibles, kernel::test::Phase::Pma, 62) {
    const auto& numa = kernel::memory::Numa();

    for (std::size_t from = 0; from < numa.Count(); ++from) {
        // La distance d'un noeud a lui-meme est la reference : dix, par
        // convention ACPI reprise par le Device Tree.
        KTEST_EXPECT_EQ(numa.Distance(Node(from), Node(from)),
                        kernel::memory::LOCAL_DISTANCE);

        for (std::size_t to = 0; to < numa.Count(); ++to) {
            if (from == to) {
                continue;
            }
            // Un acces distant n'est jamais plus rapide qu'un acces local.
            KTEST_EXPECT_GE(numa.Distance(Node(from), Node(to)),
                            kernel::memory::LOCAL_DISTANCE);
        }
    }
}

REGISTER_TEST(numa, ordre_de_repli_trie_par_distance, kernel::test::Phase::Pma, 63) {
    const auto& numa = kernel::memory::Numa();

    for (std::size_t start = 0; start < numa.Count(); ++start) {
        NodeId order[kernel::memory::MAX_NODES];
        const std::size_t count = numa.FallbackOrder(Node(start), order);

        KTEST_ASSERT_EQ(count, numa.Count());

        // Le noeud de depart vient toujours en premier : c'est la definition
        // meme de l'affinite locale.
        KTEST_EXPECT_EQ(order[0].Value(), Node(start).Value());

        // Les distances doivent croitre : le noeud le plus proche n'est pas le
        // suivant dans la numerotation, et l'y supposer choisirait la mauvaise
        // banque une fois sur deux.
        for (std::size_t rank = 1; rank < count; ++rank) {
            KTEST_EXPECT_LE(numa.Distance(Node(start), order[rank - 1]),
                            numa.Distance(Node(start), order[rank]));
        }

        // Tous les noeuds doivent figurer, et une seule fois : un noeud oublie
        // serait de la memoire inaccessible en cas de saturation.
        for (std::size_t left = 0; left < count; ++left) {
            for (std::size_t right = left + 1; right < count; ++right) {
                KTEST_EXPECT_NE(order[left].Value(), order[right].Value());
            }
        }
    }
}

REGISTER_TEST(numa, comptes_par_noeud_coherents, kernel::test::Phase::Pma, 64) {
    const auto& numa     = kernel::memory::Numa();
    const auto& physical = kernel::memory::PhysicalMemory();

    std::uint64_t libres = 0;
    std::uint64_t total  = 0;

    for (std::size_t index = 0; index < numa.Count(); ++index) {
        libres += physical.FreePageCount(Node(index));
        total  += physical.TotalPageCount(Node(index));
    }

    // La somme des noeuds doit egaler le total : une trame versee dans le
    // mauvais allocateur disparaitrait de ce compte sans autre symptome.
    KTEST_EXPECT_EQ(libres, physical.FreePageCount());
    KTEST_EXPECT_EQ(total, physical.TotalPageCount());

    // Un identifiant hors bornes ne doit rien compter, et surtout pas lire
    // au-dela du tableau.
    KTEST_EXPECT_EQ(physical.FreePageCount(NodeId{}), std::uint64_t{0});
    KTEST_EXPECT_EQ(physical.FreePageCount(Node(kernel::memory::MAX_NODES)),
                    std::uint64_t{0});
}

REGISTER_TEST(numa, allocation_placee_dans_le_noeud_demande, kernel::test::Phase::Pma, 65) {
    auto&       physical = kernel::memory::PhysicalMemory();
    const auto& numa     = kernel::memory::Numa();

    const std::uint64_t avant = physical.FreePageCount();

    for (std::size_t index = 0; index < numa.Count(); ++index) {
        PhysicalAllocationConstraints constraints{};
        constraints.numa = NumaConstraints{MemoryPolicy::Bind, Node(index)};

        const auto page = physical.AllocatePages(1, constraints);
        KTEST_ASSERT_TRUE(page.IsOk());

        // La trame doit venir du noeud demande, et non d'un voisin : c'est la
        // seule chose que Bind promette, et toute la raison de son existence.
        const auto node = numa.NodeOf(page.Value().Address());
        KTEST_ASSERT_TRUE(node.IsSome());
        KTEST_EXPECT_EQ(node.Unwrap().Value(), Node(index).Value());

        physical.FreePage(page.Value());
    }

    KTEST_EXPECT_EQ(physical.FreePageCount(), avant);
}

REGISTER_TEST(numa, la_liberation_retrouve_le_noeud, kernel::test::Phase::Pma, 66) {
    auto&       physical = kernel::memory::PhysicalMemory();
    const auto& numa     = kernel::memory::Numa();

    // Le noeud d'une trame n'est stocke nulle part : il se recalcule depuis
    // l'adresse. Si ce calcul se trompait, la trame reviendrait dans le mauvais
    // allocateur et le compte par noeud deriverait a chaque cycle.
    for (std::size_t index = 0; index < numa.Count(); ++index) {
        const std::uint64_t avant = physical.FreePageCount(Node(index));

        PhysicalAllocationConstraints constraints{};
        constraints.numa = NumaConstraints{MemoryPolicy::Bind, Node(index)};

        const auto page = physical.AllocatePages(1, constraints);
        KTEST_ASSERT_TRUE(page.IsOk());
        KTEST_EXPECT_EQ(physical.FreePageCount(Node(index)), avant - 1);

        physical.FreePage(page.Value());
        KTEST_EXPECT_EQ(physical.FreePageCount(Node(index)), avant);
    }
}

REGISTER_TEST(numa, entrelacement_repartit_les_allocations, kernel::test::Phase::Pma, 67) {
    auto&       physical = kernel::memory::PhysicalMemory();
    const auto& numa     = kernel::memory::Numa();

    if (!numa.IsDistributed()) {
        // Sur une machine a un seul noeud, entrelacer n'a rien a repartir. Le
        // test ne peut rien prouver : mieux vaut le dire que le faire passer.
        KTEST_EXPECT_TRUE(numa.Count() == 1);
        return;
    }

    constexpr std::size_t TIRAGES = 8;
    kernel::memory::PhysicalPage pages[TIRAGES];
    bool touche[kernel::memory::MAX_NODES] = {};

    const std::uint64_t avant = physical.FreePageCount();

    for (std::size_t index = 0; index < TIRAGES; ++index) {
        PhysicalAllocationConstraints constraints{};
        constraints.numa.policy = MemoryPolicy::Interleave;

        const auto page = physical.AllocatePages(1, constraints);
        KTEST_ASSERT_TRUE(page.IsOk());
        pages[index] = page.Value();

        const auto node = numa.NodeOf(page.Value().Address());
        KTEST_ASSERT_TRUE(node.IsSome());
        touche[node.Unwrap().Index()] = true;
    }

    // Huit tirages sur deux noeuds doivent en toucher au moins deux : un
    // compteur tournant qui ne tournerait pas les ramenerait tous au meme.
    std::size_t distincts = 0;
    for (std::size_t index = 0; index < numa.Count(); ++index) {
        distincts += touche[index] ? 1 : 0;
    }
    KTEST_EXPECT_GE(distincts, std::size_t{2});

    for (std::size_t index = 0; index < TIRAGES; ++index) {
        physical.FreePage(pages[index]);
    }
    KTEST_EXPECT_EQ(physical.FreePageCount(), avant);
}

REGISTER_TEST(numa, statistiques_local_et_distant, kernel::test::Phase::Pma, 68) {
    auto& physical = kernel::memory::PhysicalMemory();

    const std::uint64_t local_avant = physical.LocalAllocations();

    PhysicalAllocationConstraints constraints{};
    const auto page = physical.AllocatePages(1, constraints);
    KTEST_ASSERT_TRUE(page.IsOk());

    // Une allocation sans contrainte, sur une machine dont le noeud local a de
    // la memoire, doit etre servie localement. Sans ce compteur, une politique
    // qui ne ferait rien rendrait exactement les memes adresses valides.
    KTEST_EXPECT_GT(physical.LocalAllocations(), local_avant);

    physical.FreePage(page.Value());
}
