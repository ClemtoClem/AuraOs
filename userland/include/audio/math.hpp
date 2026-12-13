#pragma once

/**
 * @file math.hpp
 * @brief Arithmétique audio en virgule fixe.
 *
 * AuraOS n'utilise pas de virgule flottante dans le userland : le noyau
 * RISC-V est compilé sans unité F, et un moteur audio doit rester déterministe
 * sur les trois architectures. Toutes les grandeurs sont donc des entiers
 * Q15 (1.0 = 32768), Q16 ou Q32 selon le besoin.
 *
 * La bibliothèque couvre les opérations dont un moteur audio a besoin :
 * saturation, racine, logarithmes, exponentielles, trigonométrie, conversions
 * dB/gain, oscillateurs, enveloppes ADSR et filtres biquad. Les noms suivent
 * ceux de `SDL_audio.h` et de SDL_mixer là où une correspondance existe, sans
 * reprendre leur API C.
 */

#include <cstdint>

namespace aura::audio::math {

    using Q15 = std::int32_t;
    using Q16 = std::int32_t;
    using Q32 = std::uint32_t;

    inline constexpr Q15 Q15_ONE       = 32768;
    inline constexpr Q15 Q15_MAX       = 32767;
    inline constexpr Q15 Q15_MIN       = -32768;
    inline constexpr Q15 PI_Q15        = 102944;   ///< pi
    inline constexpr Q15 HALF_PI_Q15   = 51472;    ///< pi / 2
    inline constexpr Q15 TWO_PI_Q15    = 205887;   ///< 2 pi
    inline constexpr Q15 LN2_Q15       = 22713;    ///< ln(2)
    inline constexpr Q15 INV_LN2_Q15   = 47274;    ///< 1 / ln(2)
    inline constexpr Q15 LN10_Q15      = 75496;    ///< ln(10)
    inline constexpr Q15 LOG2_10_Q15   = 108853;   ///< log2(10)

    // ------------------------------------------------------------------
    // Saturation et arithmétique de base
    // ------------------------------------------------------------------

    [[nodiscard]] constexpr Q15 Clamp(Q15 value, Q15 low, Q15 high) {
        return value < low ? low : (value > high ? high : value);
    }

    [[nodiscard]] constexpr Q15 Abs(Q15 value) {
        return value < 0 ? -value : value;
    }

    [[nodiscard]] constexpr Q15 Sign(Q15 value) {
        return value < 0 ? -1 : (value > 0 ? 1 : 0);
    }

    [[nodiscard]] constexpr std::int16_t Saturate16(Q15 value) {
        return static_cast<std::int16_t>(Clamp(value, Q15_MIN, Q15_MAX));
    }

    [[nodiscard]] constexpr Q15 SatAdd(Q15 left, Q15 right) {
        return Clamp(left + right, Q15_MIN, Q15_MAX);
    }

    [[nodiscard]] constexpr Q15 SatSub(Q15 left, Q15 right) {
        return Clamp(left - right, Q15_MIN, Q15_MAX);
    }

    /// Produit de deux Q15, résultat Q15, sans débordement intermédiaire.
    [[nodiscard]] constexpr Q15 MulQ15(Q15 left, Q15 right) {
        return static_cast<Q15>((static_cast<std::int64_t>(left) * right) >> 15);
    }

    /// Division Q15, saturée si le diviseur est nul.
    [[nodiscard]] Q15 DivQ15(Q15 numerator, Q15 denominator);

    [[nodiscard]] constexpr Q15 Lerp(Q15 from, Q15 to, Q15 factor) {
        return from + MulQ15(to - from, factor);
    }

    // ------------------------------------------------------------------
    // Racines, puissances, logarithmes
    // ------------------------------------------------------------------

    [[nodiscard]] std::uint32_t SqrtU32(std::uint32_t value);
    /// Racine carrée d'un Q15 : `SqrtQ15(0.25) == 0.5`.
    [[nodiscard]] Q15 SqrtQ15(Q15 value);

    /// log2 d'un Q15 positif, résultat Q15 (3.0 -> 1.585).
    [[nodiscard]] Q15 Log2Q15(Q15 value);
    /// Logarithme népérien d'un Q15 positif.
    [[nodiscard]] Q15 LogQ15(Q15 value);
    /// Logarithme décimal d'un Q15 positif.
    [[nodiscard]] Q15 Log10Q15(Q15 value);
    /// 2^x, x et le résultat en Q15.
    [[nodiscard]] Q15 Exp2Q15(Q15 exponent);
    /// e^x.
    [[nodiscard]] Q15 ExpQ15(Q15 exponent);
    /// base^exposant, tous deux Q15.
    [[nodiscard]] Q15 PowQ15(Q15 base, Q15 exponent);
    /// Hypoténuse de deux Q15 : sqrt(a² + b²), résultat Q15.
    [[nodiscard]] Q15 HypotQ15(Q15 left, Q15 right);
    /// Reste de la division, signe du numérateur.
    [[nodiscard]] Q15 FmodQ15(Q15 numerator, Q15 denominator);

    // ------------------------------------------------------------------
    // Trigonométrie
    // ------------------------------------------------------------------

