/**
 * @file test_x86.cpp
 * @brief Tests propres au x86_64 : identification du processeur et MSR.
 *
 * Ce fichier vit sous `arch/x86_64/` et non sous `src/test/`, et c'est
 * délibéré : le Makefile ne compile les sources d'une architecture que pour
 * elle. Ce qui n'a de sens que sur x86 n'a donc pas besoin de `#if` — l'absence
 * de ce fichier des autres compilations est la garde.
 */

#include "arch/x86_64/cpuid.hpp"
#include "arch/x86_64/msr.hpp"
#include "hal/cpu.hpp"
#include "test/framework.hpp"

using x86_64::Cpuid;
using x86_64::CpuFeature;
using x86_64::Msr;
using x86_64::MsrNumber;

REGISTER_TEST(cpuid, le_processeur_se_nomme, kernel::test::Phase::Core, 80) {
    // La feuille 0 existe sur tout processeur depuis le 486 : si elle ne rend
    // rien d'exploitable, c'est l'instruction elle-même qui a mal été écrite.
    KTEST_ASSERT_GE(Cpuid::MaxLeaf(), std::uint32_t{1});

    char vendor[13] = {};
    Cpuid::VendorId(vendor);

    // Douze caractères imprimables, quels qu'ils soient : "GenuineIntel",
    // "AuthenticAMD", ou "TCGTCGTCGTCG" sous l'émulation de QEMU.
    for (int index = 0; index < 12; ++index) {
        KTEST_ASSERT_GE(vendor[index], ' ');
        KTEST_ASSERT_LE(vendor[index], '~');
    }
    KTEST_EXPECT_EQ(vendor[12], '\0');
}

REGISTER_TEST(cpuid, les_capacites_indispensables_sont_la, kernel::test::Phase::Core, 81) {
    // Un processeur 64 bits qui n'aurait ni compteur d'horodatage, ni registres
    // spécifiques au modèle, ni APIC local n'existe pas : ces trois capacités
    // sont antérieures au mode long. Les voir absentes signifierait que la
    // description des bits est fausse, pas que le matériel est exotique.
    KTEST_EXPECT_TRUE(Cpuid::Has(CpuFeature::Tsc));
    KTEST_EXPECT_TRUE(Cpuid::Has(CpuFeature::Msr));
    KTEST_EXPECT_TRUE(Cpuid::Has(CpuFeature::Apic));

    // Le bit « non exécutable » est plus qu'attendu : l'espace d'adressage du
    // noyau s'en sert pour interdire l'exécution de ses données.
    KTEST_EXPECT_TRUE(Cpuid::Has(CpuFeature::Nx));
}

