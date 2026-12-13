#include "audio/math.hpp"

#include <cstdint>

namespace aura::audio::math {

namespace {

    constexpr std::int16_t SINE_TABLE[65] = {
        0,     804,   1608,  2410,  3212,  4011,  4808,  5602,  6393,
        7179,  7962,  8739,  9512,  10278, 11039, 11793, 12539, 13279,
        14010, 14732, 15446, 16151, 16846, 17530, 18204, 18868, 19519,
        20159, 20787, 21403, 22005, 22594, 23170, 23731, 24279, 24811,
        25329, 25832, 26319, 26790, 27245, 27683, 28105, 28510, 28898,
        29268, 29621, 29956, 30273, 30571, 30852, 31113, 31356, 31580,
        31785, 31971, 32137, 32285, 32412, 32521, 32609, 32678, 32728,
        32757, 32767,
    };

    constexpr Q15 ATAN_TABLE[16] = {
        25736, 15193, 8027, 4075, 2045, 1024, 512, 256,
        128,   64,    32,   16,   8,    4,    2,   1,
    };

    [[nodiscard]] Q15 ClampQ15(std::int64_t value) {
        if (value > Q15_MAX) return Q15_MAX;
        if (value < Q15_MIN) return Q15_MIN;
        return static_cast<Q15>(value);
    }

