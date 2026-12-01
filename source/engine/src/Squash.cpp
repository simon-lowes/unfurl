#include <unfurl/Squash.h>

#include <unfurl/Decibels.h>

#include <algorithm>
#include <cmath>

namespace unfurl
{
    void Squash::prepare (const std::vector<float>& bandwidthsHz, float binWidthHz, double framesPerSecond)
    {
        const auto numBands = bandwidthsHz.size();
        frameRate = framesPerSecond;

        // The spread of a band's frame level in steady noise: chi-squared with about two
        // degrees of freedom per independent bin (a Hann window's bins overlap, so about
        // one in 1.5 is independent), 10 log10 of which has a standard deviation of about
        // 4.34 sqrt (2 / dof) dB.
        noiseSpread.resize (numBands);
        for (std::size_t b = 0; b < numBands; ++b)
        {
            const auto dof = 2.0f * std::max (1.0f, bandwidthsHz[b] / (1.5f * binWidthHz));
            noiseSpread[b] = std::min (5.6f, 4.34f * std::sqrt (2.0f / dof));
        }

        shortTerm.assign (numBands, -150.0f);
        reference.assign (numBands, -150.0f);
        reduction.assign (numBands, 0.0f);
        scratch.assign (numBands, 0.0f);

        shortAttack = 0.0f;   // instant: a 43 ms frame already averages plenty
        shortRelease = onePoleCoefficient (0.1, frameRate);
        gainRelease = onePoleCoefficient (0.15, frameRate);
        setReferenceScale (1.0f);
        setCharacter (0.5f);
        reset();
    }

    void Squash::reset() noexcept
    {
        std::fill (shortTerm.begin(), shortTerm.end(), -150.0f);
        std::fill (reference.begin(), reference.end(), -150.0f);
        std::fill (reduction.begin(), reduction.end(), 0.0f);
        primed = false;
    }

    void Squash::setCharacter (float character) noexcept
    {
        const auto c = std::clamp (character, 0.0f, 1.0f);
        threshold = 6.0f - 4.0f * c;
        ratioValue = 1.5f * std::pow (8.0f / 1.5f, c);
    }

    void Squash::setReferenceScale (float scale) noexcept
    {
        const auto t = std::clamp (static_cast<double> (scale), 0.1, 10.0);
        referenceRise = onePoleCoefficient (1.5 * t, frameRate);
        referenceCoeff = onePoleCoefficient (0.6 * t, frameRate);
    }

    void Squash::process (const float* frameDb) noexcept
    {
        const auto bands = reduction.size();

        // Silence (the frame's mean band level below about -85 dBFS of broadband signal)
        // holds everything, and whatever comes next starts afresh: a note after a pause is
        // not a jump.
        double mean = 0.0;
        for (std::size_t b = 0; b < bands; ++b)
            mean += frameDb[b];

        if (mean / static_cast<double> (bands) < -130.0)
        {
            primed = false;
            return;
        }

        if (! primed)
        {
            std::copy (frameDb, frameDb + bands, shortTerm.begin());
            std::copy (frameDb, frameDb + bands, reference.begin());
            primed = true;
            settling = settleFrames;
        }
        else if (settling > 0)
        {
            // The first frames after a start overlap the silence before it, so they rise
            // as the window fills: the reference rises with them.
            --settling;
            for (std::size_t b = 0; b < bands; ++b)
                reference[b] = std::max (reference[b], frameDb[b]);
        }

        const auto slope = 1.0f - 1.0f / ratioValue;
        const auto knee = 2.0f;

        for (std::size_t b = 0; b < bands; ++b)
        {
            // Short term: instant attack, 100 ms release.
            const auto c = frameDb[b] > shortTerm[b] ? shortAttack : shortRelease;
            shortTerm[b] = frameDb[b] + c * (shortTerm[b] - frameDb[b]);

            // Reference: slow, rising in 1.5 s and falling in 0.6 s, so it sits near the
            // level between hits and a hit barely moves it. Kept within 18 dB of the short
            // term, so a sudden much louder section is only squashed for a moment.
            const auto rc = frameDb[b] > reference[b] ? referenceRise : referenceCoeff;
            reference[b] = frameDb[b] + rc * (reference[b] - frameDb[b]);
            reference[b] = std::max (reference[b], shortTerm[b] - 18.0f);

            // Soft knee over 2 dB either side of the threshold.
            // A narrow band's level swings several dB from frame to frame even in steady
            // noise, so its threshold rises by its expected spread: only real jumps count.
            const auto over = shortTerm[b] - reference[b] - threshold - spreadWeight * noiseSpread[b];
            float wanted = 0.0f;

            if (over > knee)
                wanted = -slope * over;
            else if (over > -knee)
                wanted = -slope * (over + knee) * (over + knee) / (4.0f * knee);

            wanted = std::max (wanted, -std::clamp (range, 0.0f, maxRangeDb));

            // Reduce at once, recover with the release.
            scratch[b] = wanted < reduction[b] ? wanted : wanted + gainRelease * (reduction[b] - wanted);
        }

        // Spread across neighbours (taking the deeper of each band and its smoothed self, so
        // a peak isn't diluted away).
        for (std::size_t b = 0; b < bands; ++b)
        {
            const auto below = scratch[b > 0 ? b - 1 : b];
            const auto above = scratch[b + 1 < bands ? b + 1 : b];
            reduction[b] = std::min (scratch[b], 0.25f * below + 0.5f * scratch[b] + 0.25f * above);
        }
    }
} // namespace unfurl
