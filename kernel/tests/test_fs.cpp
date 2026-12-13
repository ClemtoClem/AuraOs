/**
 * @brief Tests du système de fichiers virtuel et du tmpfs.
 *
 * Les tests de chemins ne dépendent de rien et s'exécutent en phase Core ; le
 * reste exige le tmpfs monté, donc le tas et le gestionnaire physique.
 */

#include "fs/init.hpp"
#include "fs/path.hpp"
#include "fs/tmpfs.hpp"
#include "fs/vfs.hpp"
#include "memory/vmm/kernel_space.hpp"
#include "test/framework.hpp"

namespace {

using aura::kernel::fs::FsError;
using aura::kernel::fs::NodeKind;
using aura::kernel::fs::NormalisedPath;
using aura::kernel::fs::OpenMode;
using aura::kernel::fs::PathView;
using aura::kernel::lib::StringView;

namespace Page = aura::kernel::memory::Page;

aura::kernel::fs::Vfs& Vfs() { return aura::kernel::fs::VirtualFileSystem(); }

/// Chemin normalisé, ou l'erreur telle quelle.
NormalisedPath Normaliser(const char* texte) {
    NormalisedPath resultat;
    (void)aura::kernel::fs::Normalise(PathView{texte}, resultat);
    return resultat;
}

} /* namespace */

// ============================================================================
// CHEMINS — aucune dépendance
// ============================================================================

REGISTER_TEST(path, decoupage, aura::kernel::test::Phase::Core, 80) {
    KTEST_EXPECT_TRUE(PathView{"/a/b/c"}.IsAbsolute());
    KTEST_EXPECT_FALSE(PathView{"a/b"}.IsAbsolute());
    KTEST_EXPECT_TRUE(PathView{""}.IsEmpty());

    // Les séparateurs répétés et les composants vides ne comptent pas.
    KTEST_EXPECT_EQ(PathView{"/a//b///c/"}.ComponentCount(), std::size_t{3});
    KTEST_EXPECT_EQ(PathView{"/"}.ComponentCount(), std::size_t{0});

    // « . » désigne le répertoire courant : le traverser ne mène nulle part.
    KTEST_EXPECT_EQ(PathView{"/a/./b/."}.ComponentCount(), std::size_t{2});

    KTEST_EXPECT_TRUE(PathView{"/etc/config"}.Name() == StringView{"config"});
    KTEST_EXPECT_TRUE(PathView{"/"}.Name().IsEmpty());
}

REGISTER_TEST(path, normalisation, aura::kernel::test::Phase::Core, 81) {
    const NormalisedPath simple = Normaliser("/tmp/a/b");
    KTEST_ASSERT_EQ(simple.Count(), std::size_t{3});
    KTEST_EXPECT_TRUE(simple[0] == StringView{"tmp"});
    KTEST_EXPECT_TRUE(simple[2] == StringView{"b"});
    KTEST_EXPECT_TRUE(simple.Name() == StringView{"b"});

    const NormalisedPath parent = simple.Parent();
    KTEST_EXPECT_EQ(parent.Count(), std::size_t{2});
    KTEST_EXPECT_TRUE(parent.Name() == StringView{"a"});

    // « .. » remonte d'un cran.
    const NormalisedPath remonte = Normaliser("/a/b/../c");
    KTEST_ASSERT_EQ(remonte.Count(), std::size_t{2});
    KTEST_EXPECT_TRUE(remonte[1] == StringView{"c"});
}

REGISTER_TEST(path, on_ne_sort_pas_de_la_racine, aura::kernel::test::Phase::Core, 82) {
    // C'est la règle qui ferme l'évasion par chemin fabriqué : sans elle,
    // « /../../etc » désignerait quelque chose hors du montage.
    const NormalisedPath evasion = Normaliser("/../../../etc");
    KTEST_ASSERT_EQ(evasion.Count(), std::size_t{1});
    KTEST_EXPECT_TRUE(evasion[0] == StringView{"etc"});

    KTEST_EXPECT_EQ(Normaliser("/..").Count(), std::size_t{0});
    KTEST_EXPECT_EQ(Normaliser("/a/..").Count(), std::size_t{0});
}

