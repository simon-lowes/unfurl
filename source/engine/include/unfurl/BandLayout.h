#pragma once

#include <cstddef>
#include <vector>

namespace unfurl
{
    /** Frequency bands spaced evenly on the ERB-rate scale (Glasberg and Moore, 1990), and
        how they map onto the bins of a real FFT.

        Each band is a triangle on the ERB-rate scale, from the centre of the band below to
        the centre of the band above, so the bands sum to one everywhere between the first
        and last centres. The first and last triangles are mirrored outwards.

        Bins map to bands in two directions:
        - analysis: a band's power density is the bins' power density, read as a
          piecewise-linear function of frequency, averaged under the band's triangle. Bands
          narrower than a bin therefore still read a sensible value.
        - apply: a bin's gain (in dB) is the band gains interpolated at the bin's frequency,
          held flat beyond the first and last centres.

        Everything is computed in prepare(); the lookups never allocate. */
    class BandLayout
    {
    public:
        struct Config
        {
            std::size_t numBands = 32;
            float lowHz = 20.0f;
            float highHz = 20000.0f;
        };

        static float hzToErbRate (float hz) noexcept;
        static float erbRateToHz (float erb) noexcept;

        void prepare (double sampleRate, std::size_t fftSize, const Config& config);

        std::size_t numBands() const noexcept { return centres.size(); }
        std::size_t numBins() const noexcept { return binCount; }
        double sampleRate() const noexcept { return rate; }
        std::size_t fftSize() const noexcept { return size; }
        float binWidthHz() const noexcept { return static_cast<float> (rate / static_cast<double> (size)); }

        float centreHz (std::size_t band) const noexcept { return centres[band]; }
        const std::vector<float>& centresHz() const noexcept { return centres; }

        /** The band's lower and upper triangle edges in Hz (the neighbouring centres). */
        float lowerEdgeHz (std::size_t band) const noexcept { return lowerEdges[band]; }
        float upperEdgeHz (std::size_t band) const noexcept { return upperEdges[band]; }

        /** The band's effective width in Hz: the area under its triangle. A band's power
            density times its width is the power it holds. */
        float bandwidthHz (std::size_t band) const noexcept { return weightSums[band]; }

        /** Band power densities (power per Hz) from bin powers, numBins() of them, each the
            power of the signal in that bin (so they sum to the signal's mean power). */
        void binPowersToBandDensities (const float* binPowers, float* bandDensities) const noexcept;

        /** Per-bin gains in dB from band gains in dB. */
        void bandGainsToBinGains (const float* bandGainsDb, float* binGainsDb) const noexcept;

        /** How what each band reads (as binPowersToBandDensities() reads it, from these bin
            powers, in dB) follows the gains through bandGainsToBinGains(): the share that
            follows the band below's gain, its own and the band above's (they sum to 1; the
            first and last bands have no neighbour on one side). A band whose power sits at its
            centre follows only its own gain. A band reading nothing gets 0 for all three. */
        void gainShares (const float* binPowers, float* below, float* own, float* above) const noexcept;

        /** The band gains in dB interpolated at any frequency, as bandGainsToBinGains does. */
        float interpolate (const float* bandValues, float hz) const noexcept;

    private:
        double rate = 48000.0;
        std::size_t size = 0;
        std::size_t binCount = 0;

        std::vector<float> centres, centresErb, lowerEdges, upperEdges;

        // Analysis weights: band b reads bins [firstBin[b], firstBin[b] + weights count),
        // weights stored back to back from weightStart[b]; weightSums[b] is their total.
        std::vector<std::size_t> firstBin, weightStart, weightCount;
        std::vector<float> weights, weightSums;

        // Apply: bin k takes (1 - upperWeight) of band lowerBand and upperWeight of the next.
        std::vector<std::size_t> lowerBand;
        std::vector<float> upperWeight;
    };
} // namespace unfurl
