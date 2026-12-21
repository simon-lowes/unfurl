#include <unfurl/GainComputer.h>

#include <algorithm>
#include <cmath>

namespace unfurl
{
    void GainComputer::prepare (const std::vector<float>& bandwidthsHz)
    {
        const auto numBands = bandwidthsHz.size();
        bandwidths = bandwidthsHz;
        focus.assign (numBands, 1.0f);
        gains.assign (numBands, 0.0f);
        deviation.assign (numBands, 0.0f);
        allowed.assign (numBands, 0.0f);
        scratch.assign (numBands, 0.0f);
        powerWeights.assign (numBands, 0.0);
        heldMakeUp = 0.0;
        makeUpPrimed = false;
    }

    void GainComputer::reset() noexcept
    {
        std::fill (gains.begin(), gains.end(), 0.0f);
        std::fill (deviation.begin(), deviation.end(), 0.0f);
        heldMakeUp = 0.0;
        makeUpPrimed = false;
    }

    void GainComputer::setFocusWeights (const float* weights) noexcept
    {
        std::copy (weights, weights + focus.size(), focus.begin());
    }

    void GainComputer::process (const float* measuredDb, const float* targetDb) noexcept
    {
        const auto bands = gains.size();

        if (bands == 0)
            return;

        // Nothing non-finite may reach the sort below (that would be undefined behaviour)
        // or the gains; keep the last gains instead.
        for (std::size_t b = 0; b < bands; ++b)
            if (! std::isfinite (measuredDb[b]) || ! std::isfinite (targetDb[b]))
                return;

        // The level offset between the two shapes: the median difference, so a few empty
        // bands (or one huge resonance) can't pull every other band about. The final level
        // is set by the power-keeping offset below; this one only says which bands sit
        // above or below the target. Computed in double so extreme finite dB values cannot
        // overflow to Inf/NaN.
        for (std::size_t b = 0; b < bands; ++b)
            powerWeights[b] = static_cast<double> (targetDb[b]) - static_cast<double> (measuredDb[b]);

        const auto middle = powerWeights.begin() + static_cast<std::ptrdiff_t> (bands / 2);
        std::nth_element (powerWeights.begin(), middle, powerWeights.end());
        auto offset = *middle;

        if (bands % 2 == 0)
            offset = 0.5 * (offset + *std::max_element (powerWeights.begin(), middle));

        for (std::size_t b = 0; b < bands; ++b)
        {
            const auto diff = static_cast<double> (targetDb[b]) - static_cast<double> (measuredDb[b]) - offset;
            deviation[b] = static_cast<float> (std::clamp (diff, -1.0e6, 1.0e6));

            // Full boost up to 30 dB short of the target, none from 45 dB short: such a band
            // is essentially empty, and lifting it would only lift noise.
            allowed[b] = maxBoostDb * std::clamp ((45.0f - deviation[b]) / 15.0f, 0.0f, 1.0f);
        }

        // Full reach: the limits bound the shape, not the median-centred curve, so slide them
        // to where the curve loses least to them (see slideLimits()).
        const auto shift = fullReach ? slideLimits() : 0.0f;

        for (std::size_t b = 0; b < bands; ++b)
            gains[b] = std::clamp (amountValue * (deviation[b] - shift), -maxCutDb, allowed[b]) * focus[b];

        if (bandSmoothing)
            smoothAcrossBands();

        // Smoothing spreads a little gain past the Focus edges; take it back out.
        for (std::size_t b = 0; b < bands; ++b)
            gains[b] *= focus[b];

        // Keep the power: offset the curve (only where Focus lets it work) so the bands'
        // powers, weighted by the gains, sum to what they did. Scaling weights relative to
        // maxMeasuredDb cancels identically in after / before and in Newton's f / slope,
        // preventing float/double overflow to +Inf for extreme measuredDb inputs.
        const auto maxMeasuredDb = static_cast<double> (*std::max_element (measuredDb, measuredDb + bands));
        double before = 0.0, after = 0.0;

        for (std::size_t b = 0; b < bands; ++b)
        {
            const auto weight = std::pow (10.0, 0.1 * (static_cast<double> (measuredDb[b]) - maxMeasuredDb))
                                * static_cast<double> (bandwidths[b]);
            powerWeights[b] = weight;
            before += weight;
            after += weight * std::pow (10.0, 0.1 * static_cast<double> (gains[b]));
        }

        if (before > 0.0 && after > 0.0 && std::isfinite (before) && std::isfinite (after))
        {
            auto makeUp = -10.0 * std::log10 (after / before);
            constexpr double ln10Over10 = 0.23025850929940458;

            for (int step = 0; step < 4 && std::isfinite (makeUp); ++step)
            {
                double f = -before, slope = 0.0;
                for (std::size_t b = 0; b < bands; ++b)
                {
                    const auto p = powerWeights[b] * std::pow (10.0, 0.1 * (static_cast<double> (gains[b]) + makeUp * static_cast<double> (focus[b])));
                    f += p;
                    slope += p * ln10Over10 * static_cast<double> (focus[b]);
                }

                if (! std::isfinite (f) || ! std::isfinite (slope) || slope <= 0.0 || std::abs (f) < before * 1.0e-6)
                    break;

                const auto nextMakeUp = makeUp - f / slope;
                if (! std::isfinite (nextMakeUp))
                    break;
                makeUp = nextMakeUp;
            }

            if (std::isfinite (makeUp))
            {
                // Steady level: the offset follows the power over seconds, not frame by frame.
                // The first offset after a reset is taken as it is.
                if (levelSmoothing > 0.0f)
                {
                    heldMakeUp = makeUpPrimed ? makeUp + static_cast<double> (levelSmoothing) * (heldMakeUp - makeUp) : makeUp;
                    makeUpPrimed = true;
                    makeUp = heldMakeUp;
                }
                else
                {
                    heldMakeUp = makeUp;
                    makeUpPrimed = true;
                }

                // The offset is level, not shape. By default the limits apply again after it (as
                // earlier betas), which can take a whole side of the curve away: when the loud
                // bands are cut the offset lifts everything, and the boosts hit the ceiling. With
                // full reach the shape keeps its limits and only a wide guard applies.
                const auto lowest = fullReach ? -fullReachGuardDb : -maxCutDb;
                const auto highest = fullReach ? fullReachGuardDb : maxBoostDb;

                for (std::size_t b = 0; b < bands; ++b)
                    gains[b] = std::clamp (gains[b] + static_cast<float> (makeUp) * focus[b], lowest, highest);
            }
        }
    }

