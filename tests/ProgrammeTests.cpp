#include "ProgrammeMaterial.h"
#include "SpectrumHelpers.h"

#include <unfurl/ToneShaper.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <string>

namespace
{
    struct Source
    {
        std::string name;
        std::vector<float> signal;
    };

    /** How far a balance is from the target's shape: RMS of the level-normalised difference
        over the bands from 40 Hz to 16 kHz, in dB. */
    double distanceFromTarget (const std::vector<double>& levels, const std::vector<float>& target, const std::vector<float>& centres)
    {
        std::vector<double> d;
        for (std::size_t b = 0; b < levels.size(); ++b)
            if (centres[b] >= 40.0f && centres[b] <= 16000.0f)
                d.push_back (levels[b] - target[b]);

        double mean = 0.0;
        for (auto x : d)
            mean += x;
        mean /= static_cast<double> (d.size());

        double sum = 0.0;
        for (auto x : d)
            sum += (x - mean) * (x - mean);
        return std::sqrt (sum / static_cast<double> (d.size()));
    }
}

TEST_CASE ("Programme material moves towards the target, smoothly and safely", "[apply][behaviour][programme]")
{
    const double rate = 48000.0;
    const double seconds = 12.0;

    const auto index = GENERATE (0, 1, 2, 3);
    const Source sources[] = {
        { "drums", testing::programme::drums (rate, seconds) },
        { "bass", testing::programme::bass (rate, seconds) },
        { "vocal", testing::programme::vocal (rate, seconds) },
        { "mix", testing::programme::mix (rate, seconds) },
    };
    const auto& source = sources[index];

    unfurl::ToneShaper shaper;
    shaper.prepare (rate, 512, 1);
    unfurl::ToneShaperParameters p;
    p.amount = 0.6f;
    shaper.setParameters (p);
    shaper.reset();

    auto out = source.signal;
    double largestStepDb = 0.0;
    std::vector<float> lastGains;
    std::size_t lastFrame = 0;

    for (std::size_t i = 0; i < out.size(); i += 512)
    {
        float* ch[] = { out.data() + i };
        shaper.process (ch, 1, static_cast<int> (std::min<std::size_t> (512, out.size() - i)));

        // Gains move gently from one frame to the next, after the first second.
        const auto& core = shaper.activeSpectral().core();
        if (shaper.activeSpectral().framesProcessed() != lastFrame)
        {
            lastFrame = shaper.activeSpectral().framesProcessed();
            if (! lastGains.empty() && static_cast<double> (i) > rate)
                for (std::size_t b = 0; b < lastGains.size(); ++b)
                    largestStepDb = std::max (largestStepDb, static_cast<double> (std::abs (core.bandGainsDb()[b] - lastGains[b])));
            lastGains = core.bandGainsDb();
        }
    }

    for (auto s : out)
        REQUIRE (std::isfinite (s));

    const auto latency = static_cast<std::size_t> (shaper.latencySamples());
    const std::vector<float> aligned (out.begin() + static_cast<std::ptrdiff_t> (latency), out.end());

    const auto centres = testing::bandCentres (rate);
    const auto& target = shaper.activeSpectral().core().targetCurve().bandsDb();
    const auto before = distanceFromTarget (testing::bandLevels (source.signal, rate, 2.0), target, centres);
    const auto after = distanceFromTarget (testing::bandLevels (aligned, rate, 2.0), target, centres);

    const auto levelChange = testing::toDb (testing::rms (aligned) / testing::rms (source.signal));
    const auto peakIn = *std::max_element (source.signal.begin(), source.signal.end(), [] (float a, float b) { return std::abs (a) < std::abs (b); });
    const auto peakOut = *std::max_element (aligned.begin(), aligned.end(), [] (float a, float b) { return std::abs (a) < std::abs (b); });

    INFO (source.name << ": distance from target " << before << " dB -> " << after << " dB; level change " << levelChange
                      << " dB; largest gain step per frame " << largestStepDb << " dB; peaks " << peakIn << " -> " << peakOut);

    REQUIRE (after < before - 1.0);
    REQUIRE (std::abs (levelChange) < 6.0);
    REQUIRE (largestStepDb < 1.5);
    REQUIRE (std::abs (peakOut) < 4.0f * std::abs (peakIn));
}