REGISTER_TEST(path, bornes_respectees, aura::kernel::test::Phase::Core, 83) {
    NormalisedPath resultat;

    // Un chemin plus profond que MAX_DEPTH est refusé, jamais tronqué : une
    // troncature silencieuse désignerait un autre fichier que celui demandé.
    const auto trop_profond = aura::kernel::fs::Normalise(
        PathView{"/1/2/3/4/5/6/7/8/9/10/11/12/13/14/15/16/17"}, resultat);
    KTEST_ASSERT_TRUE(trop_profond.IsError());
    KTEST_EXPECT_EQ(trop_profond.Error(), FsError::InvalidPath);

    // Un composant trop long l'est aussi.
    const char* long_nom =
        "/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
    const auto trop_long = aura::kernel::fs::Normalise(PathView{long_nom}, resultat);
    KTEST_ASSERT_TRUE(trop_long.IsError());
    KTEST_EXPECT_EQ(trop_long.Error(), FsError::InvalidPath);
}

// ============================================================================
// VFS ET TMPFS
// ============================================================================

REGISTER_TEST(vfs, racine_montee, aura::kernel::test::Phase::Late, 60) {
    KTEST_ASSERT_TRUE(Vfs().IsReady());
    // « / » en tmpfs, et « /dev » en devfs depuis le modèle de périphériques.
    KTEST_EXPECT_EQ(Vfs().MountCount(), std::size_t{2});

    const auto racine = Vfs().Stat("/");
    KTEST_ASSERT_TRUE(racine.IsOk());
    KTEST_EXPECT_EQ(racine.Value().kind, NodeKind::Directory);

    // Un chemin inexistant doit être refusé, non fabriqué à la volée.
    KTEST_EXPECT_TRUE(Vfs().Stat("/inexistant").IsError());
    KTEST_EXPECT_EQ(Vfs().Stat("/inexistant").Error(), FsError::NotFound);
}

REGISTER_TEST(vfs, creation_et_lecture, aura::kernel::test::Phase::Late, 61) {
    auto fichier = Vfs().Create("/essai.txt", OpenMode::ReadWrite);
    KTEST_ASSERT_TRUE(fichier.IsOk());

    const char message[] = "AuraOS écrit dans un fichier.";
    const auto ecrit = fichier.Value().Write(message, sizeof(message));
    KTEST_ASSERT_TRUE(ecrit.IsOk());
    KTEST_EXPECT_EQ(ecrit.Value(), std::uint64_t{sizeof(message)});

    // La taille suit l’écriture, et le fichier est visible par le chemin.
    const auto stat = Vfs().Stat("/essai.txt");
    KTEST_ASSERT_TRUE(stat.IsOk());
    KTEST_EXPECT_EQ(stat.Value().size, std::uint64_t{sizeof(message)});
    KTEST_EXPECT_EQ(stat.Value().kind, NodeKind::File);

    // Relu par une seconde ouverture : c'est bien le contenu qui persiste, et
    // non l’état du descripteur.
    auto relecture = Vfs().Open("/essai.txt", OpenMode::Read);
    KTEST_ASSERT_TRUE(relecture.IsOk());

    char tampon[64] = {};
    const auto lu = relecture.Value().Read(tampon, sizeof(tampon));
    KTEST_ASSERT_TRUE(lu.IsOk());
    KTEST_EXPECT_EQ(lu.Value(), std::uint64_t{sizeof(message)});
    KTEST_EXPECT_TRUE(StringView{tampon} == StringView{message});

    // Lire au-delà de la fin rend zéro, et non une erreur : l'appelant apprend
    // ainsi qu'il a atteint le bout.
    const auto apres = relecture.Value().Read(tampon, sizeof(tampon));
    KTEST_ASSERT_TRUE(apres.IsOk());
    KTEST_EXPECT_EQ(apres.Value(), std::uint64_t{0});

    KTEST_ASSERT_TRUE(Vfs().Remove("/essai.txt").IsOk());
    KTEST_EXPECT_TRUE(Vfs().Stat("/essai.txt").IsError());
}

