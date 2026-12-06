#include "ProgrammeMaterial.h"
#include "TestHelpers.h"

#include <unfurl/Colour.h>
#include <unfurl/Fft.h>
#include <unfurl/ToneShaper.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>

using Catch::Matchers::WithinAbs;

namespace
{
    constexpr double rate = 48000.0;

    std::vector<float> colourise (std::vector<float> signal, float amount, unfurl::Colour* external = nullptr)
    {
        unfurl::Colour local;
        auto& colour = external != nullptr ? *external : local;
        colour.prepare (rate);
        colour.setAmount (amount);
        colour.reset();

        for (std::size_t i = 0; i < signal.size(); i += 256)
        {
            float* ch[] = { signal.data() + i };
            colour.process (ch, nullptr, 1, std::min<std::size_t> (256, signal.size() - i));
        }

        return signal;
    }

    /** Spectrum in dB relative to the strongest bin (Blackman-Harris window). */
    std::vector<double> spectrumDb (const float* x, std::size_t n)
    {
        unfurl::Fft fft (n);
        std::vector<float> in (n), out (n + 2);

        for (std::size_t i = 0; i < n; ++i)
        {
            const auto t = 2.0 * testing::pi * static_cast<double> (i) / static_cast<double> (n);
            in[i] = static_cast<float> (x[i] * (0.35875 - 0.48829 * std::cos (t) + 0.14128 * std::cos (2 * t) - 0.01168 * std::cos (3 * t)));
        }

        fft.forward (in.data(), out.data());
        std::vector<double> db (n / 2 + 1);
        double peak = 0.0;
        for (std::size_t k = 0; k <= n / 2; ++k)
        {
            db[k] = std::hypot (out[2 * k], out[2 * k + 1]);
            peak = std::max (peak, db[k]);
        }
        for (auto& d : db)
            d = 20.0 * std::log10 (std::max (d / peak, 1.0e-15));
        return db;
    }

    /** The strongest bin that is neither a harmonic of bin m (below Nyquist) nor DC: what
        aliasing (or anything else unwanted) puts in the spectrum, relative to the peak. */
    double worstNonHarmonicDb (const std::vector<double>& db, std::size_t m)
    {
        double worst = -300.0;
        for (std::size_t k = 8; k < db.size(); ++k)
        {
            const auto nearestHarmonic = static_cast<std::size_t> (std::llround (static_cast<double> (k) / m)) * m;
            const auto distance = k > nearestHarmonic ? k - nearestHarmonic : nearestHarmonic - k;
            if (nearestHarmonic > 0 && distance <= 4)
                continue;
            worst = std::max (worst, db[k]);
        }
        return worst;
    }

    /** The plain way: tanh at the base rate, no oversampling (to show the test can see aliasing). */
    std::vector<float> naiveSaturation (std::vector<float> signal, double driveDb)
    {
        const auto g = std::pow (10.0, driveDb / 20.0);
        for (auto& s : signal)
            s = static_cast<float> (std::tanh (g * s) / g);
        return signal;
    }
}

TEST_CASE ("The saturation curve is unity at low level and rounds off loud signals", "[colour]")
{
    for (double bias : { 0.0, 0.2 })
    {
        REQUIRE_THAT (unfurl::Colour::saturate (0.0, 8.0, bias), WithinAbs (0.0, 1.0e-12));
        REQUIRE_THAT (unfurl::Colour::saturate (1.0e-4, 8.0, bias) / 1.0e-4, WithinAbs (1.0, 1.0e-3));
        REQUIRE (std::abs (unfurl::Colour::saturate (0.5, 8.0, bias)) < 0.5);
    }

    // The bias makes it asymmetric (even harmonics).
    REQUIRE (std::abs (unfurl::Colour::saturate (0.3, 8.0, 0.2) + unfurl::Colour::saturate (-0.3, 8.0, 0.2)) > 1.0e-3);
}

TEST_CASE ("Colour 0 is an exact bypass", "[colour]")
{
    const auto input = testing::pinkNoise (48000, 3, 0.3f);
    const auto out = colourise (input, 0.0f);
    for (std::size_t i = 0; i < input.size(); ++i)
        REQUIRE (out[i] == input[i]);
}

