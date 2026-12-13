#pragma once

/**
 * @file splash.hpp
 * @brief Ecran de demarrage dessine par le noyau.
 *
 * Le userland n'est pret qu'apres la memoire, les fichiers, les peripheriques,
 * l'ordonnanceur et les autotests. Pendant ce temps, le noyau affiche l'ecran
 * de demarrage du systeme (`gfx/boot_screen.hpp`) : la premiere etape, « Noyau
 * et pilotes », avance avec l'amorcage. Le service d'affichage reprend ensuite
 * exactement la meme image et continue la progression : il n'y a qu'un ecran
 * de demarrage, sans changement visible au passage de relais.
 *
 * Le splash n'alloue rien et ne depend pas du userland. Il se redessine
 * entierement quand la surface change (prise en main par virtio-gpu,
 * changement de mode, pilote detache puis rattache), jusqu'a `Finish`.
 *
 * ## Premiere image
 * Le framebuffer du chargeur n'est souvent qu'un mode de secours : GRUB
 * demande le mode du noyau (4K), et sans EDID cote BIOS video il retombe sur
 * 640x480. Le splash attend donc que les pilotes graphiques aient pu prendre
 * l'ecran (`ScreenAdopted`) ou que l'inventaire des peripheriques soit fini
 * (`DriversReady`) : la premiere image est directement a la bonne taille,
 * au lieu d'un ecran de 640x480 aussitot agrandi.
 */

#include <cstdint>

namespace aura::kernel::gfx::Splash {

    /// Prepare l'ecran de demarrage ; il s'affiche a `DriversReady` ou des
    /// qu'un pilote adopte l'ecran. Retourne `true` si un framebuffer existe.
    [[nodiscard]] bool Show();

    /// Les pilotes de peripheriques sont en place : premiere image, sur la
    /// surface du pilote graphique s'il y en a un, sinon sur celle du chargeur.
    void DriversReady();

    /// Met a jour la progression du noyau (0..100) et la sous-etape affichee.
    void Advance(std::uint32_t percent, const char* label);

    /// Redessine tout (ou remet le noir du chargeur avant la premiere image).
    /// Utile apres un test graphique qui a couvert l'ecran.
    void Refresh();

    /// Termine l'etape du noyau ; l'ecran appartient ensuite au userland.
    void Finish();

    /// Un pilote vient d'adopter la surface (`Framebuffer::Adopt`). Il tient
    /// son verrou et videra lui-meme l'ecran : on ecrit sans vider (un vidage
    /// ici l'interbloquerait).
    void ScreenAdopted();

    /// Le mode du framebuffer a change (`Framebuffer::SetMode`).
    void ScreenChanged();

    /// Le splash a-t-il ete dessine et n'a-t-il pas encore passe la main ?
    [[nodiscard]] bool IsVisible();

    /// Avancement courant de la barre, pour mille (tests).
    [[nodiscard]] std::int32_t Progress();

} /* namespace aura::kernel::gfx::Splash */
