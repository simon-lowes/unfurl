#pragma once

#include <unfurl/Decibels.h>

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>

namespace unfurl
{
    /** A biquad filter (transposed direct form II, double-precision state) with Robert
        Bristow-Johnson's cookbook designs. Coefficients are normalised so a0 = 1. */
    class Biquad
    {
    public:
        struct Coefficients
        {
            double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;

            /** The response at a frequency, as a complex gain. */
            std::complex<double> response (double hz, double sampleRate) const noexcept
            {
                const auto w = 2.0 * pi * hz / sampleRate;
                const std::complex<double> z1 = std::polar (1.0, -w);
                const auto z2 = z1 * z1;
                return (b0 + b1 * z1 + b2 * z2) / (1.0 + a1 * z1 + a2 * z2);
            }

            double magnitudeDb (double hz, double sampleRate) const noexcept
            {
                return 20.0 * std::log10 (std::max (std::abs (response (hz, sampleRate)), 1.0e-30));
            }
        };

        static Coefficients lowPass (double sampleRate, double hz, double q = 0.7071067811865476) noexcept
        {
            const auto w = 2.0 * pi * hz / sampleRate;
            const auto alpha = std::sin (w) / (2.0 * q);
            const auto c = std::cos (w);
            const auto a0 = 1.0 + alpha;
            return { (1.0 - c) * 0.5 / a0, (1.0 - c) / a0, (1.0 - c) * 0.5 / a0, -2.0 * c / a0, (1.0 - alpha) / a0 };
        }

        static Coefficients highPass (double sampleRate, double hz, double q = 0.7071067811865476) noexcept
        {
            const auto w = 2.0 * pi * hz / sampleRate;
            const auto alpha = std::sin (w) / (2.0 * q);
            const auto c = std::cos (w);
            const auto a0 = 1.0 + alpha;
            return { (1.0 + c) * 0.5 / a0, -(1.0 + c) / a0, (1.0 + c) * 0.5 / a0, -2.0 * c / a0, (1.0 - alpha) / a0 };
        }

        static Coefficients allPass (double sampleRate, double hz, double q = 0.7071067811865476) noexcept
        {
            const auto w = 2.0 * pi * hz / sampleRate;
            const auto alpha = std::sin (w) / (2.0 * q);
            const auto c = std::cos (w);
            const auto a0 = 1.0 + alpha;
            return { (1.0 - alpha) / a0, -2.0 * c / a0, 1.0, -2.0 * c / a0, (1.0 - alpha) / a0 };
        }

        static Coefficients peak (double sampleRate, double hz, double q, double gainDb) noexcept
        {
            const auto a = std::pow (10.0, gainDb / 40.0);
            const auto w = 2.0 * pi * hz / sampleRate;
            const auto alpha = std::sin (w) / (2.0 * q);
            const auto c = std::cos (w);
            const auto a0 = 1.0 + alpha / a;
            return { (1.0 + alpha * a) / a0, -2.0 * c / a0, (1.0 - alpha * a) / a0, -2.0 * c / a0, (1.0 - alpha / a) / a0 };
        }

        static Coefficients lowShelf (double sampleRate, double hz, double gainDb, double slope = 1.0) noexcept
        {
            const auto w = 2.0 * pi * hz / sampleRate;
            return lowShelfAt (std::cos (w), std::sin (w), gainDb, slope);
        }

        /** lowShelf() with cos (w) and sin (w) of its frequency already worked out (the same
            arithmetic, so the same coefficients), for callers that change only the gain. */
        static Coefficients lowShelfAt (double cosW, double sinW, double gainDb, double slope = 1.0) noexcept
        {
            const auto a = std::pow (10.0, gainDb / 40.0);
            const auto c = cosW;
            const auto alpha = sinW / 2.0 * std::sqrt ((a + 1.0 / a) * (1.0 / slope - 1.0) + 2.0);
            const auto sa = 2.0 * std::sqrt (a) * alpha;
            const auto a0 = (a + 1.0) + (a - 1.0) * c + sa;
            return { a * ((a + 1.0) - (a - 1.0) * c + sa) / a0, 2.0 * a * ((a - 1.0) - (a + 1.0) * c) / a0,
                     a * ((a + 1.0) - (a - 1.0) * c - sa) / a0, -2.0 * ((a - 1.0) + (a + 1.0) * c) / a0,
                     ((a + 1.0) + (a - 1.0) * c - sa) / a0 };
        }

        static Coefficients highShelf (double sampleRate, double hz, double gainDb, double slope = 1.0) noexcept
        {
            const auto w = 2.0 * pi * hz / sampleRate;
            return highShelfAt (std::cos (w), std::sin (w), gainDb, slope);
        }

        /** highShelf() with cos (w) and sin (w) already worked out (see lowShelfAt()). */
        static Coefficients highShelfAt (double cosW, double sinW, double gainDb, double slope = 1.0) noexcept
        {
            const auto a = std::pow (10.0, gainDb / 40.0);
            const auto c = cosW;
            const auto alpha = sinW / 2.0 * std::sqrt ((a + 1.0 / a) * (1.0 / slope - 1.0) + 2.0);
            const auto sa = 2.0 * std::sqrt (a) * alpha;
            const auto a0 = (a + 1.0) - (a - 1.0) * c + sa;
            return { a * ((a + 1.0) + (a - 1.0) * c + sa) / a0, -2.0 * a * ((a - 1.0) + (a + 1.0) * c) / a0,
                     a * ((a + 1.0) + (a - 1.0) * c - sa) / a0, 2.0 * ((a - 1.0) - (a + 1.0) * c) / a0,
                     ((a + 1.0) - (a - 1.0) * c - sa) / a0 };
        }

        void setCoefficients (const Coefficients& c) noexcept { coeffs = c; }
        const Coefficients& coefficients() const noexcept { return coeffs; }

        void reset() noexcept { s1 = s2 = 0.0; }

        /** The filter's two state values, for code that runs filters side by side (it must
            do exactly the arithmetic process() does). */
        struct State
        {
            double s1 = 0.0, s2 = 0.0;
        };

        State state() const noexcept { return { s1, s2 }; }
        void setState (State s) noexcept
        {
            s1 = s.s1;
            s2 = s.s2;
        }

        float process (float x) noexcept
        {
            const double in = x;
            const auto y = coeffs.b0 * in + s1;
            s1 = coeffs.b1 * in - coeffs.a1 * y + s2;
            s2 = coeffs.b2 * in - coeffs.a2 * y;
            return static_cast<float> (y);
        }

        void process (float* data, std::size_t n) noexcept
        {
            for (std::size_t i = 0; i < n; ++i)
                data[i] = process (data[i]);
        }

    private:
        Coefficients coeffs;
        double s1 = 0.0, s2 = 0.0;
    };
} // namespace unfurl
