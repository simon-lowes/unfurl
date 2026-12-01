#pragma once

#include "TestHelpers.h"

#include <unfurl/SpectralAnalyser.h>

#include <cmath>
#include <vector>

namespace testing
{
    /** A signal's long-term band levels (dB density), averaged in the power domain over
        every analysis frame, skipping the first skipSeconds. */
    inline std::vector<double> bandLevels (const std::vector<float>& signal, double sampleRate, double skipSeconds = 0.0,
                                           std::size_t fftSize = 2048)
    {
        unfurl::SpectralAnalyser analyser;
        unfurl::SpectralAnalyser::Config c;
        c.sampleRate = sampleRate;
        c.fftSize = fftSize;
        analyser.prepare (c);

        const auto bands = analyser.layout().numBands();
        std::vector<double> sum (bands, 0.0);
        int frames = 0;
        const auto hop = analyser.hopSize();
        const auto skip = static_cast<std::size_t> (skipSeconds * sampleRate);

        for (std::size_t i = 0; i + hop <= signal.size(); i += hop)
        {
            if (analyser.push (signal.data() + i, hop) > 0 && i >= skip)
            {
                for (std::size_t b = 0; b < bands; ++b)
                    sum[b] += std::pow (10.0, analyser.frameLevels()[b] / 10.0);
                ++frames;
            }
        }

        for (auto& s : sum)
            s = 10.0 * std::log10 (std::max (s / std::max (frames, 1), 1.0e-30));

        return sum;
    }

    inline std::vector<float> bandCentres (double sampleRate, std::size_t fftSize = 2048)
    {
        unfurl::BandLayout layout;
        layout.prepare (sampleRate, fftSize, {});
        return layout.centresHz();
    }

    inline std::size_t nearestBand (const std::vector<float>& centres, float hz)
    {
        std::size_t best = 0;
        for (std::size_t b = 0; b < centres.size(); ++b)
            if (std::abs (std::log (centres[b] / hz)) < std::abs (std::log (centres[best] / hz)))
                best = b;
        return best;
    }
} // namespace testing
