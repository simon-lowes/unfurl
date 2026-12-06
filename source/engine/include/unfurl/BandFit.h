#pragma once

#include <unfurl/BandLayout.h>

#include <cstddef>
#include <vector>

namespace unfurl
{
    /** Makes the long-term trim land in the spectrum as it was meant to.

        The gains are set per band, but they reach the audio as a curve drawn between band
        centres (BandLayout::bandGainsToBinGains()), and a band is read as an average over a
        triangle reaching to its neighbours' centres. Where a band's energy sits near one of
        its edges, or a much louder neighbour spills into it, what the band reads after the
        gains can be far from the gain it was given.

        Two corrections, both worked out on the spectrum bin by bin and read exactly as the
        analysis reads a band, and neither feeding back on itself:
        - realisedOnFrame(): what a frame's gains actually did to each band of that frame.
          Long-term match measures what the short-term gains made of the balance from these,
          rather than from the gains as set, so its trim makes up for the curve's shortfall too.
        - apply(): the trim is added to the short-term gains with a per-band correction,
          moved every frame by part of a regularised Gauss-Newton step (about settleSeconds to
          settle), so the long-term spectrum read through the applied curve moves by the trim,
          band by band, on top of what the short-term gains alone would do to it, as nearly as
          the curve allows: all bands are solved together, since a band's reading follows its
          neighbours' gains too, and the regularisation stops a band that barely follows any
          gain being driven to its limit for almost nothing.

        Bands with nothing in them get no correction, the correction is limited to
        +/-maxCorrectionDb, and focus weights fade it as they fade the gains. Real-time safe
        after prepare(). */
    class BandFit
    {
    public:
        static constexpr float maxCorrectionDb = 6.0f;
        static constexpr double settleSeconds = 0.5;
        static constexpr float regularisation = 0.1f;

        /** The layout must outlive this object. */
        void prepare (const BandLayout& layout, double framesPerSecond);
        void reset() noexcept;

        /** The long-term spectrum's window: a plain mean until it is full, then exponential. */
        void setWindow (double seconds) noexcept;

        /** Adds one analysed (not gated) frame's bin powers to the long-term spectrum. */
        void addFrame (const float* binPowers) noexcept;

        /** What gainsDb (one per band) do to each band of one frame (its bin powers), in dB,
            through the applied curve. A band with nothing in it reads its own gain. */
        void realisedOnFrame (const float* binPowers, const float* gainsDb, float* realisedDb) noexcept;

        /** out = raw + trim + correction, each band (trim and correction faded by focus, which
            may be null), with the correction moved so the trim lands on the long-term
            spectrum. importance (0 to 1 per band, or null for all 1) weights how much each
            band's landing counts; a band of no importance gets no correction (Long-term match
            gives its essentially empty bands none, as it gives them no boost). Before any
            frame has been added, out = raw + trim. */
        void apply (const float* rawDb, const float* trimDb, const float* focus, const float* importance, float* outDb) noexcept;

        const std::vector<float>& correctionDb() const noexcept { return correction; }

    private:
        /** Band densities of powers x 10^(gainsDb/10) (the curve drawn between band centres). */
        void densitiesAfter (const float* binPowers, const float* bandGainsDb, float* densities) noexcept;

        const BandLayout* bands = nullptr;
        std::vector<double> spectrum;
        std::vector<float> longTerm, powers, inDensity, rawDensity, outDensity, binDb, applied, below, own, above, lacks, correction;
        std::vector<char> active;
        std::vector<double> rhs, normal;
        double frameRate = 100.0, windowFrames = 600.0, frames = 0.0;
        float step = 0.02f;
    };
} // namespace unfurl