    [[nodiscard]] Q15 SinTable(Q15 angle) {
        // angle dans [0, pi/2], interpolation lineaire sur 64 segments.
        const std::int64_t scaled = static_cast<std::int64_t>(angle) * 64;
        std::int64_t index = scaled / HALF_PI_Q15;
        if (index >= 64) return SINE_TABLE[64];
        const std::int64_t remainder = scaled % HALF_PI_Q15;
        const std::int64_t value = SINE_TABLE[index] +
            (static_cast<std::int64_t>(SINE_TABLE[index + 1] - SINE_TABLE[index]) *
             remainder) / HALF_PI_Q15;
        return static_cast<Q15>(value);
    }

} /* namespace */

Q15 DivQ15(Q15 numerator, Q15 denominator) {
    if (denominator == 0) {
        return numerator >= 0 ? Q15_MAX : Q15_MIN;
    }
    return ClampQ15((static_cast<std::int64_t>(numerator) << 15) / denominator);
}

std::uint32_t SqrtU32(std::uint32_t value) {
    std::uint32_t result = 0;
    std::uint32_t bit = 1u << 30;
    while (bit > value) bit >>= 2;
    while (bit != 0) {
        if (value >= result + bit) {
            value -= result + bit;
            result = (result >> 1) + bit;
        } else {
            result >>= 1;
        }
        bit >>= 2;
    }
    return result;
}

Q15 SqrtQ15(Q15 value) {
    if (value <= 0) return 0;
    return static_cast<Q15>(SqrtU32(static_cast<std::uint32_t>(value) *
                                    static_cast<std::uint32_t>(Q15_ONE)));
}

Q15 Log2Q15(Q15 value) {
    if (value <= 0) return Q15_MIN;
    std::int32_t normalized = value;
    std::int32_t exponent = 0;
    while (normalized < Q15_ONE) {
        normalized <<= 1;
        --exponent;
    }
    while (normalized >= 2 * Q15_ONE) {
        normalized >>= 1;
        ++exponent;
    }
    const Q15 fraction = normalized - Q15_ONE; // [0, 1)
    // log2(1 + f) par serie, coefficients Q15.
    constexpr Q15 C1 = 47274;
    constexpr Q15 C2 = -23637;
    constexpr Q15 C3 = 15758;
    constexpr Q15 C4 = -11818;
    constexpr Q15 C5 = 9455;
    Q15 polynomial = C5;
    polynomial = C4 + MulQ15(fraction, polynomial);
    polynomial = C3 + MulQ15(fraction, polynomial);
    polynomial = C2 + MulQ15(fraction, polynomial);
    polynomial = C1 + MulQ15(fraction, polynomial);
    const Q15 result = MulQ15(fraction, polynomial);
    return ClampQ15(static_cast<std::int64_t>(exponent) * Q15_ONE + result);
}

Q15 LogQ15(Q15 value) {
    if (value <= 0) return Q15_MIN;
    return MulQ15(Log2Q15(value), LN2_Q15);
}

Q15 Log10Q15(Q15 value) {
    if (value <= 0) return Q15_MIN;
    return MulQ15(LogQ15(value), DivQ15(Q15_ONE, LN10_Q15));
}

Q15 Exp2Q15(Q15 exponent) {
    const std::int32_t integer = exponent >> 15; // plancher
    const Q15 fraction = exponent - (integer << 15);
    const Q15 t = MulQ15(fraction, LN2_Q15);
    std::int64_t sum = Q15_ONE;
    std::int64_t term = Q15_ONE;
    for (std::int32_t index = 1; index <= 7; ++index) {
        term = (term * t) >> 15;
        term /= index;
        sum += term;
    }
    if (integer >= 0) {
        if (integer >= 15) return Q15_MAX;
        sum <<= integer;
    } else {
        if (integer <= -31) return 0;
        sum >>= -integer;
    }
    return ClampQ15(sum);
}

Q15 ExpQ15(Q15 exponent) {
    return Exp2Q15(MulQ15(exponent, INV_LN2_Q15));
}

Q15 PowQ15(Q15 base, Q15 exponent) {
    if (base <= 0) return 0;
    return ExpQ15(MulQ15(exponent, LogQ15(base)));
}

Q15 HypotQ15(Q15 left, Q15 right) {
    const Q15 squares = MulQ15(left, left) + MulQ15(right, right);
    return SqrtQ15(squares);
}

Q15 FmodQ15(Q15 numerator, Q15 denominator) {
    if (denominator == 0) return 0;
    return numerator % denominator;
}

Q15 SinQ15(Q15 angle) {
    angle %= TWO_PI_Q15;
    if (angle < 0) angle += TWO_PI_Q15;
    if (angle >= PI_Q15) {
        const Q15 value = SinQ15(angle - PI_Q15);
        return static_cast<Q15>(-value);
    }
    if (angle >= HALF_PI_Q15) {
        return SinTable(static_cast<Q15>(PI_Q15 - angle));
    }
    return SinTable(angle);
}

Q15 CosQ15(Q15 angle) {
    return SinQ15(angle + HALF_PI_Q15);
}

Q15 TanQ15(Q15 angle) {
    const Q15 cosine = CosQ15(angle);
    if (cosine > -128 && cosine < 128) {
        return SinQ15(angle) >= 0 ? Q15_MAX : Q15_MIN;
    }
    return DivQ15(SinQ15(angle), cosine);
}

Q15 AtanQ15(Q15 value) {
    return Atan2Q15(value, Q15_ONE);
}

Q15 Atan2Q15(Q15 y, Q15 x) {
    if (x == 0 && y == 0) return 0;
    std::int32_t ax = Abs(x);
    std::int32_t ay = Abs(y);
    Q15 angle = 0;
    for (std::int32_t index = 0; index < 16; ++index) {
        const std::int32_t shifted_x = ax >> index;
        const std::int32_t shifted_y = ay >> index;
        if (ay > 0) {
            ax += shifted_y;
            ay -= shifted_x;
            angle += ATAN_TABLE[index];
        } else {
            ax -= shifted_y;
            ay += shifted_x;
            angle -= ATAN_TABLE[index];
        }
    }
    if (x < 0) angle = PI_Q15 - angle;
    if (y < 0) angle = -angle;
    return ClampQ15(angle);
}

Q15 AsinQ15(Q15 value) {
    value = Clamp(value, Q15_MIN, Q15_MAX);
    const Q15 square = MulQ15(value, value);
    const Q15 root = SqrtQ15(Q15_ONE - square);
    return Atan2Q15(value, root);
}

Q15 AcosQ15(Q15 value) {
    return HALF_PI_Q15 - AsinQ15(value);
}

std::int16_t SinTurnQ15(std::uint32_t phase) {
    const Q15 angle = static_cast<Q15>(
        (static_cast<std::uint64_t>(phase) * TWO_PI_Q15) >> 32);
    return Saturate16(SinQ15(angle));
}

std::int16_t CosTurnQ15(std::uint32_t phase) {
    return SinTurnQ15(phase + 0x4000'0000u);
}

std::int32_t NoteMilliHz(std::uint8_t note) {
    const std::int32_t semitones = static_cast<std::int32_t>(note) - 69;
    // Exp2Q15 sature a 1.0 en Q15 : on separe les octaves de la fraction,
    // sinon une note a l'octave rendrait la meme frequence que la precedente.
    const std::int32_t octaves = semitones >= 0 ? semitones / 12
                                                : (semitones - 11) / 12;
    const std::int32_t remainder = semitones - octaves * 12;
    const Q15 exponent = static_cast<Q15>(
        (static_cast<std::int64_t>(remainder) * Q15_ONE) / 12);
    const Q15 ratio = Exp2Q15(exponent);
    std::int64_t frequency = (static_cast<std::int64_t>(440000) * ratio) / Q15_ONE;
    if (octaves > 0) {
        frequency <<= octaves;
    } else if (octaves < 0) {
        frequency >>= -octaves;
    }
    return static_cast<std::int32_t>(frequency);
}

Q15 DbToGainQ15(std::int32_t tenth_db) {
    const Q15 exponent = static_cast<Q15>(
        (static_cast<std::int64_t>(tenth_db) * LOG2_10_Q15) / 200);
    return Exp2Q15(exponent);
}

std::int32_t GainToDbTenths(Q15 gain) {
    if (gain <= 0) return -1200;
    const Q15 logarithm = Log2Q15(gain);
    return static_cast<std::int32_t>(
        (static_cast<std::int64_t>(logarithm) * 200) / LOG2_10_Q15);
}

void PanGains(Q15 pan, Q15& left, Q15& right) {
    pan = Clamp(pan, Q15_MIN, Q15_MAX);
    const Q15 angle = static_cast<Q15>(
        (static_cast<std::int64_t>(pan + Q15_ONE) * HALF_PI_Q15) /
        (2 * Q15_ONE));
    left = CosQ15(angle);
    right = SinQ15(angle);
}

Q15 DistanceGainQ15(std::int32_t distance_mm) {
    if (distance_mm <= 0) return Q15_ONE;
    // 1 / (1 + d / 1000 mm) = 1000 / (1000 + d_mm).
    const std::int64_t denominator = 1000 + static_cast<std::int64_t>(distance_mm);
    return static_cast<Q15>((static_cast<std::int64_t>(Q15_ONE) * 1000) /
                            denominator);
}

void Oscillator::SetFrequency(std::uint32_t hz, std::uint32_t rate) {
    if (rate == 0) {
        m_increment = 0;
        return;
    }
    m_increment = static_cast<std::uint32_t>(
        (static_cast<std::uint64_t>(hz) << 32) / rate);
}

std::int16_t Oscillator::Next(Waveform waveform) {
    const std::uint32_t phase = m_phase;
    m_phase += m_increment;
    switch (waveform) {
    case Waveform::Sine:
        return SinTurnQ15(phase);
    case Waveform::Square:
        return phase < 0x8000'0000u ? 32767 : -32768;
    case Waveform::Triangle: {
        const std::int32_t position = static_cast<std::int32_t>(phase >> 16);
        const std::int32_t value = position < 32768
                                       ? position * 2 - 32768
                                       : (65535 - position) * 2 - 32768;
        return static_cast<std::int16_t>(value);
    }
    case Waveform::Saw:
        return static_cast<std::int16_t>(
            static_cast<std::int32_t>(phase >> 16) - 32768);
    case Waveform::Noise:
        return static_cast<std::int16_t>(Noise(m_noise) >> 16);
    }
    return 0;
}

std::uint32_t Noise(std::uint32_t& state) {
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}

void Adsr::Configure(std::uint32_t attack_ms, std::uint32_t decay_ms,
                     Q15 sustain, std::uint32_t release_ms,
                     std::uint32_t sample_rate) {
    const auto samples = [sample_rate](std::uint32_t milliseconds) {
        const std::uint64_t value =
            (static_cast<std::uint64_t>(milliseconds) * sample_rate) / 1000;
        return static_cast<std::uint32_t>(value == 0 ? 1 : value);
    };
    m_attack = samples(attack_ms);
    m_decay = samples(decay_ms);
    m_release = samples(release_ms);
    m_sustain = Clamp(sustain, 0, Q15_ONE);
    m_stage = Stage::Idle;
    m_gain = 0;
    m_position = 0;
}

void Adsr::NoteOn() {
    m_stage = Stage::Attack;
    m_position = 0;
    m_gain = 0;
}

void Adsr::NoteOff() {
    if (m_stage != Stage::Idle && m_stage != Stage::Release) {
        m_stage = Stage::Release;
        m_position = 0;
    }
}

bool Adsr::Active() const {
    return m_stage != Stage::Idle;
}

Q15 Adsr::Next() {
    switch (m_stage) {
    case Stage::Idle:
        m_gain = 0;
        return 0;
    case Stage::Attack:
        m_gain = static_cast<Q15>(
            (static_cast<std::int64_t>(Q15_ONE) * m_position) / m_attack);
        ++m_position;
        if (m_position >= m_attack) {
            m_stage = Stage::Decay;
            m_position = 0;
        }
        break;
    case Stage::Decay: {
        const Q15 delta = Q15_ONE - m_sustain;
        m_gain = Q15_ONE - static_cast<Q15>(
            (static_cast<std::int64_t>(delta) * m_position) / m_decay);
        ++m_position;
        if (m_position >= m_decay) {
            m_stage = Stage::Sustain;
            m_gain = m_sustain;
        }
        break;
    }
    case Stage::Sustain:
        m_gain = m_sustain;
        break;
    case Stage::Release: {
        const Q15 start = m_gain;
        m_gain = static_cast<Q15>(
            (static_cast<std::int64_t>(start) * (m_release - m_position)) /
            m_release);
        ++m_position;
        if (m_position >= m_release) {
            m_stage = Stage::Idle;
            m_gain = 0;
        }
        break;
    }
    }
    return m_gain;
}

std::uint32_t Adsr::Render(Q15* gains, std::uint32_t frames) {
    if (gains == nullptr) return 0;
    std::uint32_t produced = 0;
    while (produced < frames && m_stage != Stage::Idle) {
        gains[produced++] = Next();
    }
    return produced;
}

void Biquad::Reset() {
    m_x1 = m_x2 = m_y1 = m_y2 = 0;
}

void Biquad::Set(Type type, std::uint32_t sample_rate, std::uint32_t cutoff_hz,
                 Q15 q) {
    if (sample_rate == 0) return;
    if (cutoff_hz > sample_rate / 2) cutoff_hz = sample_rate / 2;
    if (q <= 0) q = 23170; // 0.707 en Q15
    const Q15 omega = static_cast<Q15>(
        (static_cast<std::int64_t>(TWO_PI_Q15) * cutoff_hz) / sample_rate);
    const Q15 cosine = CosQ15(omega);
    const Q15 sine = SinQ15(omega);
    const std::int64_t alpha =
        (static_cast<std::int64_t>(sine) * Q15_ONE) / (2 * q);

    std::int64_t b0 = 0;
    std::int64_t b1 = 0;
    std::int64_t b2 = 0;
    std::int64_t a0 = Q15_ONE + alpha;
    std::int64_t a1 = -2 * cosine;
    std::int64_t a2 = Q15_ONE - alpha;
    switch (type) {
    case Type::LowPass:
        b0 = (Q15_ONE - cosine) / 2;
        b1 = Q15_ONE - cosine;
        b2 = b0;
        break;
    case Type::HighPass:
        b0 = (Q15_ONE + cosine) / 2;
        b1 = -(Q15_ONE + cosine);
        b2 = b0;
        break;
    case Type::BandPass:
        b0 = alpha;
        b1 = 0;
        b2 = -alpha;
        break;
    case Type::Notch:
        b0 = Q15_ONE;
        b1 = -2 * cosine;
        b2 = Q15_ONE;
        break;
    }
    const std::int64_t scale = (static_cast<std::int64_t>(1) << 20) / a0;
    m_b0 = static_cast<std::int32_t>(b0 * scale);
    m_b1 = static_cast<std::int32_t>(b1 * scale);
    m_b2 = static_cast<std::int32_t>(b2 * scale);
    m_a1 = static_cast<std::int32_t>(a1 * scale);
    m_a2 = static_cast<std::int32_t>(a2 * scale);
    Reset();
}

Q15 Biquad::Process(Q15 sample) {
    const std::int64_t accumulator =
        static_cast<std::int64_t>(m_b0) * sample +
        static_cast<std::int64_t>(m_b1) * m_x1 +
        static_cast<std::int64_t>(m_b2) * m_x2 -
        static_cast<std::int64_t>(m_a1) * m_y1 -
        static_cast<std::int64_t>(m_a2) * m_y2;
    const Q15 output = ClampQ15(accumulator >> 20);
    m_x2 = m_x1;
    m_x1 = sample;
    m_y2 = m_y1;
    m_y1 = output;
    return output;
}

void OnePole::SetCutoff(std::uint32_t sample_rate, std::uint32_t cutoff_hz) {
    if (sample_rate == 0) return;
    if (cutoff_hz > sample_rate / 2) cutoff_hz = sample_rate / 2;
    const Q15 omega = static_cast<Q15>(
        (static_cast<std::int64_t>(TWO_PI_Q15) * cutoff_hz) / sample_rate);
    m_coefficient = Q15_ONE - ExpQ15(-omega);
    if (m_coefficient < 0) m_coefficient = 0;
    if (m_coefficient > Q15_ONE) m_coefficient = Q15_ONE;
}

Q15 OnePole::Process(Q15 sample) {
    m_state += MulQ15(m_coefficient, sample - m_state);
    return m_state;
}

} // namespace aura::audio::math