TEST_CASE ("Colour keeps the level where it was", "[colour][level]")
{
    const auto amount = GENERATE (0.25f, 0.5f, 1.0f);
    const auto which = GENERATE (0, 1);

    // Pink noise from the generator carries a lot below 5 Hz, which Colour's DC blocker takes
    // out; real audio doesn't, so the test signal is high-passed at 20 Hz first.
    auto input = which == 0 ? testing::pinkNoise (static_cast<std::size_t> (rate * 6), 9, 0.25f)
                            : testing::programme::mix (rate, 6.0);
    unfurl::Biquad highPass;
    highPass.setCoefficients (unfurl::Biquad::highPass (rate, 20.0));
    highPass.process (input.data(), input.size());
    const auto out = colourise (input, amount);

    const auto skip = static_cast<std::size_t> (rate * 2);
    const auto change = testing::toDb (testing::rms (out.data() + skip, out.size() - skip) / testing::rms (input.data() + skip, input.size() - skip));
    INFO ((which == 0 ? "pink noise" : "mix") << " at Colour " << amount << ": level change " << change << " dB");
    REQUIRE (std::abs (change) < 0.5);
}

TEST_CASE ("Colour's saturation is alias-free (measured)", "[colour][aliasing]")
{
    // Tones on odd bins of a 32768-point FFT, so no alias can land on a harmonic: one in each
    // band, the top one high enough that its harmonics fold many times at the base rate.
    const std::size_t n = 32768;
    const auto bin = GENERATE (std::size_t { 69 }, std::size_t { 1365 }, std::size_t { 3413 });
    const auto f = static_cast<double> (bin) * rate / static_cast<double> (n);

    auto tone = testing::sine (n * 3, f, rate, 0.7f);
    const auto out = colourise (tone, 1.0f);
    const auto db = spectrumDb (out.data() + n * 2, n);
    const auto worst = worstNonHarmonicDb (db, bin);

    // The same tone through a plain tanh at the base rate, at the same drive.
    const auto naive = naiveSaturation (tone, unfurl::Colour::maxDriveDb);
    const auto naiveWorst = worstNonHarmonicDb (spectrumDb (naive.data() + n * 2, n), bin);

    // What remains at the top is harmonics landing just above the base rate's Nyquist, in
    // the half-band's transition band: still below a 16-bit noise floor.
    INFO (f << " Hz: worst non-harmonic " << worst << " dB (plain tanh: " << naiveWorst << " dB)");
    REQUIRE (worst < -90.0);

    // The measurement sees aliasing where it is: the plain version of the high tones aliases.
    if (f > 2000.0)
        REQUIRE (naiveWorst > -80.0);
}

TEST_CASE ("Colour adds harmonics, more in the low band than the top", "[colour]")
{
    const std::size_t n = 32768;
    const auto harmonicLevel = [&] (std::size_t bin)
    {
        auto tone = testing::sine (n * 3, static_cast<double> (bin) * rate / static_cast<double> (n), rate, 0.5f);
        const auto db = spectrumDb (colourise (tone, 0.6f).data() + n * 2, n);
        // The louder of the second and third harmonics.
        return std::max (db[bin * 2], db[bin * 3]);
    };

    const auto low = harmonicLevel (69);     // 101 Hz
    const auto top = harmonicLevel (2731);   // 4 kHz
    INFO ("low band harmonics " << low << " dB, top band " << top << " dB");
    REQUIRE (low > -40.0);
    REQUIRE (top < low - 10.0);
}

TEST_CASE ("The dry path stays phase-aligned, so mixing never combs", "[colour][mix]")
{
    const auto input = testing::pinkNoise (static_cast<std::size_t> (rate * 3), 4, 0.05f);

    // At a very low level the saturation is linear, so wet and dry differ only in phase if
    // they differ at all: half and half must then be the same as all wet.
    const auto render = [&] (float mix)
    {
        unfurl::ToneShaper shaper;
        shaper.prepare (rate, 512, 1);
        unfurl::ToneShaperParameters p;
        p.amount = 0.0f;
        p.colour = 0.02f;
        p.mix = mix;
        shaper.setParameters (p);
        shaper.reset();

        auto out = input;
        for (std::size_t i = 0; i < out.size(); i += 512)
        {
            float* ch[] = { out.data() + i };
            shaper.process (ch, 1, static_cast<int> (std::min<std::size_t> (512, out.size() - i)));
        }
        return out;
    };

    const auto wet = render (1.0f);
    const auto half = render (0.5f);

    double diff = 0.0, ref = 0.0;
    for (std::size_t i = static_cast<std::size_t> (rate); i < wet.size(); ++i)
    {
        diff += (wet[i] - half[i]) * (wet[i] - half[i]);
        ref += wet[i] * wet[i];
    }

    INFO ("wet against half-mix: " << 10.0 * std::log10 (diff / ref) << " dB");
    REQUIRE (10.0 * std::log10 (diff / ref) < -55.0);
}

