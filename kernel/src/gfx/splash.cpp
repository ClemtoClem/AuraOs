#include "gfx/splash.hpp"

#include "gfx/boot_screen.hpp"
#include "gfx/framebuffer.hpp"
#include "memory/sync/lock_guard.hpp"
#include "memory/sync/spinlock.hpp"

namespace aura::kernel::gfx::Splash {

namespace {

    constexpr std::size_t DETAIL_CAPACITY = 64;

    boot::State g_state{};
    char g_detail[DETAIL_CAPACITY]{};
    bool g_requested = false;    ///< `Show` a ete appele
    bool g_ready = false;        ///< un pilote a pris l'ecran, ou l'inventaire est fini
    bool g_drawn = false;        ///< une image complete est a l'ecran
    bool g_handed_over = false;  ///< `Finish` : l'ecran appartient au userland

    /// Une ligne logique, et une ligne noire pour les marges d'un ecran dont
    /// le rapport differe de l'image logique.
    std::uint32_t g_row[boot::MAX_WIDTH]{};
    const std::uint32_t g_black[boot::MAX_WIDTH]{};

    /// Protege l'etat et les tampons : un pilote peut adopter une surface sur
    /// un autre coeur pendant que l'amorcage avance. Jamais tenu pendant un
    /// vidage (le pilote prend son verrou puis celui-ci quand il adopte).
    memory::Spinlock g_lock;

    void CopyDetail(const char* source) {
        std::size_t index = 0;
        while (source != nullptr && source[index] != '\0' && index + 1 < DETAIL_CAPACITY) {
            g_detail[index] = source[index];
            ++index;
        }
        // Texte tronque : ne pas couper un caractere UTF-8 en deux (on recule
        // jusqu'a son octet de tete, exclu).
        if (source != nullptr && source[index] != '\0') {
            while (index > 0 && (static_cast<std::uint8_t>(source[index]) & 0xC0) == 0x80) --index;
        }
        g_detail[index] = '\0';
        g_state.detail = g_detail;
    }

    void BlackSpan(Framebuffer& screen, std::uint32_t x, std::uint32_t y, std::uint32_t length) {
        if (length == 0) return;
        const std::uint32_t scale =
            (length + static_cast<std::uint32_t>(boot::MAX_WIDTH) - 1) / static_cast<std::uint32_t>(boot::MAX_WIDTH);
        (void)screen.WriteRow(x, y, g_black, (length + scale - 1) / scale, scale);
    }

    struct Band {
        std::uint32_t y = 0;
        std::uint32_t height = 0;
    };

    /**
     * @brief Dessine l'ecran (ou seulement la zone qui bouge) ligne par ligne.
     * @returns la bande physique ecrite, a vider par l'appelant.
     */
    Band Draw(bool progress_only) {
        Framebuffer& screen = Screen();
        if (!screen.IsReady()) return {};
        const DisplayInfo info = screen.Info();
        if (info.width < 320 || info.height < 200) return {};

        const boot::Placement placement = boot::PlacementFor(info.width, info.height);
        const boot::Layout layout =
            boot::Compute(placement.width, placement.height, g_state.step_count);
        const auto scale = static_cast<std::uint32_t>(placement.scale);
        const auto left = static_cast<std::uint32_t>(placement.x);
        const auto right = left + static_cast<std::uint32_t>(placement.width) * scale;

        std::int32_t first = 0;
        std::int32_t last = placement.height;
        if (progress_only) {
            first = layout.bar.y;
            last = layout.list.Bottom();
        } else {
            for (std::uint32_t y = 0; y < static_cast<std::uint32_t>(placement.y); ++y) {
                BlackSpan(screen, 0, y, info.width);
            }
            const std::uint32_t bottom = static_cast<std::uint32_t>(placement.y) +
                                         static_cast<std::uint32_t>(placement.height) * scale;
            for (std::uint32_t y = bottom; y < info.height; ++y) {
                BlackSpan(screen, 0, y, info.width);
            }
        }
        for (std::int32_t logical = first; logical < last; ++logical) {
            boot::RenderRow(g_row, layout, g_state, logical);
            for (std::uint32_t repeat = 0; repeat < scale; ++repeat) {
                const std::uint32_t y = static_cast<std::uint32_t>(placement.y) +
                                        static_cast<std::uint32_t>(logical) * scale + repeat;
                (void)screen.WriteRow(left, y, g_row, static_cast<std::uint32_t>(placement.width), scale);
                if (!progress_only) {
                    BlackSpan(screen, 0, y, left);
                    if (right < info.width) BlackSpan(screen, right, y, info.width - right);
                }
            }
        }
        if (!progress_only) g_drawn = true;
        return Band{static_cast<std::uint32_t>(placement.y) + static_cast<std::uint32_t>(first) * scale,
                    static_cast<std::uint32_t>(last - first) * scale};
    }

    void DrawAndFlush(bool progress_only) {
        Band band;
        {
            const memory::LockGuard guard(g_lock);
            if (!g_requested || !g_ready || g_handed_over) return;
            // Une image partielle n'a de sens que sur une image complete.
            band = Draw(progress_only && g_drawn);
        }
        if (band.height != 0) Screen().Flush(0, band.y, Screen().Info().width, band.height);
    }

} /* namespace */

bool Show() {
    {
        const memory::LockGuard guard(g_lock);
        g_state = boot::State{};
        g_state.progress = 0;
        CopyDetail("Initialisation du noyau");
        g_requested = true;
        g_ready = false;
        g_handed_over = false;
        g_drawn = false;
    }
    return Screen().IsReady();
}

void DriversReady() {
    {
        const memory::LockGuard guard(g_lock);
        g_ready = true;
    }
    DrawAndFlush(false);
}

void Advance(std::uint32_t percent, const char* label) {
    {
        const memory::LockGuard guard(g_lock);
        if (!g_requested || g_handed_over) return;
        g_state.progress = boot::KernelProgress(percent);
        if (label != nullptr) CopyDetail(label);
    }
    DrawAndFlush(true);
}

void Refresh() {
    bool blank = false;
    {
        const memory::LockGuard guard(g_lock);
        // Avant la premiere image, l'ecran est le noir laisse par le chargeur :
        // un test graphique qui y a dessine ne doit rien laisser paraitre.
        blank = g_requested && !g_ready && !g_handed_over;
    }
    if (blank) {
        if (Screen().IsReady()) (void)Screen().Fill(Pixel{0, 0, 0, 255});
        return;
    }
    DrawAndFlush(false);
}

void Finish() {
    Advance(100, "Démarrage des services");
    const memory::LockGuard guard(g_lock);
    g_handed_over = true;
}

void ScreenAdopted() {
    const memory::LockGuard guard(g_lock);
    if (!g_requested || g_handed_over) return;
    g_ready = true;
    (void)Draw(false);
}

void ScreenChanged() {
    DrawAndFlush(false);
}

bool IsVisible() {
    return g_drawn && !g_handed_over;
}

std::int32_t Progress() {
    return g_state.progress;
}

} /* namespace aura::kernel::gfx::Splash */
