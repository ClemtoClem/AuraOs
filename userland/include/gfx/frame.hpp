#pragma once

/**
 * @file frame.hpp
 * @brief Cadence de présentation inspirée de SDL_Renderer::SetVSync.
 *
 * Le noyau ne fournit pas d'IRQ de balayage : le mode « une image par
 * rafraîchissement » est réalisé par une horloge logicielle. Le compositeur
 * peut ainsi limiter sa consommation et rester régulier, et le mode désactivé
 * rend la main immédiatement.
 */

#include <cstdint>

namespace aura::gfx {

    enum class VSyncMode : std::uint8_t {
        Disabled,
        EveryRefresh,
        EverySecondRefresh,
        Adaptive,
    };

    class FramePacer {
    public:
        void Configure(VSyncMode mode, std::uint32_t refresh_hz = 60) {
            m_mode = mode;
            m_refresh_hz = refresh_hz == 0 ? 60 : refresh_hz;
        }

        [[nodiscard]] VSyncMode Mode() const { return m_mode; }
        [[nodiscard]] std::uint32_t RefreshHz() const { return m_refresh_hz; }

        [[nodiscard]] std::uint64_t IntervalMs() const {
            const std::uint64_t base = 1000u / m_refresh_hz;
            const std::uint64_t interval = base == 0 ? 1 : base;
            return (m_mode == VSyncMode::EverySecondRefresh) ? interval * 2
                                                             : interval;
        }

        [[nodiscard]] std::uint64_t DelayMs(std::uint64_t now_ms) const {
            if (m_mode == VSyncMode::Disabled || m_last_present == 0) return 0;
            const std::uint64_t target = m_last_present + IntervalMs();
            return target > now_ms ? target - now_ms : 0;
        }

        void MarkPresented(std::uint64_t now_ms) { m_last_present = now_ms; }
        void Reset() { m_last_present = 0; }

    private:
        VSyncMode m_mode = VSyncMode::EveryRefresh;
        std::uint32_t m_refresh_hz = 60;
        std::uint64_t m_last_present = 0;
    };

} /* namespace aura::gfx */
