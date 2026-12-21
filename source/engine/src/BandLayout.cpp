#include <unfurl/BandLayout.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace unfurl
{
    float BandLayout::hzToErbRate (float hz) noexcept
    {
        return 21.4f * std::log10 (1.0f + 0.00437f * hz);
    }

    float BandLayout::erbRateToHz (float erb) noexcept
    {
        return (std::pow (10.0f, erb / 21.4f) - 1.0f) / 0.00437f;
    }

    void BandLayout::prepare (double sampleRate, std::size_t fftSize, const Config& config)
    {
        if (config.numBands < 2 || ! std::isfinite (sampleRate) || sampleRate <= 0.0
            || ! std::isfinite (static_cast<float> (sampleRate))
            || ! std::isfinite (config.lowHz) || ! std::isfinite (config.highHz)
            || config.lowHz <= 0.0f || config.highHz <= config.lowHz || fftSize < 4
            || sampleRate * 0.5 * 0.98 <= static_cast<double> (config.lowHz))
            throw std::invalid_argument ("BandLayout needs at least two bands over a valid range");

        const auto nyquist = static_cast<float> (sampleRate * 0.5);
        const auto bands = config.numBands;
        const auto lowErb = hzToErbRate (config.lowHz);
        const auto highErb = hzToErbRate (std::min (config.highHz, nyquist * 0.98f));
        const auto step = (highErb - lowErb) / static_cast<float> (bands - 1);

        if (! std::isfinite (step) || step <= 0.0f)
            throw std::invalid_argument ("BandLayout needs a positive ERB step");

        rate = sampleRate;
        size = fftSize;
        binCount = fftSize / 2 + 1;

        centres.assign (bands, 0.0f);
        centresErb.assign (bands, 0.0f);
        lowerEdges.assign (bands, 0.0f);
        upperEdges.assign (bands, 0.0f);

        for (std::size_t b = 0; b < bands; ++b)
        {
            centresErb[b] = lowErb + step * static_cast<float> (b);
            centres[b] = erbRateToHz (centresErb[b]);
        }

        for (std::size_t b = 0; b < bands; ++b)
        {
            lowerEdges[b] = erbRateToHz (centresErb[b] - step);
            upperEdges[b] = std::min (nyquist, erbRateToHz (centresErb[b] + step));
        }

        lowerEdges[0] = std::max (0.0f, lowerEdges[0]);

        // The triangle of band b at a frequency, on the ERB-rate scale.
        const auto triangle = [&] (std::size_t b, float hz)
        {
            const auto e = hzToErbRate (hz);
            const auto d = std::abs (e - centresErb[b]) / step;
            return std::max (0.0f, 1.0f - d);
        };

        // Analysis weights: the band's triangle times each bin's linear-interpolation hat
        // (from the bin below to the bin above), integrated numerically.
        const auto binHz = binWidthHz();
        constexpr int stepsPerBin = 16;

        firstBin.assign (bands, 0);
        weightStart.assign (bands, 0);
        weightCount.assign (bands, 0);
        weightSums.assign (bands, 0.0f);
        weights.clear();

        for (std::size_t b = 0; b < bands; ++b)
        {
            const auto lo = lowerEdges[b];
            const auto hi = upperEdges[b];
            const auto kFirst = static_cast<std::size_t> (std::max (0.0f, std::floor (lo / binHz) - 1.0f));
            const auto kLast = std::min (binCount - 1, static_cast<std::size_t> (std::ceil (hi / binHz) + 1.0f));

            firstBin[b] = kFirst;
            weightStart[b] = weights.size();
            float sum = 0.0f;

            for (std::size_t k = kFirst; k <= kLast; ++k)
            {
                // Bin k's hat spans [k - 1, k + 1] bins; DC's and Nyquist's are halved.
                double w = 0.0;
                const auto subStep = static_cast<double> (binHz) / stepsPerBin;

                for (int s = -stepsPerBin; s < stepsPerBin; ++s)
                {
                    const auto hz = (static_cast<double> (k) + (s + 0.5) / stepsPerBin) * binHz;

                    if (hz <= 0.0 || hz >= nyquist)
                        continue;

                    const auto hat = 1.0 - std::abs (hz / binHz - static_cast<double> (k));
                    w += hat * triangle (b, static_cast<float> (hz)) * subStep;
                }

                weights.push_back (static_cast<float> (w));
                sum += static_cast<float> (w);
            }

            weightCount[b] = weights.size() - weightStart[b];
            weightSums[b] = sum;
        }

        // Apply: interpolate band gains on the ERB-rate scale at each bin's frequency.
        lowerBand.assign (binCount, 0);
        upperWeight.assign (binCount, 0.0f);

        for (std::size_t k = 0; k < binCount; ++k)
        {
            const auto e = hzToErbRate (static_cast<float> (k) * binHz);
            const auto position = std::clamp ((e - lowErb) / step, 0.0f, static_cast<float> (bands - 1));
            const auto below = std::min (static_cast<std::size_t> (position), bands - 2);
            lowerBand[k] = below;
            upperWeight[k] = position - static_cast<float> (below);
        }
    }

    void BandLayout::binPowersToBandDensities (const float* binPowers, float* bandDensities) const noexcept
    {
        const auto binHz = binWidthHz();

        for (std::size_t b = 0; b < centres.size(); ++b)
        {
            const auto* w = weights.data() + weightStart[b];
            const auto* p = binPowers + firstBin[b];
            double acc = 0.0;

            for (std::size_t i = 0; i < weightCount[b]; ++i)
                acc += static_cast<double> (w[i]) * p[i];

            // Bin power over bin width is density; the weights integrate it under the band.
            bandDensities[b] = weightSums[b] > 0.0f ? static_cast<float> (acc / (static_cast<double> (weightSums[b]) * binHz)) : 0.0f;
        }
    }

    void BandLayout::gainShares (const float* binPowers, float* below, float* own, float* above) const noexcept
    {
        for (std::size_t b = 0; b < centres.size(); ++b)
        {
            const auto* w = weights.data() + weightStart[b];
            double all = 0.0, shares[3] {};

            for (std::size_t i = 0; i < weightCount[b]; ++i)
            {
                const auto k = firstBin[b] + i;
                const auto p = static_cast<double> (w[i]) * binPowers[k];
                all += p;

                // Bin k's gain is (1 - u) of band lowerBand[k] and u of the next: credit each
                // to its place relative to b (only b - 1, b and b + 1 reach b's triangle).
                const auto lower = lowerBand[k];
                const auto u = static_cast<double> (upperWeight[k]);
                const auto credit = [&] (std::size_t band, double amount)
                {
                    if (band + 1 == b) shares[0] += amount;
                    else if (band == b) shares[1] += amount;
                    else if (band == b + 1) shares[2] += amount;
                };
                credit (lower, p * (1.0 - u));
                credit (lower + 1, p * u);
            }

            below[b] = all > 0.0 ? static_cast<float> (shares[0] / all) : 0.0f;
            own[b] = all > 0.0 ? static_cast<float> (shares[1] / all) : 0.0f;
            above[b] = all > 0.0 ? static_cast<float> (shares[2] / all) : 0.0f;
        }
    }

    void BandLayout::bandGainsToBinGains (const float* bandGainsDb, float* binGainsDb) const noexcept
    {
        for (std::size_t k = 0; k < binCount; ++k)
        {
            const auto b = lowerBand[k];
            const auto w = upperWeight[k];
            binGainsDb[k] = bandGainsDb[b] + w * (bandGainsDb[b + 1] - bandGainsDb[b]);
        }
    }

    float BandLayout::interpolate (const float* bandValues, float hz) const noexcept
    {
        const auto bands = centres.size();
        const auto step = centresErb[1] - centresErb[0];
        const auto position = std::clamp ((hzToErbRate (hz) - centresErb[0]) / step, 0.0f, static_cast<float> (bands - 1));
        const auto below = std::min (static_cast<std::size_t> (position), bands - 2);
        const auto w = position - static_cast<float> (below);
        return bandValues[below] + w * (bandValues[below + 1] - bandValues[below]);
    }
} // namespace unfurl
