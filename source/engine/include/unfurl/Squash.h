#pragma once

#include <cstddef>
#include <vector>

namespace unfurl
{
    /** Frequency-dependent compression: tames bands that jump above their own recent level.

        Each band compares its short-term level (the frame's level, falling back with a
        release of about 100 ms) with a slow reference (rising over a second and a half,
        falling in about half a second, so it sits near the level between hits). Where the
        short term exceeds the reference by more than a threshold, the band is turned down by
        the excess times (1 - 1/ratio), up to the range. The threshold rises with how much the
        band's level swings in steady noise (a narrow band holds few FFT bins, so it swings
        several dB from frame to frame), so only real jumps count. After silence it starts
        afresh. The reduction lets go with its own
        release and is smoothed across neighbouring bands.

        Range is the most it may take off, in dB (0 is off). Character runs from gentle
        (a soft 1.5:1 above a 6 dB threshold) to firm (8:1 above 2 dB). Steady material
        never crosses the threshold, so nothing moves: no pumping. Real-time safe after
        prepare(). */
    class Squash
    {
    public:
        static constexpr float maxRangeDb = 12.0f;
        static constexpr float spreadWeight = 2.75f;

        /** bandwidthsHz: each band's width (BandLayout), which sets how much its level swings
            from frame to frame in steady noise; binWidthHz: the FFT's bin spacing. */
        void prepare (const std::vector<float>& bandwidthsHz, float binWidthHz, double framesPerSecond);
        void reset() noexcept;

        void setRange (float rangeDb) noexcept { range = rangeDb; }
        void setCharacter (float character) noexcept;

        /** Scales the reference's time with the analysis speed (1 is the default). */
        void setReferenceScale (float scale) noexcept;

        /** One frame of band levels in dB; updates reductionDb(). */
        void process (const float* frameDb) noexcept;

        /** Each band's reduction, 0 or below. */
        const std::vector<float>& reductionDb() const noexcept { return reduction; }

        float thresholdDb() const noexcept { return threshold; }
        float ratio() const noexcept { return ratioValue; }

    private:
        std::vector<float> noiseSpread, shortTerm, reference, reduction, scratch;
        double frameRate = 100.0;
        float shortAttack = 0.0f, shortRelease = 0.0f, referenceCoeff = 0.0f, referenceRise = 0.0f, gainRelease = 0.0f;
        float range = 0.0f, threshold = 4.0f, ratioValue = 3.0f;
        bool primed = false;
        int settling = 0;

        // An analysis window spans four hops, so a start takes four frames to fill it.
        static constexpr int settleFrames = 5;
    };
} // namespace unfurl