TEST_CASE ("Turning Colour on and off crossfades without clicks", "[colour]")
{
    unfurl::Colour colour;
    colour.prepare (rate);
    colour.setAmount (0.0f);
    colour.reset();

    auto signal = testing::sine (static_cast<std::size_t> (rate), 200.0, rate, 0.3f);
    for (std::size_t i = 0; i < signal.size(); i += 64)
    {
        if (i == 9600)
            colour.setAmount (0.5f);
        if (i == 28800)
            colour.setAmount (0.0f);

        float* ch[] = { signal.data() + i };
        colour.process (ch, nullptr, 1, std::min<std::size_t> (64, signal.size() - i));
    }

    // No sample-to-sample jump bigger than the sine's own steepest step, plus a little.
    const auto maxStep = 0.3 * 2.0 * testing::pi * 200.0 / rate;
    for (std::size_t i = 1; i < signal.size(); ++i)
        REQUIRE (std::abs (signal[i] - signal[i - 1]) < maxStep * 1.5);

    REQUIRE_FALSE (colour.isActive());
}

TEST_CASE ("Colour does not allocate while it runs", "[colour][realtime]")
{
    unfurl::Colour colour;
    colour.prepare (rate);
    colour.setAmount (0.7f);

    auto left = testing::pinkNoise (8192, 1, 0.3f), right = left, dl = left, dr = left;

    testing::AllocationCounter counter;
    for (std::size_t i = 0; i < left.size(); i += 256)
    {
        float* wet[] = { left.data() + i, right.data() + i };
        float* dry[] = { dl.data() + i, dr.data() + i };
        colour.process (wet, dry, 2, std::min<std::size_t> (256, left.size() - i));
    }
    REQUIRE (counter.count() == 0);
}

TEST_CASE ("Colour on two channels gives each exactly the one-channel output", "[colour]")
{
    // Two channels run side by side (Colour::colourPair, linearPair); one channel runs alone
    // (colourSample, linearSample). With silence on the other channel the linked loudness
    // match sees exactly the mono render's powers (silence stays exactly zero through every
    // stage), so the signal's channel must equal the mono render to the bit, wet and dry,
    // through the on-ramp and at full blend, whichever side it is on.
    for (const auto amount : { 0.05f, 0.4f, 1.0f })
        for (const std::size_t side : { 0, 1 })
        {
            const auto signal = testing::programme::mix (rate, 1.0);
            const std::vector<float> silence (signal.size(), 0.0f);

            unfurl::Colour mono, stereo;
            for (auto* c : { &mono, &stereo })
            {
                c->prepare (rate);
                c->setAmount (amount);
            }

            auto monoWet = signal, monoDry = signal;
            std::vector<float> wet[2] = { silence, silence }, dry[2] = { silence, silence };
            wet[side] = signal;
            dry[side] = signal;

            for (std::size_t i = 0; i < signal.size(); i += 300)
            {
                const auto n = std::min<std::size_t> (300, signal.size() - i);
                float* mw[] = { monoWet.data() + i };
                float* md[] = { monoDry.data() + i };
                mono.process (mw, md, 1, n);

                float* sw[] = { wet[0].data() + i, wet[1].data() + i };
                float* sd[] = { dry[0].data() + i, dry[1].data() + i };
                stereo.process (sw, sd, 2, n);
            }

            CAPTURE (amount, side);
            REQUIRE (wet[side] == monoWet);
            REQUIRE (dry[side] == monoDry);
            REQUIRE (wet[1 - side] == silence);
            REQUIRE (dry[1 - side] == silence);
        }
}
