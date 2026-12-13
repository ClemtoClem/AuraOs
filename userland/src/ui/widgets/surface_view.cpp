#include "ui/widgets/surface_view.hpp"

#include "ui/widgets.hpp"
#include "sched/runtime.hpp"

namespace aura::ui {

void SurfaceView::Draw(gfx::Canvas& canvas, const Theme& theme) {
    (void)theme;
    if (m_pixels == nullptr) {
        canvas.FillRect(m_bounds, theme.palette.background);
        return;
    }
    if (m_sequence == nullptr) {
        canvas.DrawPixels(m_pixels, m_surface_width, m_surface_height, m_bounds);
        return;
    }

    // Seqlock : la sequence est impaire pendant un Draw de l'application. Une
    // copie qui chevauche une mise a jour est refaite, sinon le compositeur
    // pouvait afficher la moitie ancienne et la moitie nouvelle d'une fenetre.
    for (int attempt = 0; attempt < 4; ++attempt) {
        const std::uint32_t before =
            __atomic_load_n(m_sequence, __ATOMIC_ACQUIRE);
        if ((before & 1u) != 0) {
            (void)aura::kernel::sched::Yield();
            continue;
        }
        canvas.DrawPixels(m_pixels, m_surface_width, m_surface_height, m_bounds);
        const std::uint32_t after =
            __atomic_load_n(m_sequence, __ATOMIC_ACQUIRE);
        if (before == after) {
            return;
        }
    }

    // L'application redessine sans interruption : une derniere copie peut etre
    // dechiree, mais elle reste preferable a une fenetre figee.
    canvas.DrawPixels(m_pixels, m_surface_width, m_surface_height, m_bounds);
}

} /* namespace aura::ui */
