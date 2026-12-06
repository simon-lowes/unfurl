#include <unfurl/LongTermMatch.h>

#include <algorithm>
#include <cmath>

namespace unfurl
{
    void LongTermMatch::prepare (const std::vector<float>& bandwidthsHz, double framesPerSecond)
    {
        const auto bands = bandwidthsHz.size();
        aim.prepare (bandwidthsHz);
        input.assign (bands, 0.0);
        output.assign (bands, 0.0);
        longTermDb.assign (bands, -150.0f);
        trim.assign (bands, 0.0f);
        weight.assign (bands, 1.0f);
        frameRate = framesPerSecond;
        warmUpFrames = std::round (warmUpSeconds * frameRate);
        frames = warmedUp = 0.0;
    }

    void LongTermMatch::reset() noexcept
    {
        aim.reset();
        std::fill (input.begin(), input.end(), 0.0);
        std::fill (output.begin(), output.end(), 0.0);
        std::fill (longTermDb.begin(), longTermDb.end(), -150.0f);
        std::fill (trim.begin(), trim.end(), 0.0f);
        std::fill (weight.begin(), weight.end(), 1.0f);
        frames = warmedUp = 0.0;
    }

    void LongTermMatch::setWindow (double seconds) noexcept
    {
        windowFrames = std::max (1.0, seconds * frameRate);
    }

    void LongTermMatch::process (const float* frameDb, const float* gainsDb, const float* targetDb) noexcept
    {
        const auto bands = trim.size();

        for (std::size_t b = 0; b < bands; ++b)
            if (! std::isfinite (frameDb[b]) || ! std::isfinite (gainsDb[b]))
                return;

        if (warmedUp < warmUpFrames)
        {
            warmedUp += 1.0;
            return;
        }

        // A plain mean until the window is full, then exponential over it.
        frames = std::min (frames + 1.0, windowFrames);
        const auto w = 1.0 / frames;

        for (std::size_t b = 0; b < bands; ++b)
        {
            const auto p = std::pow (10.0, 0.1 * static_cast<double> (frameDb[b]));
            input[b] += w * (p - input[b]);
            output[b] += w * (p * std::pow (10.0, 0.1 * static_cast<double> (gainsDb[b])) - output[b]);
            longTermDb[b] = static_cast<float> (10.0 * std::log10 (std::max (input[b], 1.0e-30)));
        }

        // What Amount asks for on the long-term balance.
        aim.process (longTermDb.data(), targetDb);
        const auto& wanted = aim.gainsDb();
        const auto& deviation = aim.deviationDb();

        for (std::size_t b = 0; b < bands; ++b)
            weight[b] = std::clamp ((30.0f - deviation[b]) / 10.0f, 0.0f, 1.0f);

        for (std::size_t b = 0; b < bands; ++b)
        {
            // What the gains made of it over the same window. A band with nothing in it
            // gets no trim.
            if (input[b] <= 1.0e-30 || output[b] <= 1.0e-30)
            {
                trim[b] = 0.0f;
                continue;
            }

            const auto made = 10.0 * std::log10 (output[b] / input[b]);
            const auto limit = fullReach ? GainComputer::fullReachGuardDb : maxTrimDb;
            trim[b] = std::clamp (static_cast<float> (wanted[b] - made), -limit, limit);
        }
    }
} // namespace unfurl
