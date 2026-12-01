#include <unfurl/GainComputer.h>

#include <algorithm>
#include <cmath>

namespace unfurl
{
    void GainComputer::prepare (const std::vector<float>& bandwidthsHz)
    {
        const auto numBands = bandwidthsHz.size();
        bandwidths = bandwidthsHz;
        gains.assign (numBands, 0.0f);
        deviation.assign (numBands, 0.0f);
        scratch.assign (numBands, 0.0f);
    }

    void GainComputer::reset() noexcept
    {
        std::fill (gains.begin(), gains.end(), 0.0f);
        std::fill (deviation.begin(), deviation.end(), 0.0f);
    }

    void GainComputer::process (const float* measuredDb, const float* targetDb) noexcept
    {
        const auto bands = gains.size();

        if (bands == 0)
            return;

        // The level offset between the two shapes: the median difference, so a few empty
        // bands (or one huge resonance) can't pull every other band about. The final level
        // is set by the power-keeping offset below; this one only says which bands sit
        // above or below the target.
        for (std::size_t b = 0; b < bands; ++b)
            scratch[b] = targetDb[b] - measuredDb[b];

        const auto middle = scratch.begin() + static_cast<std::ptrdiff_t> (bands / 2);
        std::nth_element (scratch.begin(), middle, scratch.end());
        auto offset = *middle;

        if (bands % 2 == 0)
            offset = 0.5f * (offset + *std::max_element (scratch.begin(), middle));

        for (std::size_t b = 0; b < bands; ++b)
        {
            deviation[b] = targetDb[b] - measuredDb[b] - offset;

            // Full boost up to 30 dB short of the target, none from 45 dB short: such a band
            // is essentially empty, and lifting it would only lift noise.
            const auto allowedBoost = maxBoostDb * std::clamp ((45.0f - deviation[b]) / 15.0f, 0.0f, 1.0f);
            gains[b] = std::clamp (amountValue * deviation[b], -maxCutDb, allowedBoost);
        }

        smoothAcrossBands();

        // Keep the power: offset the curve so the bands' powers, weighted by the gains, sum
        // to what they did.
        double before = 0.0, after = 0.0;

        for (std::size_t b = 0; b < bands; ++b)
        {
            const auto power = std::pow (10.0, 0.1 * static_cast<double> (measuredDb[b])) * bandwidths[b];
            before += power;
            after += power * std::pow (10.0, 0.1 * static_cast<double> (gains[b]));
        }

        if (before > 0.0 && after > 0.0)
        {
            const auto makeUp = static_cast<float> (-10.0 * std::log10 (after / before));

            for (auto& g : gains)
                g = std::clamp (g + makeUp, -maxCutDb, maxBoostDb);
        }
    }

    void GainComputer::smoothAcrossBands() noexcept
    {
        const auto bands = gains.size();

        for (int pass = 0; pass < 2; ++pass)
        {
            for (std::size_t b = 0; b < bands; ++b)
            {
                const auto below = gains[b > 0 ? b - 1 : b];
                const auto above = gains[b + 1 < bands ? b + 1 : b];
                scratch[b] = 0.25f * below + 0.5f * gains[b] + 0.25f * above;
            }

            std::copy (scratch.begin(), scratch.end(), gains.begin());
        }
    }
} // namespace unfurl
