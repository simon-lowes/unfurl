#include <unfurl/BandFit.h>

#include <algorithm>
#include <cmath>

namespace unfurl
{
    namespace
    {
        // A band density at or below this holds nothing worth correcting.
        constexpr float emptyDensity = 1.0e-30f;
    }

    void BandFit::prepare (const BandLayout& layout, double framesPerSecond)
    {
        bands = &layout;
        const auto numBands = layout.numBands();
        const auto numBins = layout.numBins();
        spectrum.assign (numBins, 0.0);
        longTerm.assign (numBins, 0.0f);
        powers.assign (numBins, 0.0f);
        binDb.assign (numBins, 0.0f);
        inDensity.assign (numBands, 0.0f);
        rawDensity.assign (numBands, 0.0f);
        outDensity.assign (numBands, 0.0f);
        applied.assign (numBands, 0.0f);
        below.assign (numBands, 0.0f);
        own.assign (numBands, 0.0f);
        above.assign (numBands, 0.0f);
        lacks.assign (numBands, 0.0f);
        active.assign (numBands, 0);
        rhs.assign (numBands, 0.0);
        normal.assign (numBands * numBands, 0.0);
        correction.assign (numBands, 0.0f);
        frameRate = framesPerSecond;
        step = static_cast<float> (1.0 - std::exp (-1.0 / (settleSeconds * frameRate)));
        frames = 0.0;
    }

    void BandFit::reset() noexcept
    {
        std::fill (spectrum.begin(), spectrum.end(), 0.0);
        std::fill (correction.begin(), correction.end(), 0.0f);
        frames = 0.0;
    }

    void BandFit::setWindow (double seconds) noexcept
    {
        windowFrames = std::max (1.0, seconds * frameRate);
    }

    void BandFit::addFrame (const float* binPowers) noexcept
    {
        for (std::size_t k = 0; k < spectrum.size(); ++k)
            if (! std::isfinite (binPowers[k]))
                return;

        frames = std::min (frames + 1.0, windowFrames);
        const auto w = 1.0 / frames;

        for (std::size_t k = 0; k < spectrum.size(); ++k)
        {
            spectrum[k] += w * (static_cast<double> (binPowers[k]) - spectrum[k]);
            longTerm[k] = static_cast<float> (spectrum[k]);
        }
    }

    void BandFit::densitiesAfter (const float* binPowers, const float* bandGainsDb, float* densities) noexcept
    {
        bands->bandGainsToBinGains (bandGainsDb, binDb.data());

        for (std::size_t k = 0; k < powers.size(); ++k)
            powers[k] = binPowers[k] * std::pow (10.0f, 0.1f * binDb[k]);

        bands->binPowersToBandDensities (powers.data(), densities);
    }

    void BandFit::realisedOnFrame (const float* binPowers, const float* gainsDb, float* realisedDb) noexcept
    {
        const auto numBands = correction.size();
        std::copy (gainsDb, gainsDb + numBands, realisedDb);

        if (bands == nullptr)
            return;

        bands->binPowersToBandDensities (binPowers, inDensity.data());
        densitiesAfter (binPowers, gainsDb, outDensity.data());

        for (std::size_t b = 0; b < numBands; ++b)
            if (inDensity[b] > emptyDensity && outDensity[b] > emptyDensity && std::isfinite (outDensity[b]))
                realisedDb[b] = 10.0f * std::log10 (outDensity[b] / inDensity[b]);
    }

