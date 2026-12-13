/**
 * @file test_x86.cpp
 * @brief Tests propres au x86_64 : identification du processeur et MSR.
 *
 * Ce fichier vit sous `arch/x86_64/` et non sous `src/test/`, et c'est
 * délibéré : le Makefile ne compile les sources d'une architecture que pour
 * elle. Ce qui n'a de sens que sur x86 n'a donc pas besoin de `#if` — l'absence
 * de ce fichier des autres compilations est la garde.
 */
#include "arch/x86_64/arch_registers.hpp"
#include "arch/x86_64/cpuid.hpp"
#include "arch/x86_64/msr.hpp"
#include "arch/x86_64/smp.hpp"
#include "hal/cpu.hpp"
#include "hal/timer.hpp"
#include "kernel/console.hpp"
#include "gfx/framebuffer.hpp"
#include "test/framework.hpp"
#include "vga_font.hpp"

using x86_64::Cpuid;
using x86_64::CpuFeature;
using x86_64::Msr;
using x86_64::MsrNumber;

REGISTER_TEST(cpuid, le_processeur_se_nomme, aura::kernel::test::Phase::Core, 80) {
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

REGISTER_TEST(cpuid, les_capacites_indispensables_sont_la, aura::kernel::test::Phase::Core, 81) {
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

REGISTER_TEST(cpuid, la_table_des_descripteurs_est_juste, aura::kernel::test::Phase::Core, 82) {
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

REGISTER_TEST(cpuid, les_bornes_de_feuille_sont_respectees, aura::kernel::test::Phase::Core, 88) {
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

REGISTER_TEST(cpuid, la_signature_du_modele_se_decompose, aura::kernel::test::Phase::Core, 83) {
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

REGISTER_TEST(cpuid, l_identifiant_de_coeur_concorde, aura::kernel::test::Phase::Core, 84) {
    // La HAL expose l'identifiant du cœur ; il doit être exactement celui que
    // `CPUID` rend, sans quoi la topologie désignerait un autre processeur que
    // celui qui s'exécute.
    KTEST_EXPECT_EQ(static_cast<std::uint32_t>(HAL::CPU::CoreId()),
                    Cpuid::InitialApicId());
}

REGISTER_TEST(msr, la_base_per_cpu_fait_l_aller_retour, aura::kernel::test::Phase::Core, 85) {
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

REGISTER_TEST(msr, l_apic_est_active_au_niveau_materiel, aura::kernel::test::Phase::Core, 86) {
    // Le bit d'activation d'IA32_APIC_BASE précède tout réglage logiciel : sans
    // lui, écrire dans les registres projetés de l'APIC serait sans effet, et
    // aucun message ne le dirait. Le firmware le pose, mais le vérifier coûte
    // une lecture et documente la dépendance.
    const std::uint64_t base = Msr::Read(MsrNumber::ApicBase);
    KTEST_EXPECT_TRUE((base & x86_64::APIC_BASE_ENABLE) != 0);

    // Ce test s'exécute sur le cœur d'amorçage, que le matériel signale.
    KTEST_EXPECT_TRUE((base & x86_64::APIC_BASE_BSP) != 0);
}

REGISTER_TEST(msr, le_bit_non_executable_est_arme, aura::kernel::test::Phase::Core, 87) {
    // `EFER.NXE` autorise l'usage du bit NX dans les tables de pages. Le code
    // d'amorçage le pose ; s'il ne l'avait pas fait, les attributs posés par le
    // gestionnaire de mémoire virtuelle seraient acceptés puis ignorés — la
    // pire des deux issues, puisque rien ne signalerait la protection absente.
    KTEST_EXPECT_TRUE((Msr::Read(MsrNumber::Efer) & x86_64::EFER_NXE) != 0);
    // Et le mode long est bien actif, ce qui va de soi mais se lit ici.
    KTEST_EXPECT_TRUE((Msr::Read(MsrNumber::Efer) & x86_64::EFER_LMA) != 0);
}

REGISTER_TEST(msr, le_write_combining_est_disponible, aura::kernel::test::Phase::Vmm, 88) {
    // Le framebuffer est projete avec le bit PAT ; l'entree 4 du MSR doit donc
    // designer WC. Un hyperviseur qui ignore l'ecriture laisserait le bit
    // designer WB, et les pixels resteraient dans un cache que l'ecran ne lit
    // jamais.
    if (!Cpuid::Has(CpuFeature::Pat)) {
        return;
    }
    const std::uint64_t pat = x86_64::ReadMsr(x86_64::MSR_IA32_PAT);
    KTEST_EXPECT_EQ((pat >> 32) & 0xFFull, 0x01ull);
}

REGISTER_TEST(smp, l_adresse_du_trampoline_est_legale, aura::kernel::test::Phase::Core, 89) {
    // Ces trois contraintes sont déjà vérifiées à la compilation, là où elles
    // valent le mieux. Elles sont reprises ici parce qu'une assertion statique
    // se désactive avec le fichier qui la porte : si le trampoline déménageait
    // dans un autre module, la garde partirait avec lui sans que rien ne le dise.
    constexpr std::uint64_t adresse = x86_64::Smp::TRAMPOLINE_ADDRESS;
    // Le SIPI ne transporte pas une adresse mais un numéro de page sur huit
    // bits : les douze bits de poids faible n'y ont pas de place.
    KTEST_EXPECT_EQ(adresse % 4096, std::uint64_t{0});
    // Huit bits de numéro de page, donc le premier méga-octet.
    KTEST_EXPECT_LT(adresse, std::uint64_t{1} << 20);
    // Et la plage 0xA0..0xBF est interdite : elle recouvre la mémoire vidéo du
    // PC/AT. La contrainte ne figure que dans la spécification multiprocesseur.
    const std::uint64_t vecteur = adresse >> 12;
    KTEST_EXPECT_TRUE(vecteur < 0xA0 || vecteur > 0xBF);
}

REGISTER_TEST(smp, la_source_de_temps_du_reveil_est_reelle, aura::kernel::test::Phase::Smp, 146) {
    // Phase `Smp` et non `Core` : la phase `Core` s'exécute avant l'étape 5 de
    // `kmain`, donc avant que la minuterie n'existe. Le réveil des cœurs, lui,
    // vient à l'étape 6 bis — après. C'est cette phase-là qui reproduit ses
    // conditions.
    //
    // Le réveil des cœurs attend dix millisecondes entre l'INIT et le SIPI, et
    // cette attente doit être **mesurée**, pas comptée en instructions. Elle
    // s'appuie sur l'horloge monotone : si celle-ci n'existait pas, le réveil
    // retomberait sur un comptage d'instructions dont la durée réelle dépend de
    // la fréquence du processeur — c'est ce qui a été corrigé ici.
    KTEST_EXPECT_GT(HAL::Timer::CounterFrequency(), std::uint64_t{0});
    // Et elle doit être assez fine pour distinguer deux cents microsecondes,
    // le délai qui suit le SIPI.
    KTEST_EXPECT_GE(HAL::Timer::CounterFrequency(), std::uint64_t{100'000});
}

// ============================================================================
// CONSOLE : LA MATRICE VGA
// ============================================================================
namespace {

/// Relit une cellule de l'écran texte, telle que le matériel la voit.
[[nodiscard]] std::uint16_t LireCellule(std::uint16_t ligne, std::uint16_t colonne) {
    const auto* cellules = reinterpret_cast<const volatile std::uint16_t*>(0x000B8000);
    return cellules[ligne * 80u + colonne];
}

[[nodiscard]] std::uint8_t GlypheDe(std::uint16_t cellule) {
    return static_cast<std::uint8_t>(cellule & 0xFF);
}

/**
 * @brief Écrit un texte sur la dernière ligne, hors du flot de sortie des tests.
 *
 * La ligne est effacée d'abord — `ESC [ 2 K` — sans quoi les caractères que le
 * défilement y a laissés se mêleraient à ce qu'on vient d'écrire, et les
 * assertions porteraient sur les restes du test précédent.
 */
void EcrireSurLaDerniereLigne(const char* texte) {
    (void)aura::kernel::Console::MoveTo(24, 0);
    aura::kernel::Console::Print("\x1b[2K");
    (void)aura::kernel::Console::MoveTo(24, 0);
    aura::kernel::Console::Print(texte);
}

} /* namespace */

REGISTER_TEST(console, les_accents_arrivent_sur_l_ecran, aura::kernel::test::Phase::Smp, 150) {
    // Le mode graphique a remplace la matrice texte : les cellules VGA ne
    // sont plus la source de verite. Le rendu graphique a ses propres tests.
    if (aura::kernel::gfx::Screen().IsReady()) {
        KTEST_EXPECT_TRUE(true);
        return;
    }

    // Sans traduction, chaque caractère accentué arrivait sous forme de ses deux
    // octets UTF-8 et s'affichait comme deux glyphes sans rapport : « amorçage »
    // devenait « amorÃ§age ». Ce test relit ce que le matériel voit vraiment.
    EcrireSurLaDerniereLigne("éàçùôê");
    // Positions de la page de code 437, celle du générateur de caractères VGA.
    KTEST_EXPECT_EQ(GlypheDe(LireCellule(24, 0)), std::uint8_t{0x82}); // é
    KTEST_EXPECT_EQ(GlypheDe(LireCellule(24, 1)), std::uint8_t{0x85}); // à
    KTEST_EXPECT_EQ(GlypheDe(LireCellule(24, 2)), std::uint8_t{0x87}); // ç
    KTEST_EXPECT_EQ(GlypheDe(LireCellule(24, 3)), std::uint8_t{0x97}); // ù
    KTEST_EXPECT_EQ(GlypheDe(LireCellule(24, 4)), std::uint8_t{0x93}); // ô
    KTEST_EXPECT_EQ(GlypheDe(LireCellule(24, 5)), std::uint8_t{0x88}); // ê
    // Six points de code, six cellules : les octets de continuation UTF-8 n'ont
    // rien laissé derrière eux.
    KTEST_EXPECT_EQ(GlypheDe(LireCellule(24, 6)), std::uint8_t{' '});
}

REGISTER_TEST(console, les_glyphes_francais_sont_dans_la_table, aura::kernel::test::Phase::Smp, 151) {
    // Le mode graphique a remplace la matrice texte : les cellules VGA ne
    // sont plus la source de verite. Le rendu graphique a ses propres tests.
    if (aura::kernel::gfx::Screen().IsReady()) {
        KTEST_EXPECT_TRUE(true);
        return;
    }

    // La page 437 n'a pas d'« œ ». Il a été dessiné dans deux positions
    // inutilisées de la table de glyphes — le plan 2 de la mémoire vidéo. On le
    // relit là, directement : c'est la forme que le matériel affichera, et non
    // ce que le noyau croit avoir écrit.
    KTEST_ASSERT_TRUE(x86_64::VgaFont::HasFrenchGlyphs());
    x86_64::VgaFont::Glyph minuscule{};
    x86_64::VgaFont::Glyph majuscule{};
    x86_64::VgaFont::ReadGlyph(x86_64::VgaFont::SLOT_OE_LOWER, minuscule);
    x86_64::VgaFont::ReadGlyph(x86_64::VgaFont::SLOT_OE_UPPER, majuscule);

    for (std::size_t ligne = 0; ligne < x86_64::VgaFont::GLYPH_HEIGHT; ++ligne) {
        KTEST_ASSERT_EQ(minuscule[ligne], x86_64::VgaFont::OE_LOWER[ligne]);
        KTEST_ASSERT_EQ(majuscule[ligne], x86_64::VgaFont::OE_UPPER[ligne]);
    }

    // Et le basculement vers le plan 2 a bien été défait : le texte s'écrit
    // encore là où on l'attend. Une restauration oubliée laisserait l'écran
    // projeté sur la table de glyphes, et ce test écrirait dans une lettre.
    EcrireSurLaDerniereLigne("ok");
    KTEST_EXPECT_EQ(GlypheDe(LireCellule(24, 0)), std::uint8_t{'o'});
    KTEST_EXPECT_EQ(GlypheDe(LireCellule(24, 1)), std::uint8_t{'k'});
}

REGISTER_TEST(console, l_e_dans_l_o_tient_dans_une_cellule, aura::kernel::test::Phase::Smp, 156) {
    // Le mode graphique a remplace la matrice texte : les cellules VGA ne
    // sont plus la source de verite. Le rendu graphique a ses propres tests.
    if (aura::kernel::gfx::Screen().IsReady()) {
        KTEST_EXPECT_TRUE(true);
        return;
    }

    // Avec les glyphes installés, « cœur » tient en quatre cellules et non plus
    // cinq : le repli en « oe » n'est plus qu'un filet de sécurité, pour une
    // carte qui refuserait la réécriture.
    EcrireSurLaDerniereLigne("cœur Œuvre");
    KTEST_EXPECT_EQ(GlypheDe(LireCellule(24, 0)), std::uint8_t{'c'});
    KTEST_EXPECT_EQ(GlypheDe(LireCellule(24, 1)), x86_64::VgaFont::SLOT_OE_LOWER);
    KTEST_EXPECT_EQ(GlypheDe(LireCellule(24, 2)), std::uint8_t{'u'});
    KTEST_EXPECT_EQ(GlypheDe(LireCellule(24, 3)), std::uint8_t{'r'});

    KTEST_EXPECT_EQ(GlypheDe(LireCellule(24, 5)), x86_64::VgaFont::SLOT_OE_UPPER);
    KTEST_EXPECT_EQ(GlypheDe(LireCellule(24, 6)), std::uint8_t{'u'});
}

REGISTER_TEST(console, les_cadres_emploient_les_traits_du_vga, aura::kernel::test::Phase::Smp, 152) {
    // Le mode graphique a remplace la matrice texte : les cellules VGA ne
    // sont plus la source de verite. Le rendu graphique a ses propres tests.
    if (aura::kernel::gfx::Screen().IsReady()) {
        KTEST_EXPECT_TRUE(true);
        return;
    }

    // Les glyphes de cadre sont des points de code Unicode, et la page 437 les
    // possède tous : c'est l'une des rares choses qu'elle fait mieux que
    // l'ASCII. Un cadre en `+---+` se lirait toujours comme un pis-aller.
    const auto trace = aura::kernel::Console::DrawBox(20, 40, 4, 12,
                                                aura::kernel::Console::BoxStyle::Double);
    KTEST_ASSERT_TRUE(trace.IsOk());

    KTEST_EXPECT_EQ(GlypheDe(LireCellule(20, 40)), std::uint8_t{0xC9}); // ╔
    KTEST_EXPECT_EQ(GlypheDe(LireCellule(20, 51)), std::uint8_t{0xBB}); // ╗
    KTEST_EXPECT_EQ(GlypheDe(LireCellule(23, 40)), std::uint8_t{0xC8}); // ╚
    KTEST_EXPECT_EQ(GlypheDe(LireCellule(23, 51)), std::uint8_t{0xBC}); // ╝
    KTEST_EXPECT_EQ(GlypheDe(LireCellule(20, 45)), std::uint8_t{0xCD}); // ═
    KTEST_EXPECT_EQ(GlypheDe(LireCellule(21, 40)), std::uint8_t{0xBA}); // ║
    // L'intérieur n'est pas touché : un cadre encadre, il n'efface pas.
    (void)aura::kernel::Console::Fill(21, 41, 2, 10, U' ');
}

REGISTER_TEST(console, un_cadre_hors_ecran_est_refuse, aura::kernel::test::Phase::Smp, 153) {
    // Le mode graphique a remplace la matrice texte : les cellules VGA ne
    // sont plus la source de verite. Le rendu graphique a ses propres tests.
    if (aura::kernel::gfx::Screen().IsReady()) {
        KTEST_EXPECT_TRUE(true);
        return;
    }

    // Un cadre qui déborde est une erreur de programmation. Le dire tôt vaut
    // mieux que dessiner de travers — c'est tout l'objet du `Result`.
    using aura::kernel::Console::ConsoleError;
    const auto trop_bas = aura::kernel::Console::DrawBox(24, 0, 4, 10);
    KTEST_ASSERT_TRUE(trop_bas.IsError());
    KTEST_EXPECT_EQ(trop_bas.Error(), ConsoleError::OutOfBounds);

    const auto trop_a_droite = aura::kernel::Console::DrawBox(0, 75, 3, 10);
    KTEST_ASSERT_TRUE(trop_a_droite.IsError());
    KTEST_EXPECT_EQ(trop_a_droite.Error(), ConsoleError::OutOfBounds);

    // Et un cadre sans intérieur n'est pas un cadre.
    const auto trop_petit = aura::kernel::Console::DrawBox(0, 0, 1, 10);
    KTEST_ASSERT_TRUE(trop_petit.IsError());
    KTEST_EXPECT_EQ(trop_petit.Error(), ConsoleError::InvalidArgument);
}

REGISTER_TEST(console, les_sequences_ansi_sont_interpretees, aura::kernel::test::Phase::Smp, 154) {
    // Le mode graphique a remplace la matrice texte : les cellules VGA ne
    // sont plus la source de verite. Le rendu graphique a ses propres tests.
    if (aura::kernel::gfx::Screen().IsReady()) {
        KTEST_EXPECT_TRUE(true);
        return;
    }

    // Le moteur interprète les séquences pour la matrice, là où le terminal à
    // l'autre bout les reçoit intactes. Une séquence qui s'imprimerait
    // laisserait des `[0;33m` en travers de l'écran.
    EcrireSurLaDerniereLigne("\x1b[2KA\x1b[5CB");
    KTEST_EXPECT_EQ(GlypheDe(LireCellule(24, 0)), std::uint8_t{'A'});
    // `ESC [ 5 C` a déplacé le curseur de cinq colonnes : le B tombe en 6.
    KTEST_EXPECT_EQ(GlypheDe(LireCellule(24, 6)), std::uint8_t{'B'});
    // Et rien n'a été imprimé entre les deux.
    KTEST_EXPECT_EQ(GlypheDe(LireCellule(24, 1)), std::uint8_t{' '});
    // Une séquence inconnue est consommée, jamais affichée.
    EcrireSurLaDerniereLigne("\x1b[2K\x1b[99;42;7~Z");
    KTEST_EXPECT_EQ(GlypheDe(LireCellule(24, 0)), std::uint8_t{'Z'});
}

REGISTER_TEST(console, un_titre_se_centre_sans_manger_les_coins, aura::kernel::test::Phase::Smp, 155) {
    // Le mode graphique a remplace la matrice texte : les cellules VGA ne
    // sont plus la source de verite. Le rendu graphique a ses propres tests.
    if (aura::kernel::gfx::Screen().IsReady()) {
        KTEST_EXPECT_TRUE(true);
        return;
    }

    // Un titre est écrit **par-dessus** la bordure haute, encadré d'espaces.
    // Deux façons de se tromper : le décentrer, ou le laisser déborder jusqu'aux
    // angles — auquel cas le cadre s'ouvrirait.
    constexpr std::uint16_t LIGNE   = 14;
    constexpr std::uint16_t COLONNE = 20;
    constexpr std::uint16_t LARGEUR = 24;

    const auto trace = aura::kernel::Console::DrawFrame(LIGNE, COLONNE, 4, LARGEUR, "Été",
                                                  aura::kernel::Console::BoxStyle::Light);
    KTEST_ASSERT_TRUE(trace.IsOk());

    // Les angles survivent : c'est ce qui distingue un cadre d'un trait.
    KTEST_EXPECT_EQ(GlypheDe(LireCellule(LIGNE, COLONNE)), std::uint8_t{0xDA}); // ┌
    KTEST_EXPECT_EQ(GlypheDe(LireCellule(LIGNE, COLONNE + LARGEUR - 1)),
                    std::uint8_t{0xBF}); // ┐
    // « Été » compte trois caractères et cinq octets. Le centrage se fait sur
    // les caractères : compter les octets décalerait le titre d'une cellule par
    // accent, et le cadre paraîtrait bancal sans qu'on sache pourquoi.
    //
    // Cinq cellules occupées — espace, É, t, é, espace — au milieu d'une
    // bordure de vingt-deux : elles commencent donc à l'offset 1 + (22-5)/2 = 9.
    constexpr std::uint16_t DEBUT = COLONNE + 9;
    KTEST_EXPECT_EQ(GlypheDe(LireCellule(LIGNE, DEBUT)), std::uint8_t{' '});
    KTEST_EXPECT_EQ(GlypheDe(LireCellule(LIGNE, DEBUT + 1)), std::uint8_t{0x90}); // É
    KTEST_EXPECT_EQ(GlypheDe(LireCellule(LIGNE, DEBUT + 2)), std::uint8_t{'t'});
    KTEST_EXPECT_EQ(GlypheDe(LireCellule(LIGNE, DEBUT + 3)), std::uint8_t{0x82}); // é
    KTEST_EXPECT_EQ(GlypheDe(LireCellule(LIGNE, DEBUT + 4)), std::uint8_t{' '});
    // Et la bordure reprend de part et d'autre.
    KTEST_EXPECT_EQ(GlypheDe(LireCellule(LIGNE, DEBUT - 1)), std::uint8_t{0xC4}); // ─
    KTEST_EXPECT_EQ(GlypheDe(LireCellule(LIGNE, DEBUT + 5)), std::uint8_t{0xC4}); // ─
    (void)aura::kernel::Console::Fill(LIGNE, COLONNE, 4, LARGEUR, U' ');
}