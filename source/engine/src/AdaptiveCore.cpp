#include <unfurl/AdaptiveCore.h>

#include <unfurl/Decibels.h>

#include <algorithm>

namespace unfurl
{
    void AdaptiveCore::prepare (double sampleRate, std::size_t fftSize, const BandLayout::Config& config, const float* hannWindow)
    {
        bands.prepare (sampleRate, fftSize, config);
        analysis.prepare (bands, hannWindow);
        follower.prepare (bands.numBands(), sampleRate / static_cast<double> (fftSize / 4));
        // Mean band density, dB re 1 per Hz: about -85 dBFS of broadband signal at 48 kHz.
        follower.setGate (-130.0f);
        target.prepare (bands);
        std::vector<float> widths (bands.numBands());
        for (std::size_t b = 0; b < widths.size(); ++b)
            widths[b] = bands.bandwidthHz (b);
        gainComputer.prepare (widths);

        frameDb.assign (bands.numBands(), -150.0f);
        binGainsDb.assign (bands.numBins(), 0.0f);
        binGainsLinear.assign (bands.numBins(), 1.0f);
    }

    void AdaptiveCore::reset() noexcept
    {
        follower.reset();
        gainComputer.reset();
        std::fill (frameDb.begin(), frameDb.end(), -150.0f);
        std::fill (binGainsDb.begin(), binGainsDb.end(), 0.0f);
        std::fill (binGainsLinear.begin(), binGainsLinear.end(), 1.0f);
    }

    void AdaptiveCore::update() noexcept
    {
        analysis.finish (frameDb.data());
        follower.process (frameDb.data());

        // Until there is something to measure the gains stay at 0 dB.
        if (! follower.hasLevels())
            return;

        gainComputer.process (follower.levels().data(), target.bandsDb().data());
        bands.bandGainsToBinGains (gainComputer.gainsDb().data(), binGainsDb.data());

        for (std::size_t k = 0; k < binGainsDb.size(); ++k)
            binGainsLinear[k] = dbToGain (binGainsDb[k]);
    }
} // namespace unfurl