REGISTER_TEST(vfs, repertoires, aura::kernel::test::Phase::Late, 62) {
    KTEST_ASSERT_TRUE(Vfs().MakeDirectory("/dossier").IsOk());
    KTEST_ASSERT_TRUE(Vfs().MakeDirectory("/dossier/sous").IsOk());

    // Un second appel au même endroit doit échouer, non écraser.
    const auto encore = Vfs().MakeDirectory("/dossier");
    KTEST_ASSERT_TRUE(encore.IsError());
    KTEST_EXPECT_EQ(encore.Error(), FsError::AlreadyExists);

    auto fichier = Vfs().Create("/dossier/note", OpenMode::Write);
    KTEST_ASSERT_TRUE(fichier.IsOk());
    KTEST_ASSERT_TRUE(fichier.Value().Write("x", 1).IsOk());
    fichier.Value().Close();

    // Le parcours doit rendre les deux entrées, puis s’arrêter.
    std::size_t vues = 0;
    for (std::size_t index = 0; index < 8; ++index) {
        const auto entree = Vfs().ReadDirectory("/dossier", index);
        KTEST_ASSERT_TRUE(entree.IsOk());
        if (entree.Value().IsNone()) {
            break;
        }
        ++vues;
    }
    KTEST_EXPECT_EQ(vues, std::size_t{2});

    // Un répertoire non vide ne s'efface pas : la règle protège les fichiers
    // qu'il contient d'une disparition silencieuse.
    const auto refus = Vfs().Remove("/dossier");
    KTEST_ASSERT_TRUE(refus.IsError());
    KTEST_EXPECT_EQ(refus.Error(), FsError::NotEmpty);

    KTEST_ASSERT_TRUE(Vfs().Remove("/dossier/note").IsOk());
    KTEST_ASSERT_TRUE(Vfs().Remove("/dossier/sous").IsOk());
    KTEST_ASSERT_TRUE(Vfs().Remove("/dossier").IsOk());
    KTEST_EXPECT_TRUE(Vfs().Stat("/dossier").IsError());
}

REGISTER_TEST(vfs, un_fichier_ouvert_survit_a_sa_suppression, aura::kernel::test::Phase::Late, 63) {
    auto fichier = Vfs().Create("/ephemere", OpenMode::ReadWrite);
    KTEST_ASSERT_TRUE(fichier.IsOk());
    KTEST_ASSERT_TRUE(fichier.Value().Write("donnee", 6).IsOk());

    KTEST_ASSERT_TRUE(Vfs().Remove("/ephemere").IsOk());
    // Le nom a disparu...
    KTEST_EXPECT_TRUE(Vfs().Stat("/ephemere").IsError());

    // ...mais le contenu reste lisible tant que quelqu'un tient le fichier
    // ouvert. C'est ce que le compteur de références de l'inode garantit, et
    // c'est le comportement attendu de tout système Unix.
    fichier.Value().Seek(0);
    char tampon[8] = {};
    const auto lu = fichier.Value().Read(tampon, 6);
    KTEST_ASSERT_TRUE(lu.IsOk());
    KTEST_EXPECT_EQ(lu.Value(), std::uint64_t{6});
    KTEST_EXPECT_TRUE((StringView{tampon, 6} == StringView{"donnee"}));

    fichier.Value().Close();
}

