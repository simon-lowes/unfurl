#include "TestHelpers.h"

#include <unfurl/Fft.h>
#include <unfurl/Oversampler.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <array>
#include <cmath>

using Catch::Matchers::WithinAbs;

namespace
{
    /** Magnitude spectrum in dB (Blackman-Harris window, normalised so a full-scale sine's
        peak bin reads 0 dB). */
    std::vector<double> spectrumDb (const std::vector<double>& x)
    {
        const auto n = x.size();
        unfurl::Fft fft (n);
        std::vector<float> in (n), out (n + 2);
        double sumW = 0.0;

        for (std::size_t i = 0; i < n; ++i)
        {
            const auto t = 2.0 * testing::pi * static_cast<double> (i) / static_cast<double> (n);
            const auto w = 0.35875 - 0.48829 * std::cos (t) + 0.14128 * std::cos (2 * t) - 0.01168 * std::cos (3 * t);
            in[i] = static_cast<float> (x[i] * w);
            sumW += w;
        }

        fft.forward (in.data(), out.data());
        std::vector<double> db (n / 2 + 1);
        for (std::size_t k = 0; k <= n / 2; ++k)
            db[k] = 20.0 * std::log10 (std::max (std::hypot (out[2 * k], out[2 * k + 1]) * 2.0 / sumW, 1.0e-12));
        return db;
    }
}

TEST_CASE ("Half-band coefficients are stable allpass coefficients, rising", "[oversampling]")
{
    const auto c = unfurl::halfband::designCoefficients (12, 0.04);
    REQUIRE (c.size() == 12);
    for (std::size_t i = 0; i < c.size(); ++i)
    {
        REQUIRE (c[i] > 0.0);
        REQUIRE (c[i] < 1.0);
        if (i > 0)
            REQUIRE (c[i] > c[i - 1]);
    }
    REQUIRE_THROWS (unfurl::halfband::designCoefficients (0, 0.1));
    REQUIRE_THROWS (unfurl::halfband::designCoefficients (4, 0.6));
}

TEST_CASE ("Upsampling by two keeps the passband flat and rejects the image", "[oversampling]")
{
    unfurl::halfband::Upsampler2x up;
    up.setCoefficients (unfurl::halfband::designCoefficients (12, 0.04));

    // A 15 kHz tone at 48 kHz: its image after upsampling to 96 kHz is at 81 kHz.
    const std::size_t n = 16384;
    const double rate = 48000.0, f = 48000.0 * 2.0 * 2560.0 / 16384.0;   // on a bin at 96 kHz
    std::vector<double> high (n);
    for (std::size_t i = 0; i < n / 2; ++i)
        up.process (std::sin (2.0 * testing::pi * f * static_cast<double> (i) / rate), high[2 * i], high[2 * i + 1]);

    // Again, with the filters settled.
    for (std::size_t i = 0; i < n / 2; ++i)
        up.process (std::sin (2.0 * testing::pi * f * static_cast<double> (i + n / 2) / rate), high[2 * i], high[2 * i + 1]);

    const auto db = spectrumDb (high);
    const auto bin = static_cast<std::size_t> (std::round (f / (2.0 * rate) * static_cast<double> (n)));
    const auto image = n / 2 - bin;

    REQUIRE_THAT (db[bin], WithinAbs (0.0, 0.05));
    INFO ("image at " << db[image] << " dB");
    REQUIRE (db[image] < -100.0);
}

TEST_CASE ("Four-times oversampling round trip is transparent in the audio band", "[oversampling]")
{
    for (double f : { 100.0, 1000.0, 10000.0, 19000.0 })
    {
        unfurl::Oversampler4x os;
        const double rate = 48000.0;
        const std::size_t n = 48000;
        std::vector<float> out (n);
        double inPower = 0.0, outPower = 0.0;

        for (std::size_t i = 0; i < n; ++i)
        {
            const auto x = static_cast<float> (0.5 * std::sin (2.0 * testing::pi * f * static_cast<double> (i) / rate));
            std::array<double, 4> high {};
            os.up (x, high);
            out[i] = os.down (high);

            if (i > 4800)
            {
                inPower += static_cast<double> (x) * x;
                outPower += static_cast<double> (out[i]) * out[i];
            }
        }

        INFO (f << " Hz");
        REQUIRE_THAT (10.0 * std::log10 (outPower / inPower), WithinAbs (0.0, 0.01));
    }
}

TEST_CASE ("Downsampling rejects what would alias", "[oversampling]")
{
    // A tone at 70 kHz at the 96 kHz-rate side of the first stage would fold to 26 kHz...
    // at 4x (192 kHz), a 120 kHz tone folds to 72 kHz, then to 24 kHz. Check the whole
    // chain: content above 28 kHz at four times the rate must not come back.
    unfurl::Oversampler4x os;
    const double highRate = 192000.0;
    const std::size_t n = 16384;
    std::vector<double> out (n);

    for (const double f : { 30000.0, 60000.0, 90000.0 })
    {
        os.reset();
        for (std::size_t i = 0; i < n * 2; ++i)
        {
            std::array<double, 4> high {};
            for (std::size_t j = 0; j < 4; ++j)
                high[j] = std::sin (2.0 * testing::pi * f * static_cast<double> (i * 4 + j) / highRate);
            const auto y = os.down (high);
            if (i >= n)
                out[i - n] = y;
        }

        double peak = 0.0;
        for (auto y : out)
            peak = std::max (peak, std::abs (y));

        INFO (f << " Hz at 192 kHz leaks at " << testing::toDb (peak) << " dB");
        REQUIRE (testing::toDb (peak) < -95.0);
    }
}

TEST_CASE ("Oversampling two channels at once gives exactly what one at a time gives", "[oversampling]")
{
    unfurl::Oversampler4x a, b, pairA, pairB;

    for (int i = 0; i < 4000; ++i)
    {
        const auto x = static_cast<float> (0.7 * std::sin (0.031 * i) + 0.2 * std::sin (1.9 * i));
        const auto w = static_cast<float> (0.5 * std::cos (0.17 * i) - 0.3 * std::sin (2.7 * i));

        std::array<double, 4> ha {}, hb {}, pa {}, pb {};
        a.up (x, ha);
        b.up (w, hb);
        unfurl::Oversampler4x::upPair (pairA, x, pa, pairB, w, pb);
        REQUIRE (pa == ha);
        REQUIRE (pb == hb);

        // Something non-linear between, as Colour does, then back down.
        for (auto* h : { &ha, &hb, &pa, &pb })
            for (auto& s : *h)
                s = std::tanh (2.0 * s);

        float da = 0.0f, db = 0.0f;
        unfurl::Oversampler4x::downPair (pairA, pa, da, pairB, pb, db);
        REQUIRE (da == a.down (ha));
        REQUIRE (db == b.down (hb));
    }
}
