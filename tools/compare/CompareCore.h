#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace unfurl::compare
{
    /** Audio held in memory: one vector per channel, all the same length. */
    struct Audio
    {
        double sampleRate = 48000.0;
        std::vector<std::vector<float>> channels;

        std::size_t length() const noexcept { return channels.empty() ? 0 : channels[0].size(); }
        std::vector<float> mono() const;
    };

    /** What one processed file did to the dry file. Every level is in dB. */
    struct Analysis
    {
        std::string label;
        long lagSamples = 0;                   // processed is late by this much (aligned before measuring)
        double loudnessChangeDb = 0.0;         // K-weighted RMS, processed against dry
        double peakChangeDb = 0.0;
        double nullDepthDb = 0.0;              // what's left after subtracting the dry, against the dry
        double widthChangeDb = 0.0;            // side against mid energy, processed less dry (NaN unless the dry file is stereo)

        std::vector<float> bandCentresHz;
        std::vector<double> balanceChangeDb;   // per band, relative to the median band's change
        std::vector<double> movementDb;        // per band, how much the change wanders second to second (standard deviation)
    };

    /** Regions the report talks in. */
    struct Region
    {
        const char* name;
        float lowHz, highHz;
    };

    const std::vector<Region>& regions();

    /** The integer lag (within maxLag samples either way) that best lines processed up with dry. */
    long findLag (const std::vector<float>& dry, const std::vector<float>& processed, long maxLag);

    /** Measures what processed did to dry. Both at the same rate; channels may differ (mono is compared). */
    Analysis analyse (const Audio& dry, const Audio& processed, const std::string& label);

    /** The mean of a per-band series over a region. */
    double regionMean (const Analysis& a, const std::vector<double>& perBand, const Region& region);

    /** A plain-language report (Markdown) on one or more analyses of the same dry file: what each
        did, then how they differ, in sentences. Observations only, for listening against. */
    std::string report (const std::string& dryName, const std::vector<Analysis>& analyses);

    /** The same numbers as CSV, one row per band per file. */
    std::string csv (const std::vector<Analysis>& analyses);
} // namespace unfurl::compare