REGISTER_TEST(tmpfs, le_quota_est_respecte, aura::kernel::test::Phase::Late, 64) {
    auto& frames = aura::kernel::memory::PhysicalMemory();

    // Un tmpfs à soi, avec un quota minuscule : le tmpfs racine est bien trop
    // grand pour qu'on puisse l’épuiser sans mettre la machine en péril.
    aura::kernel::fs::Tmpfs petit(frames, 4);
    KTEST_ASSERT_TRUE(petit.IsReady());
    KTEST_EXPECT_EQ(petit.PageQuota(), std::uint64_t{4});
    KTEST_EXPECT_EQ(petit.UsedPages(), std::uint64_t{0});

    const auto cree = petit.Root().Create(StringView{"gros"}, NodeKind::File);
    KTEST_ASSERT_TRUE(cree.IsOk());

    // Quatre pages passent...
    char page[4096] = {};
    for (int index = 0; index < 4; ++index) {
        const auto ecrit = cree.Value()->Write(
            static_cast<std::uint64_t>(index) * sizeof(page), page, sizeof(page));
        KTEST_ASSERT_TRUE(ecrit.IsOk());
    }
    KTEST_EXPECT_EQ(petit.UsedPages(), std::uint64_t{4});

    // ...la cinquième est refusée. Sans ce plafond, une seule copie épuiserait
    // la RAM, et la machine dysfonctionnerait sur une allocation sans rapport.
    const auto trop = cree.Value()->Write(4 * sizeof(page), page, sizeof(page));
    KTEST_ASSERT_TRUE(trop.IsError());
    KTEST_EXPECT_EQ(trop.Error(), FsError::NoSpace);

    // Tronquer rend réellement les trames.
    KTEST_ASSERT_TRUE(cree.Value()->Truncate(0).IsOk());
    KTEST_EXPECT_EQ(petit.UsedPages(), std::uint64_t{0});
}

REGISTER_TEST(tmpfs, aucune_trame_perdue, aura::kernel::test::Phase::Late, 65) {
    auto& frames = aura::kernel::memory::PhysicalMemory();
    const std::uint64_t avant = frames.FreePageCount();

    {
        aura::kernel::fs::Tmpfs local(frames, 8);
        KTEST_ASSERT_TRUE(local.IsReady());

        const auto dossier = local.Root().Create(StringView{"d"}, NodeKind::Directory);
        KTEST_ASSERT_TRUE(dossier.IsOk());
        const auto fichier = dossier.Value()->Create(StringView{"f"}, NodeKind::File);
        KTEST_ASSERT_TRUE(fichier.IsOk());

        char donnees[3000] = {};
        KTEST_ASSERT_TRUE(fichier.Value()->Write(0, donnees, sizeof(donnees)).IsOk());
        KTEST_EXPECT_GT(local.UsedPages(), std::uint64_t{0});
    }

    // La destruction du pilote emporte ses nœuds et rend ses trames — y
    // compris celles d'un fichier que personne n'a pris soin d'effacer.
    KTEST_EXPECT_EQ(frames.FreePageCount(), avant);
}

// ============================================================================
// LIENS SYMBOLIQUES
// ============================================================================

REGISTER_TEST(symlink, resolution_transparente, aura::kernel::test::Phase::Late, 67) {
    auto cible = Vfs().Create("/vrai_nom", OpenMode::ReadWrite);
    KTEST_ASSERT_TRUE(cible.IsOk());
    KTEST_ASSERT_TRUE(cible.Value().Write("contenu", 7).IsOk());
    cible.Value().Close();

    KTEST_ASSERT_TRUE(Vfs().MakeSymlink("/joli_nom", "/vrai_nom").IsOk());

    // Ouvrir par le lien doit ouvrir la cible : c'est toute la raison d'être
    // d'un lien, et c'est ce qui permettra à /dev/disk0 de désigner un nœud
    // dont le nom brut est illisible.
    auto par_lien = Vfs().Open("/joli_nom", OpenMode::Read);
    KTEST_ASSERT_TRUE(par_lien.IsOk());

    char tampon[16] = {};
    const auto lu = par_lien.Value().Read(tampon, 7);
    KTEST_ASSERT_TRUE(lu.IsOk());
    KTEST_EXPECT_TRUE((StringView{tampon, 7} == StringView{"contenu"}));
    par_lien.Value().Close();

    // Stat suit le lien ; lstat rend le lien lui-même. La distinction n'est pas
    // cosmétique : c'est elle qui dit à un outil qu'il regarde un alias.
    const auto suivi = Vfs().Stat("/joli_nom");
    KTEST_ASSERT_TRUE(suivi.IsOk());
    KTEST_EXPECT_EQ(suivi.Value().kind, NodeKind::File);

    const auto brut = Vfs().Stat("/joli_nom", false);
    KTEST_ASSERT_TRUE(brut.IsOk());
    KTEST_EXPECT_EQ(brut.Value().kind, NodeKind::SymLink);

    const auto texte = Vfs().ReadSymlink("/joli_nom");
    KTEST_ASSERT_TRUE(texte.IsOk());
    KTEST_EXPECT_TRUE(texte.Value() == StringView{"/vrai_nom"});

    KTEST_ASSERT_TRUE(Vfs().Remove("/joli_nom").IsOk());
    KTEST_ASSERT_TRUE(Vfs().Remove("/vrai_nom").IsOk());
}