    float GainComputer::slideLimits() const noexcept
    {
        // Choose the shift c that minimises, over the bands that aren't essentially empty,
        // how far Amount x (deviation - c) falls outside [-maxCut, allowed], plus a small pull
        // towards c = 0. When nothing would be clipped the answer is 0, exactly the median-
        // centred curve; the cost is convex in c, so a bracketing search finds the minimum.
        const auto bands = gains.size();
        const auto a = std::max (amountValue, 1.0e-3f);

        const auto cost = [&] (float c)
        {
            double total = 1.0e-3 * static_cast<double> (c) * static_cast<double> (c);
            for (std::size_t b = 0; b < bands; ++b)
            {
                if (deviation[b] >= 30.0f || focus[b] <= 0.0f)
                    continue;

                const auto g = a * (deviation[b] - c);
                const auto over = g > allowed[b] ? g - allowed[b] : g < -maxCutDb ? -maxCutDb - g : 0.0f;
                total += static_cast<double> (focus[b]) * static_cast<double> (over) * static_cast<double> (over);
            }
            return total;
        };

        auto low = -(maxCutDb + maxBoostDb) / a, high = (maxCutDb + maxBoostDb) / a;

        for (int i = 0; i < 60; ++i)
        {
            const auto m1 = low + (high - low) / 3.0f, m2 = high - (high - low) / 3.0f;
            if (cost (m1) < cost (m2))
                high = m2;
            else
                low = m1;
        }

        return 0.5f * (low + high);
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