    void BandFit::apply (const float* rawDb, const float* trimDb, const float* focus, const float* importance, float* outDb) noexcept
    {
        const auto n = correction.size();
        const auto weightOf = [focus] (std::size_t b) { return focus != nullptr ? std::clamp (focus[b], 0.0f, 1.0f) : 1.0f; };
        const auto importanceOf = [importance] (std::size_t b) { return importance != nullptr ? std::clamp (importance[b], 0.0f, 1.0f) : 1.0f; };

        for (std::size_t b = 0; b < n; ++b)
            outDb[b] = rawDb[b] + trimDb[b] * weightOf (b);

        if (bands == nullptr || frames <= 0.0)
            return;

        for (std::size_t b = 0; b < n; ++b)
            if (! std::isfinite (outDb[b]))
                return;

        // The long-term spectrum as it is, through the short-term gains alone, and through
        // everything applied now (correction included).
        for (std::size_t b = 0; b < n; ++b)
            applied[b] = outDb[b] + correction[b] * weightOf (b);

        bands->binPowersToBandDensities (longTerm.data(), inDensity.data());
        densitiesAfter (longTerm.data(), rawDb, rawDensity.data());
        densitiesAfter (longTerm.data(), applied.data(), outDensity.data());

        // How each band's reading follows its own and its neighbours' gains, on the spectrum
        // as applied (densitiesAfter() leaves it in powers): the Jacobian, tridiagonal.
        bands->gainShares (powers.data(), below.data(), own.data(), above.data());

        // What the trim still lacks in each band, weighted by how much the band matters.
        // Bands with (next to) nothing in them, out of focus or of no importance take no part:
        // their correction is held at 0.
        for (std::size_t b = 0; b < n; ++b)
        {
            active[b] = inDensity[b] > emptyDensity && rawDensity[b] > emptyDensity && outDensity[b] > emptyDensity
                        && std::isfinite (outDensity[b]) && weightOf (b) > 0.0f && importanceOf (b) > 0.0f;
            lacks[b] = active[b] ? importanceOf (b) * (trimDb[b] * weightOf (b) - 10.0f * std::log10 (outDensity[b] / rawDensity[b])) : 0.0f;
        }

        // A regularised Gauss-Newton step on (what the trim lacks)^2 summed over the bands +
        // regularisation x correction^2: (J'J + r I) step = J' lacks - r correction. Solving
        // for every band together lets a band that reads mostly its neighbour's gain be served
        // through that neighbour, and the regularisation keeps a band that barely follows any
        // gain from being driven to its limit for almost nothing. J' J is pentadiagonal; the
        // system is small, so it is solved directly (Cholesky).
        const auto jacobian = [&] (std::size_t row, std::size_t col) -> double
        {
            if (! active[row] || ! active[col])
                return 0.0;
            const auto c = static_cast<double> (weightOf (col)) * static_cast<double> (importanceOf (row));
            if (col + 1 == row) return below[row] * c;
            if (col == row) return own[row] * c;
            if (col == row + 1) return above[row] * c;
            return 0.0;
        };

        for (std::size_t i = 0; i < n; ++i)
        {
            double g = -static_cast<double> (regularisation) * correction[i];
            for (std::size_t r = (i > 0 ? i - 1 : 0); r <= std::min (i + 1, n - 1); ++r)
                g += jacobian (r, i) * lacks[r];
            rhs[i] = active[i] ? g : -static_cast<double> (correction[i]);

            for (std::size_t j = 0; j < n; ++j)
            {
                double sum = 0.0;
                if (j + 2 >= i && j <= i + 2)
                    for (std::size_t r = (std::max (i, j) > 0 ? std::max (i, j) - 1 : 0); r <= std::min (std::min (i, j) + 1, n - 1); ++r)
                        sum += jacobian (r, i) * jacobian (r, j);
                normal[i * n + j] = active[i] && active[j] ? sum + (i == j ? static_cast<double> (regularisation) : 0.0) : (i == j ? 1.0 : 0.0);
            }
        }

        // Cholesky in place (lower triangle), then forward and back substitution.
        for (std::size_t j = 0; j < n; ++j)
        {
            auto d = normal[j * n + j];
            for (std::size_t k = 0; k < j; ++k)
                d -= normal[j * n + k] * normal[j * n + k];
            if (d <= 1.0e-12)
                return;   // not positive definite: keep the last correction
            normal[j * n + j] = std::sqrt (d);
            for (std::size_t i = j + 1; i < n; ++i)
            {
                auto v = normal[i * n + j];
                for (std::size_t k = 0; k < j; ++k)
                    v -= normal[i * n + k] * normal[j * n + k];
                normal[i * n + j] = v / normal[j * n + j];
            }
        }

        for (std::size_t i = 0; i < n; ++i)
        {
            auto v = rhs[i];
            for (std::size_t k = 0; k < i; ++k)
                v -= normal[i * n + k] * rhs[k];
            rhs[i] = v / normal[i * n + i];
        }

        for (std::size_t i = n; i-- > 0;)
        {
            auto v = rhs[i];
            for (std::size_t k = i + 1; k < n; ++k)
                v -= normal[k * n + i] * rhs[k];
            rhs[i] = v / normal[i * n + i];
        }

        // Take a damped part of the step each frame, so the correction settles over
        // settleSeconds rather than jumping.
        for (std::size_t b = 0; b < n; ++b)
        {
            const auto next = correction[b] + step * static_cast<float> (rhs[b]);
            correction[b] = active[b] && std::isfinite (next) ? std::clamp (next, -maxCorrectionDb, maxCorrectionDb) : 0.0f;
            outDb[b] += correction[b] * weightOf (b);
        }
    }
} // namespace unfurl