REGISTER_TEST(symlink, effacer_le_lien_epargne_la_cible, aura::kernel::test::Phase::Late, 68) {
    auto cible = Vfs().Create("/precieux", OpenMode::Write);
    KTEST_ASSERT_TRUE(cible.IsOk());
    cible.Value().Close();

    KTEST_ASSERT_TRUE(Vfs().MakeSymlink("/alias", "/precieux").IsOk());
    KTEST_ASSERT_TRUE(Vfs().Remove("/alias").IsOk());

    // Le lien a disparu, la cible non. Si Remove suivait le lien final,
    // « effacer /dev/disk0 » effacerait le disque.
    KTEST_EXPECT_TRUE(Vfs().Stat("/alias").IsError());
    KTEST_ASSERT_TRUE(Vfs().Stat("/precieux").IsOk());

    KTEST_ASSERT_TRUE(Vfs().Remove("/precieux").IsOk());
}

REGISTER_TEST(symlink, traversee_de_repertoire, aura::kernel::test::Phase::Late, 69) {
    KTEST_ASSERT_TRUE(Vfs().MakeDirectory("/reel").IsOk());
    auto fichier = Vfs().Create("/reel/donnee", OpenMode::Write);
    KTEST_ASSERT_TRUE(fichier.IsOk());
    KTEST_ASSERT_TRUE(fichier.Value().Write("ok", 2).IsOk());
    fichier.Value().Close();

    // Un lien au milieu d'un chemin doit être traversé, pas seulement à la fin.
    KTEST_ASSERT_TRUE(Vfs().MakeSymlink("/raccourci", "/reel").IsOk());
    const auto a_travers = Vfs().Stat("/raccourci/donnee");
    KTEST_ASSERT_TRUE(a_travers.IsOk());
    KTEST_EXPECT_EQ(a_travers.Value().size, std::uint64_t{2});

    // Une cible relative se résout depuis le répertoire qui contient le lien.
    KTEST_ASSERT_TRUE(Vfs().MakeSymlink("/reel/voisin", "donnee").IsOk());
    const auto relatif = Vfs().Stat("/reel/voisin");
    KTEST_ASSERT_TRUE(relatif.IsOk());
    KTEST_EXPECT_EQ(relatif.Value().size, std::uint64_t{2});

    KTEST_ASSERT_TRUE(Vfs().Remove("/reel/voisin").IsOk());
    KTEST_ASSERT_TRUE(Vfs().Remove("/raccourci").IsOk());
    KTEST_ASSERT_TRUE(Vfs().Remove("/reel/donnee").IsOk());
    KTEST_ASSERT_TRUE(Vfs().Remove("/reel").IsOk());
}

