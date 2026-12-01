#pragma once

#include "TestHelpers.h"

#include <unfurl/Biquad.h>

#include <cmath>
#include <random>
#include <vector>

namespace testing
{
    /** Synthetic stand-ins for real programme material, so behaviour can be checked
        without shipping recordings. Not meant to sound real, only to have the spectral and
        dynamic shape of each kind of source. */
    namespace programme
    {
        /** Kick, snare and hats at 120 bpm: decaying sine sweeps and filtered noise bursts. */
        inline std::vector<float> drums (double rate, double seconds, unsigned seed = 1)
        {
            const auto n = static_cast<std::size_t> (rate * seconds);
            std::vector<float> out (n, 0.0f);
            std::mt19937 rng (seed);
            std::normal_distribution<float> noise (0.0f, 1.0f);
            const auto beat = static_cast<std::size_t> (rate * 0.5);

            unfurl::Biquad snareFilter, hatFilter;
            snareFilter.setCoefficients (unfurl::Biquad::peak (rate, 1800.0, 0.8, 9.0));
            hatFilter.setCoefficients (unfurl::Biquad::highPass (rate, 7000.0));

            for (std::size_t i = 0; i < n; ++i)
            {
                const auto inBeat = i % beat;
                const auto beatIndex = i / beat;
                const auto t = static_cast<double> (inBeat) / rate;

                double s = 0.0;

                if (beatIndex % 2 == 0)   // kick: 120 Hz falling to 45 Hz
                {
                    const auto phase = 2.0 * pi * (45.0 * t + 75.0 * 0.03 * (1.0 - std::exp (-t / 0.03)));
                    s += 0.9 * std::sin (phase) * std::exp (-t / 0.18);
                }
                else                      // snare: tone and noise
                {
                    s += 0.3 * std::sin (2.0 * pi * 190.0 * t) * std::exp (-t / 0.08);
                    s += 0.35 * snareFilter.process (noise (rng)) * std::exp (-t / 0.12);
                }

                // Hats on every eighth.
                const auto eighth = beat / 2;
                const auto th = static_cast<double> (i % eighth) / rate;
                s += 0.15 * hatFilter.process (noise (rng)) * std::exp (-th / 0.04);

                out[i] = static_cast<float> (s);
            }

            return out;
        }

        /** A bass line: a band-limited sawtooth through a gentle low-pass, notes every half second. */
        inline std::vector<float> bass (double rate, double seconds)
        {
            const auto n = static_cast<std::size_t> (rate * seconds);
            std::vector<float> out (n, 0.0f);
            const double notes[] = { 55.0, 55.0, 65.4, 73.4, 49.0, 55.0, 82.4, 73.4 };
            unfurl::Biquad lp;
            lp.setCoefficients (unfurl::Biquad::lowPass (rate, 900.0, 0.9));
            double phase = 0.0;

            for (std::size_t i = 0; i < n; ++i)
            {
                const auto note = static_cast<std::size_t> (static_cast<double> (i) / (rate * 0.5)) % 8;
                const auto f = notes[note];
                const auto t = std::fmod (static_cast<double> (i) / rate, 0.5);
                phase += f / rate;

                double s = 0.0;
                for (int h = 1; f * h < rate * 0.45 && h < 40; ++h)
                    s += std::sin (2.0 * pi * h * phase) / h;

                out[i] = lp.process (static_cast<float> (0.35 * s * (0.6 + 0.4 * std::exp (-t / 0.15))));
            }

            return out;
        }

        /** A sung-vowel stand-in: a harmonic series with vibrato through three formant peaks,
            phrases with gaps between them. */
        inline std::vector<float> vocal (double rate, double seconds)
        {
            const auto n = static_cast<std::size_t> (rate * seconds);
            std::vector<float> source (n, 0.0f);
            double phase = 0.0;

            for (std::size_t i = 0; i < n; ++i)
            {
                const auto t = static_cast<double> (i) / rate;
                const auto f = 220.0 * (1.0 + 0.01 * std::sin (2.0 * pi * 5.5 * t));
                phase += f / rate;
                const auto envelope = std::fmod (t, 2.0) < 1.6 ? 1.0 : 0.0;

                double s = 0.0;
                for (int h = 1; f * h < rate * 0.45 && h < 60; ++h)
                    s += std::sin (2.0 * pi * h * phase) / h;

                source[i] = static_cast<float> (0.2 * s * envelope);
            }

            unfurl::Biquad f1, f2, f3, presence;
            f1.setCoefficients (unfurl::Biquad::peak (rate, 700.0, 4.0, 15.0));
            f2.setCoefficients (unfurl::Biquad::peak (rate, 1200.0, 5.0, 12.0));
            f3.setCoefficients (unfurl::Biquad::peak (rate, 2600.0, 5.0, 10.0));
            presence.setCoefficients (unfurl::Biquad::highPass (rate, 120.0));

            for (auto& s : source)
                s = presence.process (f3.process (f2.process (f1.process (s)))) * 0.25f;

            return source;
        }

        /** A mix: all three together. */
        inline std::vector<float> mix (double rate, double seconds)
        {
            auto out = drums (rate, seconds);
            const auto b = bass (rate, seconds);
            const auto v = vocal (rate, seconds);

            for (std::size_t i = 0; i < out.size(); ++i)
                out[i] = 0.6f * out[i] + 0.6f * b[i] + 0.8f * v[i];

            return out;
        }
    } // namespace programme
} // namespace testing