    /// Sinus d'un angle Q15 en radians.
    [[nodiscard]] Q15 SinQ15(Q15 angle);
    [[nodiscard]] Q15 CosQ15(Q15 angle);
    [[nodiscard]] Q15 TanQ15(Q15 angle);
    [[nodiscard]] Q15 AsinQ15(Q15 value);
    [[nodiscard]] Q15 AcosQ15(Q15 value);
    [[nodiscard]] Q15 AtanQ15(Q15 value);
    [[nodiscard]] Q15 Atan2Q15(Q15 y, Q15 x);

    /// Sinus d'une phase Q32 : 2^32 représente un tour complet.
    [[nodiscard]] std::int16_t SinTurnQ15(std::uint32_t phase);
    [[nodiscard]] std::int16_t CosTurnQ15(std::uint32_t phase);

    // ------------------------------------------------------------------
    // Conversions musicales
    // ------------------------------------------------------------------

    /// Fréquence d'une note MIDI en millihertz (A4 = 69 -> 440000).
    [[nodiscard]] std::int32_t NoteMilliHz(std::uint8_t note);

    /// Gain linéaire Q15 depuis des dixièmes de décibel.
    /// `0` -> 32768, `-60` (soit -6 dB) -> environ 16422.
    [[nodiscard]] Q15 DbToGainQ15(std::int32_t tenth_db);

    /// Dixièmes de décibel depuis un gain Q15.
    [[nodiscard]] std::int32_t GainToDbTenths(Q15 gain);

    /// Gains gauche/droite d'un panoramique Q15 (-1 gauche, 0 centre).
    void PanGains(Q15 pan, Q15& left, Q15& right);

    /// Atténuation de distance : `1 / (1 + distance_m / 1000)`.
    [[nodiscard]] Q15 DistanceGainQ15(std::int32_t distance_mm);

    // ------------------------------------------------------------------
    // Oscillateurs, bruit, enveloppes
    // ------------------------------------------------------------------

    enum class Waveform : std::uint8_t {
        Sine,
        Square,
        Triangle,
        Saw,
        Noise,
    };

    /// Oscillateur à phase Q32, fréquence réglable sans allocation.
    class Oscillator {
    public:
        void SetFrequency(std::uint32_t hz, std::uint32_t rate);
        void SetPhase(std::uint32_t phase) { m_phase = phase; }
        void Reset() { m_phase = 0; }
        [[nodiscard]] std::int16_t Next(Waveform waveform);
        [[nodiscard]] std::uint32_t Phase() const { return m_phase; }

    private:
        std::uint32_t m_phase = 0;
        std::uint32_t m_increment = 0;
        std::uint32_t m_noise = 0x12345678u;
    };

    /// Bruit blanc déterministe (xorshift32).
    [[nodiscard]] std::uint32_t Noise(std::uint32_t& state);

    /// Enveloppe ADSR. Les durées sont en millisecondes, le sustain en Q15.
    class Adsr {
    public:
        void Configure(std::uint32_t attack_ms, std::uint32_t decay_ms,
                       Q15 sustain, std::uint32_t release_ms,
                       std::uint32_t sample_rate);
        void NoteOn();
        void NoteOff();
        [[nodiscard]] bool Active() const;
        /// Gain courant, puis avance d'une trame.
        [[nodiscard]] Q15 Next();
        /// Remplit `frames` gains. Retourne le nombre de trames avant silence.
        [[nodiscard]] std::uint32_t Render(Q15* gains, std::uint32_t frames);

    private:
        enum class Stage : std::uint8_t { Idle, Attack, Decay, Sustain, Release };
        Stage        m_stage = Stage::Idle;
        std::uint32_t m_attack = 1;
        std::uint32_t m_decay = 1;
        std::uint32_t m_release = 1;
        Q15          m_sustain = Q15_ONE;
        Q15          m_gain = 0;
        std::uint32_t m_position = 0;
    };

    // ------------------------------------------------------------------
    // Filtres
    // ------------------------------------------------------------------

    /// Filtre biquad direct, coefficients Q20, état Q15.
    class Biquad {
    public:
        enum class Type : std::uint8_t { LowPass, HighPass, BandPass, Notch };

        void Reset();
        void Set(Type type, std::uint32_t sample_rate, std::uint32_t cutoff_hz,
                 Q15 q = 23170);
        [[nodiscard]] Q15 Process(Q15 sample);

    private:
        std::int32_t m_b0 = 1 << 20;
        std::int32_t m_b1 = 0;
        std::int32_t m_b2 = 0;
        std::int32_t m_a1 = 0;
        std::int32_t m_a2 = 0;
        Q15 m_x1 = 0;
        Q15 m_x2 = 0;
        Q15 m_y1 = 0;
        Q15 m_y2 = 0;
    };

    /// Filtre un pôle, utile pour les effets bon marché.
    class OnePole {
    public:
        void SetCutoff(std::uint32_t sample_rate, std::uint32_t cutoff_hz);
        [[nodiscard]] Q15 Process(Q15 sample);

    private:
        Q15 m_coefficient = Q15_ONE;
        Q15 m_state = 0;
    };

} // namespace aura::audio::math