REGISTER_TEST(symlink, la_boucle_est_bornee, aura::kernel::test::Phase::Late, 70) {
    // Deux liens qui se désignent l'un l'autre : sans plafond, la résolution
    // tournerait indéfiniment dans le noyau, verrou tenu. C'est la première
    // chose qu'un lien symbolique rend possible, et elle doit être fermée.
    KTEST_ASSERT_TRUE(Vfs().MakeSymlink("/boucle_a", "/boucle_b").IsOk());
    KTEST_ASSERT_TRUE(Vfs().MakeSymlink("/boucle_b", "/boucle_a").IsOk());

    const auto perdu = Vfs().Stat("/boucle_a");
    KTEST_ASSERT_TRUE(perdu.IsError());
    KTEST_EXPECT_EQ(perdu.Error(), FsError::InvalidPath);

    // Un lien qui se désigne lui-même aussi.
    KTEST_ASSERT_TRUE(Vfs().MakeSymlink("/moi_meme", "/moi_meme").IsOk());
    KTEST_EXPECT_TRUE(Vfs().Stat("/moi_meme").IsError());

    // Un lien vers rien du tout n'est pas une erreur à la création : la cible
    // n'a pas à exister. C'est à la traversée qu'il échoue.
    KTEST_ASSERT_TRUE(Vfs().MakeSymlink("/casse", "/nulle_part").IsOk());
    const auto casse = Vfs().Stat("/casse");
    KTEST_ASSERT_TRUE(casse.IsError());
    KTEST_EXPECT_EQ(casse.Error(), FsError::NotFound);
    // Mais le lien lui-même reste visible et effaçable.
    KTEST_EXPECT_TRUE(Vfs().Stat("/casse", false).IsOk());

    KTEST_ASSERT_TRUE(Vfs().Remove("/casse").IsOk());
    KTEST_ASSERT_TRUE(Vfs().Remove("/moi_meme").IsOk());
    KTEST_ASSERT_TRUE(Vfs().Remove("/boucle_a").IsOk());
    KTEST_ASSERT_TRUE(Vfs().Remove("/boucle_b").IsOk());
}

// ============================================================================
// PROJECTION D'UN FICHIER EN MÉMOIRE
// ============================================================================

REGISTER_TEST(fs, projection_sans_copie, aura::kernel::test::Phase::Late, 66) {
    auto& space  = aura::kernel::memory::KernelSpace();
    auto& frames = aura::kernel::memory::PhysicalMemory();

    auto fichier = Vfs().Create("/projete", OpenMode::ReadWrite);
    KTEST_ASSERT_TRUE(fichier.IsOk());

    const char marque[] = "contenu projeté";
    KTEST_ASSERT_TRUE(fichier.Value().Write(marque, sizeof(marque)).IsOk());

    // Le nœud est son propre fournisseur de trames : pour un tmpfs, la trame
    // *est* le fichier.
    auto* source = static_cast<aura::kernel::fs::TmpfsNode*>(fichier.Value().Node());
    const auto trame = source->PageAt(0);
    KTEST_ASSERT_TRUE(trame.IsSome());

    const std::uint64_t avant = frames.FreePageCount();

    const auto plage = space.Map(Page::SIZE, aura::kernel::memory::Attributes::KernelData,
                                 aura::kernel::memory::MemoryBacking::File(*source),
                                 Page::SIZE, "fichier projeté");
    KTEST_ASSERT_TRUE(plage.IsOk());

    // La faute est réelle : l'espace du noyau est actif.
    const auto* octets =
        reinterpret_cast<const volatile char*>(plage.Value().Start().Value());
    for (std::size_t index = 0; index < sizeof(marque); ++index) {
        KTEST_ASSERT_EQ(static_cast<char>(octets[index]), marque[index]);
    }

    // Rien n'a été copié : aucune trame de contenu n'a été allouée. Seules les
    // tables intermédiaires peuvent s'ajouter.
    KTEST_EXPECT_GE(frames.FreePageCount() + 3, avant);

    // La projection et le fichier désignent la même trame.
    const auto physique = space.Translate(plage.Value().Start());
    KTEST_ASSERT_TRUE(physique.IsSome());
    KTEST_EXPECT_EQ(physique.Unwrap().Value(), trame.Unwrap().Address().Value());

    // Deux détenteurs : le fichier et l'espace d'adressage.
    KTEST_EXPECT_GE(frames.Metadata().References(trame.Unwrap()), std::uint32_t{2});

    KTEST_ASSERT_TRUE(space.Munmap(plage.Value().Start()).IsOk());

    // Le démappage ne doit pas avoir effacé le fichier : ses trames ne
    // appartiennent pas à l'espace d'adressage.
    fichier.Value().Seek(0);
    char relu[32] = {};
    KTEST_ASSERT_TRUE(fichier.Value().Read(relu, sizeof(marque)).IsOk());
    KTEST_EXPECT_TRUE(StringView{relu} == StringView{marque});

    fichier.Value().Close();
    KTEST_ASSERT_TRUE(Vfs().Remove("/projete").IsOk());
}