REGISTER_TEST(cpuid, la_table_des_descripteurs_est_juste, kernel::test::Phase::Core, 82) {
    // Chaque capacité est décrite par un triplet feuille / registre / bit, écrit
    // à la main d'après la documentation d'Intel. C'est exactement le genre de
    // table où une coquille passe inaperçue : le noyau croirait simplement le
    // matériel dépourvu d'une capacité qu'il possède, et emprunterait un chemin
    // plus lent sans que rien ne le signale.
    //
    // On confronte donc `Has` à une lecture directe, écrite ici indépendamment.
    KTEST_EXPECT_EQ(Cpuid::Has(CpuFeature::Sse42),
                    ((Cpuid::Query(1).ecx >> 20) & 1u) != 0);
    KTEST_EXPECT_EQ(Cpuid::Has(CpuFeature::Monitor),
                    ((Cpuid::Query(1).ecx >> 3) & 1u) != 0);
    KTEST_EXPECT_EQ(Cpuid::Has(CpuFeature::Tsc),
                    ((Cpuid::Query(1).edx >> 4) & 1u) != 0);
    KTEST_EXPECT_EQ(Cpuid::Has(CpuFeature::Nx),
                    ((Cpuid::Query(0x8000'0001).edx >> 20) & 1u) != 0);
    KTEST_EXPECT_EQ(Cpuid::Has(CpuFeature::InvariantTsc),
                    ((Cpuid::Query(0x8000'0007).edx >> 8) & 1u) != 0);
}

REGISTER_TEST(cpuid, les_bornes_de_feuille_sont_respectees, kernel::test::Phase::Core, 88) {
    // Interroger une feuille au-delà de ce que le processeur reconnaît n'a pas
    // de réponse normalisée : Intel rend le contenu de la plus haute feuille
    // valide, AMD et QEMU rendent des zéros. Un `Has` naïf lirait donc, sur du
    // matériel Intel, des bits parfaitement crédibles et sans aucun rapport.
    //
    // `Has` borne avant de lire. Le vérifier directement demanderait une
    // capacité fictive ; on vérifie donc que les deux bornes existent et se
    // tiennent, ce qui est la condition de cette protection.
    KTEST_ASSERT_GE(Cpuid::MaxLeaf(), std::uint32_t{1});
    KTEST_ASSERT_GE(Cpuid::MaxExtendedLeaf(), std::uint32_t{0x8000'0001});

    // Et la lecture hors bornes ne doit en aucun cas fauter : quelle que soit la
    // valeur rendue, l'instruction se termine.
    const auto au_dela = Cpuid::Query(Cpuid::MaxLeaf() + 0x1000);
    (void)au_dela;
}

REGISTER_TEST(cpuid, la_signature_du_modele_se_decompose, kernel::test::Phase::Core, 83) {
    const auto signature = Cpuid::ModelSignature();

    // Famille et modèle sont scindés en un champ de base et une extension, et
    // les deux ne se recomposent pas de la même façon — l'une s'ajoute, l'autre
    // se concatène. Une recomposition fausse donne presque toujours zéro ou une
    // valeur aberrante.
    KTEST_EXPECT_GT(signature.family, std::uint32_t{0});
    KTEST_EXPECT_LE(signature.family, std::uint32_t{0xFF + 0xF});
    KTEST_EXPECT_LE(signature.model, std::uint32_t{0xFF});
    KTEST_EXPECT_LE(signature.stepping, std::uint32_t{0xF});
}

REGISTER_TEST(cpuid, l_identifiant_de_coeur_concorde, kernel::test::Phase::Core, 84) {
    // La HAL expose l'identifiant du cœur ; il doit être exactement celui que
    // `CPUID` rend, sans quoi la topologie désignerait un autre processeur que
    // celui qui s'exécute.
    KTEST_EXPECT_EQ(static_cast<std::uint32_t>(HAL::CPU::CoreId()),
                    Cpuid::InitialApicId());
}

REGISTER_TEST(msr, la_base_per_cpu_fait_l_aller_retour, kernel::test::Phase::Core, 85) {
    // GS_BASE porte l'état par cœur du noyau : c'est le seul MSR qu'on puisse
    // écrire sans conséquence, à condition de le remettre.
    const std::uint64_t original = Msr::Read(MsrNumber::GsBase);

    constexpr std::uint64_t MOTIF = 0xFFFF'8000'1234'5678ull;

    // Une adresse canonique : les bits 63..48 doivent recopier le bit 47, faute
    // de quoi `wrmsr` lève une faute de protection générale. C'est la contrainte
    // qui rend ce test moins anodin qu'il n'y paraît.
    Msr::Write(MsrNumber::GsBase, MOTIF);
    KTEST_EXPECT_EQ(Msr::Read(MsrNumber::GsBase), MOTIF);

    Msr::Write(MsrNumber::GsBase, original);
    KTEST_ASSERT_EQ(Msr::Read(MsrNumber::GsBase), original);
}

REGISTER_TEST(msr, l_apic_est_active_au_niveau_materiel, kernel::test::Phase::Core, 86) {
    // Le bit d'activation d'IA32_APIC_BASE précède tout réglage logiciel : sans
    // lui, écrire dans les registres projetés de l'APIC serait sans effet, et
    // aucun message ne le dirait. Le firmware le pose, mais le vérifier coûte
    // une lecture et documente la dépendance.
    const std::uint64_t base = Msr::Read(MsrNumber::ApicBase);

    KTEST_EXPECT_TRUE((base & x86_64::APIC_BASE_ENABLE) != 0);

    // Ce test s'exécute sur le cœur d'amorçage, que le matériel signale.
    KTEST_EXPECT_TRUE((base & x86_64::APIC_BASE_BSP) != 0);
}

REGISTER_TEST(msr, le_bit_non_executable_est_arme, kernel::test::Phase::Core, 87) {
    // `EFER.NXE` autorise l'usage du bit NX dans les tables de pages. Le code
    // d'amorçage le pose ; s'il ne l'avait pas fait, les attributs posés par le
    // gestionnaire de mémoire virtuelle seraient acceptés puis ignorés — la
    // pire des deux issues, puisque rien ne signalerait la protection absente.
    KTEST_EXPECT_TRUE((Msr::Read(MsrNumber::Efer) & x86_64::EFER_NXE) != 0);

    // Et le mode long est bien actif, ce qui va de soi mais se lit ici.
    KTEST_EXPECT_TRUE((Msr::Read(MsrNumber::Efer) & x86_64::EFER_LMA) != 0);
}
